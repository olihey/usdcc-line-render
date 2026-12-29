#include "core/renderer.h"

#include "core/hand.h"
#include "core/lens.h"
#include "core/motionLines.h"
#include "core/overlap.h"
#include "core/rasterizer.h"
#include "core/round.h"
#include "core/stroke.h"
#include "core/svg.h"
#include "core/visibility.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <chrono>
#include <cmath>

using namespace pxr;

namespace ulr {

namespace {

StyleTable makeStyles(const Scene& scene, const StyleSettings& settings, const Frame& frame)
{
    return StyleTable(settings, [&scene](const pxr::SdfPath& id) { return scene.findStyle(id); }, frame.fullHeight);
}

// The strokes of a picture, not yet in dashes. `bases` gets the first style of each of the scene's instances.
bool findStrokes(Scene& scene, const Frame& frame, const std::function<bool()>& cancelled, StyleTable* table,
                 Strokes* strokes, RenderStats* stats, std::vector<int>* bases)
{
    if (!scene.commit(frame, cancelled))
        return false;

    StyleTable& styles = *table;
    std::vector<int>& styleBases = *bases;
    std::vector<int> ofMesh;
    const Mesh* mesh = nullptr;
    for (const Instance& instance : scene.instances())
    {
        // The instances of a mesh follow each other.
        if (instance.mesh != mesh)
        {
            mesh = instance.mesh;
            ofMesh.clear();
            for (const StyleBinding& binding : mesh->placement.styles)
                ofMesh.push_back(styles.add(binding));
        }
        styleBases.push_back(ofMesh[size_t(instance.styles)]);
    }

    // Where surfaces meet, for the instances that show it.
    std::vector<char> wanted;
    for (const int base : styleBases)
    {
        const int visible = base + StyleTable::index(kLineIntersection, false);
        wanted.push_back(styles.draws(visible) || styles.draws(base + StyleTable::index(kLineIntersection, true)) ||
                         (!scene.mirrors().empty() && styles.draws(StyleTable::reflectionOf(visible))) ||
                         (scene.hasClear() && styles.drawsThrough(visible)));
    }
    if (!scene.intersect(wanted, cancelled))
        return false;

    std::vector<Segment> segments;
    if (!findSegments(scene, frame, styles, styleBases, cancelled, &segments))
        return false;
    joinSegments(segments, styles, strokes, frame.settings.creaseAngle);
    stats->instances = scene.instances().size();
    stats->built = scene.builtCount();
    stats->mirrors = styles.drawsReflections() ? scene.mirrors().size() : 0;
    stats->leftOutMirrors = styles.drawsReflections() ? scene.leftOutMirrors() : std::string();
    stats->segments = segments.size();
    stats->strokes = strokes->strokes.size();
    return !cancelled();
}

// What moves, once the lines of the frame are as they stay.
bool addMotion(Scene& scene, const Frame& frame, const std::vector<int>& styleBases,
               const std::function<bool()>& cancelled, StyleTable* styles, Strokes* strokes, RenderStats* stats)
{
    MotionStats motion;
    if (!drawMotion(scene, frame, styleBases, cancelled, styles, strokes, &motion))
        return false;
    stats->motionLines = motion.lines;
    stats->multiples = motion.multiples;
    return true;
}

// See weighLine().
double middleDistance(const Scene& scene, const Frame& frame)
{
    const GfRange3d box = scene.bounds();
    if (frame.projection[3][3] != 0.0 || box.IsEmpty())
        return 0.0;
    const GfVec3d eye = frame.view.GetInverse().ExtractTranslation();
    // From within the scene its middle may be anywhere, even at the camera: a quarter of the size is the least.
    // Turning the camera changes nothing.
    const double least = 0.25 * box.GetSize().GetLength();
    return std::sqrt((box.GetMidpoint() - eye).GetLengthSq() + least * least);
}

// How many pixels a line lies before its place. It is as wide as its pixels are, but has the depth of
// its middle: half of it would be behind a surface that rises towards the camera, such as a host's
// grid or another renderer's picture, and come out dotted.
constexpr double kLift = 4.0;

void liftLines(const Frame& frame, Image* image)
{
    const GfMatrix4d& p = frame.projection;
    const double pixel = pixelSize(frame);
    WorkParallelForN(image->depth.size(), [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i)
        {
            if (image->primId[i] < 0)
                continue;
            const double depth = 2.0 * double(image->depth[i]) - 1.0;
            double z = (p[3][2] - depth * p[3][3]) / (depth * p[2][3] - p[2][2]);
            // The clip space's w is the distance, or 1 without a perspective.
            z += kLift * pixel * std::abs(z * p[2][3] + p[3][3]);
            const double w = z * p[2][3] + p[3][3];
            const double lifted = w > 0.0 ? 0.5 * (z * p[2][2] + p[3][2]) / w + 0.5 : 0.0;
            image->depth[i] = std::clamp(float(lifted), 0.0f, image->depth[i]);
        }
    });
}

// The strokes as they are, on nothing but the sheet if it shows.
bool drawLines(const Scene& scene, const Frame& frame, const Strokes& strokes, const StyleTable& styles,
               const std::function<bool()>& cancelled, Image* image)
{
    if (!rasterize(strokes, styles, frame.window, image, cancelled))
        return false;
    // Where hidden lines are drawn, surfaces hide nothing.
    const bool hides = frame.settings.hideOccluded && !styles.drawsHidden();
    return !hasBlur(frame) || blurLines(frame, hides ? &scene : nullptr, cancelled, image);
}

// Image::reflected and Image::direct. `isWhole`: whether the color of the image has no sheet in it.
bool drawParts(const Scene& scene, const Frame& frame, StyleTable& styles, bool isWhole,
               const std::function<bool()>& cancelled, Strokes* strokes, Image* image)
{
    const std::vector<Stroke> all = std::move(strokes->strokes);
    std::vector<Stroke> parts[2];
    for (const Stroke& stroke : all)
        parts[StyleTable::isReflection(stroke.style) ? 0 : 1].push_back(stroke);
    std::vector<float>* const colors[2] = {&image->reflected, &image->direct};
    const bool isPaler = styles.showReflectionsWhole();
    for (int i = 0; i < 2; ++i)
    {
        if (isWhole && parts[i].size() == all.size() && !(i == 0 && isPaler))
        {
            *colors[i] = image->color;
            continue;
        }
        Image part;
        part.reset(image->width, image->height);
        strokes->strokes = std::move(parts[i]);
        if (!strokes->strokes.empty() && !drawLines(scene, frame, *strokes, styles, cancelled, &part))
            return false;
        *colors[i] = std::move(part.color);
    }
    return true;
}

// Pixels that a curve may be off in a preview. The time goes into finding lines and not into drawing them, and coarser
// surfaces have far fewer edges and faces to look at.
constexpr float kPreviewTolerance = 1.0f;

Settings previewOf(Settings settings)
{
    settings.curveTolerance = std::max(settings.curveTolerance, kPreviewTolerance);
    settings.depthOfField = false;
    return settings;
}

}  // namespace

bool render(Scene& scene, const Frame& wanted, const std::function<bool()>& cancelled, Image* image,
            RenderStats* stats)
{
    const auto start = std::chrono::steady_clock::now();
    Frame frame = wanted;
    if (frame.settings.preview)
        frame.settings = previewOf(frame.settings);
    image->reset(frame.width, frame.height);
    // No lens blurs the sheet: the drawing is blurred, and then lies on it.
    const bool isBlurred = hasBlur(frame);
    StyleSettings look = frame.settings.styles;
    if (isBlurred)
        look.paper.show = false;
    StyleTable styles = makeStyles(scene, look, frame);
    Strokes strokes;
    std::vector<int> styleBases;
    if (!findStrokes(scene, frame, cancelled, &styles, &strokes, stats, &styleBases))
        return false;
    const bool hasHand = styles.hasHand();
    if (hasHand)
    {
        // Two plain lines at one place look like one. By hand they would be two that wobble apart.
        removeCovered(styles, frame.settings.curveTolerance, &strokes);
        joinEnds(styles, frame.settings.curveTolerance, &strokes);
    }
    if (frame.settings.roundMeshes == RoundMeshes::kAlways)
        roundLines(frame.settings.curveTolerance, &strokes);
    if (!addMotion(scene, frame, styleBases, cancelled, &styles, &strokes, stats))
        return false;
    addUnderlines(styles, &strokes);
    if (hasHand)
        drawByHand(styles, pixelSize(frame), middleDistance(scene, frame), &strokes);
    cutDashes(styles, &strokes);
    if (!drawLines(scene, frame, strokes, styles, cancelled, image))
        return false;
    if (frame.inParts)
    {
        const bool isWhole = !styles.paper().show;
        styles.hideSheet();
        if (!drawParts(scene, frame, styles, isWhole, cancelled, &strokes, image))
            return false;
    }
    if (isBlurred && frame.settings.styles.paper.show)
    {
        Paper sheet = styles.paper();
        sheet.show = true;
        laySheet(sheet, frame.window, image);
    }
    liftLines(frame, image);
    stats->seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return true;
}

bool renderSvg(Scene& scene, const Frame& frame, const std::function<bool()>& cancelled, std::string* svg)
{
    Frame clipped = frame;
    clipped.settings.visibility = Visibility::kClip;
    StyleTable styles = makeStyles(scene, clipped.settings.styles, clipped);
    Strokes strokes;
    RenderStats stats;
    std::vector<int> styleBases;
    if (!findStrokes(scene, clipped, cancelled, &styles, &strokes, &stats, &styleBases))
        return false;
    // Curves that are the same can be this far from each other, as they are made of different pieces.
    removeCovered(styles, clipped.settings.curveTolerance, &strokes);
    joinEnds(styles, clipped.settings.curveTolerance, &strokes);
    if (clipped.settings.roundMeshes != RoundMeshes::kNever)
        roundLines(clipped.settings.curveTolerance, &strokes);
    if (!addMotion(scene, clipped, styleBases, cancelled, &styles, &strokes, &stats))
        return false;
    addUnderlines(styles, &strokes);
    drawByHand(styles, pixelSize(frame), middleDistance(scene, frame), &strokes);
    *svg = toSvg(strokes, styles, clipped.window, clipped.settings.curveTolerance);
    return true;
}

}  // namespace ulr
