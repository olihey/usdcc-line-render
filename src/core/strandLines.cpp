#include "core/strandLines.h"

#include "core/noise.h"
#include "core/paint.h"

#include <pxr/base/gf/vec2d.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Strands that one thread works on at a time. The same for every picture, so that the strokes come in the same order.
constexpr size_t kBlock = 256;
// Pixels, as lengths of a style are. A strand is nowhere thinner, what is seen of it is not shorter, and around each
// strand this much counts as coat.
constexpr double kThinnest = 0.4, kShortest = 1.5, kCoatRadius = 1.0;
// Between two points of a curve a surface is looked for every so many pixels, but not more often than this.
constexpr double kLook = 4.0;
constexpr int kMostLooks = 64;
// The part of the way from the camera that a surface may be before a place without hiding it: a strand starts on one.
constexpr double kOnSurface = 1e-4;
// How dark a place in a shadow is at least, and how much of a surface's projected size counts at its rim.
constexpr double kInShadow = 0.85, kLeastFacing = 0.35;

double smoothStep(double from, double to, double x)
{
    return ease(std::clamp((x - from) / (to - from), 0.0, 1.0));
}

// The same number for the same path, in every run.
uint32_t keyOf(const SdfPath& path)
{
    uint32_t key = 2166136261u;
    for (const char c : path.GetString())
        key = (key ^ uint32_t(uint8_t(c))) * 16777619u;
    return key;
}

// The camera of a frame, and where it sees a place.
class Camera
{
public:
    explicit Camera(const Frame& frame)
        : _window(frame.window), _view(frame.view), _toClip(frame.view * frame.projection),
          _fromClip(_toClip.GetInverse()), _hasPerspective(frame.projection[3][3] == 0.0), _pixel(pixelSize(frame))
    {
        const GfMatrix4d fromView = frame.view.GetInverse();
        _eye = fromView.ExtractTranslation();
        _back = fromView.TransformDir(GfVec3d(0, 0, 1)).GetNormalized();
    }

    struct Seen
    {
        GfVec2d clip{0.0};      // from -1 to 1 in the window
        GfVec2f p{0.0f};        // pixels
        float depth = 0.0f;     // 0 at the near plane, 1 at the far one
        double distance = 0.0;  // along the camera's axis
        bool isInside = false;  // before the camera, and not too far beyond the window to be followed
    };
    Seen at(const GfVec3d& world) const
    {
        const GfVec4d clip = GfVec4d(world[0], world[1], world[2], 1.0) * _toClip;
        Seen seen;
        if (clip[3] <= 1e-12)
            return seen;
        seen.clip = GfVec2d(clip[0], clip[1]) / clip[3];
        seen.p = GfVec2f(float(_window.GetMinX() + (seen.clip[0] * 0.5 + 0.5) * _window.GetWidth()),
                         float(_window.GetMinY() + (seen.clip[1] * 0.5 + 0.5) * _window.GetHeight()));
        const double depth = clip[2] / clip[3];
        seen.depth = float(depth * 0.5 + 0.5);
        seen.distance = -_view.Transform(world)[2];
        seen.isInside = std::abs(seen.clip[0]) <= kGuard && std::abs(seen.clip[1]) <= kGuard && std::abs(depth) <= 1.0;
        return seen;
    }
    // One long, from a place towards the camera.
    GfVec3d toEye(const GfVec3d& world) const { return _hasPerspective ? (_eye - world).GetNormalized() : _back; }
    // Where the way from the camera to a place starts.
    GfVec3d start(const Seen& seen) const { return _fromClip.Transform(GfVec3d(seen.clip[0], seen.clip[1], -1.0)); }
    // How many pixels a length of 1 is that far away.
    double pixelsAt(double distance) const { return 1.0 / (_pixel * (_hasPerspective ? distance : 1.0)); }
    // What the numbers of a place on an object are divided by: see StrokePoint::place.
    double divisor(double distance) const { return _hasPerspective ? distance : 1.0; }
    const GfRect2i& window() const { return _window; }

private:
    GfRect2i _window;
    GfMatrix4d _view, _toClip, _fromClip;
    bool _hasPerspective;
    double _pixel;
    GfVec3d _eye, _back;
};

// How far away the nearest strand is at each pixel. Threads may add to it at once: the nearest is the same in any order.
struct Coat
{
    GfRect2i window;
    std::vector<std::atomic<float>> nearest;

    bool isThere() const { return !nearest.empty(); }
    void reset(const GfRect2i& size)
    {
        window = size;
        nearest = std::vector<std::atomic<float>>(size_t(size.GetWidth()) * size_t(size.GetHeight()));
        for (std::atomic<float>& there : nearest)
            there.store(std::numeric_limits<float>::infinity(), std::memory_order_relaxed);
    }
    float at(const GfVec2f& p) const
    {
        const int x = int(std::floor(p[0])) - window.GetMinX(), y = int(std::floor(p[1])) - window.GetMinY();
        if (x < 0 || y < 0 || x >= window.GetWidth() || y >= window.GetHeight())
            return std::numeric_limits<float>::infinity();
        return nearest[size_t(y) * size_t(window.GetWidth()) + size_t(x)].load(std::memory_order_relaxed);
    }
    // A piece of a strand, `radius` pixels wide to each side.
    void add(const Camera::Seen& a, const Camera::Seen& b, int radius)
    {
        const int width = window.GetWidth(), height = window.GetHeight();
        const int steps = std::max(1, int(std::ceil((b.p - a.p).GetLength())));
        for (int s = 0; s <= steps; ++s)
        {
            const float t = float(s) / float(steps), distance = float(a.distance + (b.distance - a.distance) * t);
            const GfVec2f p = a.p + (b.p - a.p) * t;
            const int x = int(std::floor(p[0])) - window.GetMinX(), y = int(std::floor(p[1])) - window.GetMinY();
            for (int v = std::max(0, y - radius); v <= std::min(height - 1, y + radius); ++v)
                for (int u = std::max(0, x - radius); u <= std::min(width - 1, x + radius); ++u)
                    if ((u - x) * (u - x) + (v - y) * (v - y) <= radius * radius)
                    {
                        std::atomic<float>& there = nearest[size_t(v) * size_t(width) + size_t(u)];
                        float before = there.load(std::memory_order_relaxed);
                        while (distance < before &&
                               !there.compare_exchange_weak(before, distance, std::memory_order_relaxed))
                        {
                        }
                    }
        }
    }
};

// The curves of one instance, and how they are drawn in this picture.
struct Job
{
    const Strands* strands = nullptr;
    const StrandLook* look = nullptr;
    GfMatrix4d toWorld{1.0};
    double scale = 1.0;  // of lengths in the world against those of the curves
    int style = 0;
    double pen = 0.0;  // pixels: the width of the style
    bool isChosen = false, hasCoat = false;
    int primId = -1, instanceId = 0;
    uint32_t key = 0;
    std::vector<uint32_t> drawn;  // the strands that are looked at, in their order
    std::vector<char> isBehind;   // for each of those, whether it starts where the surface faces away from the camera

    GfVec3d point(size_t i) const { return toWorld.Transform(GfVec3d(strands->points()[i])); }
};

// What one thread found: strokes whose points count from 0.
struct Found
{
    std::vector<StrokePoint> points;
    std::vector<Stroke> strokes;
};

class Drawer
{
public:
    Drawer(const Scene& scene, const Frame& frame, double scale)
        : _scene(scene), _camera(frame), _hides(frame.settings.hideOccluded), _scale(scale)
    {
        const std::optional<GfVec3d>& light = frame.settings.markLight;
        const double length = light ? light->GetLength() : 0.0;
        _light = length > 0.0 && std::isfinite(length)
                     ? *light / length
                     : frame.view.GetInverse().TransformDir(GfVec3d(kLight)).GetNormalized();
        const GfRange3d bounds = scene.bounds();
        _reach = bounds.IsEmpty() ? 0.0 : 2.0 * bounds.GetSize().GetLength();
    }

    const Camera& camera() const { return _camera; }
    Coat& coat() { return _coat; }

    // Whether a strand is drawn: if its `number`, from 0 to 1, is below the part of the strands like it that are
    // wanted where it starts. `isBehind` is whether the surface faces away from the camera there.
    bool isWanted(const Job& job, size_t strand, double number, bool* isBehind) const
    {
        *isBehind = false;
        const size_t first = job.strands->firsts()[strand], end = job.strands->firsts()[strand + 1];
        const GfVec3d root = job.point(first);
        const Camera::Seen seen = _camera.at(root);
        if (!seen.isInside)
            return false;
        // As many as there would be if all were wanted, which is few of a dense groom: the others need no rays.
        const double pixels = _camera.pixelsAt(seen.distance), spacing = std::max(double(job.look->spacing) * _scale, 1e-3);
        const double area = double((*job.strands->areas())[strand]) * job.scale * job.scale;
        const double most = area * pixels * pixels / (spacing * spacing);
        if (number >= most * (std::max(kStrandRim, double(job.look->shadow)) + kStrandRest))
            return false;
        // Which way the surface faces there: a ray back along the start of the strand meets it. Nothing else says
        // what a strand grows on.
        GfVec3d way(0.0);
        for (size_t i = first + 1; i < end && way.GetLengthSq() <= 0.0; ++i)
            way = job.point(i) - root;
        const GfVec3d toEye = _camera.toEye(root);
        GfVec3d normal = way.GetLengthSq() > 0.0 ? way.GetNormalized() : toEye;
        Faces faces{{-1, -1}, {-1, -1}};
        if (way.GetLengthSq() > 0.0)
        {
            const usdcc_npr::Seen skin = _scene.firstSeen(root + way * 0.5, root - way * 0.5);
            if (skin.instance >= 0)
            {
                const Instance& instance = _scene.instances()[size_t(skin.instance)];
                normal = instance.transform.GetInverse().GetTranspose()
                             .TransformDir(instance.mesh->triangleNormals()[size_t(skin.triangle)]).GetNormalized();
                if (GfDot(normal, way) < 0.0)
                    normal = -normal;
                faces = {{skin.instance, skin.instance}, {skin.triangle, -1}};
            }
        }
        const double facing = GfDot(normal, toEye);
        *isBehind = facing < 0.0;
        // Also a little behind the rim: what grows there stands out over it.
        const double rim = smoothStep(-0.45, -0.15, facing) * (1.0 - smoothStep(0.05, 0.5, facing));
        double dark = 0.0;
        if (facing > 0.0 && job.look->shadow > 0.0f)
        {
            dark = std::clamp(1.0 - 1.25 * GfDot(normal, _light), 0.0, 1.0);
            if (dark < kInShadow && faces.instance[0] >= 0 && _reach > 0.0 &&
                _scene.shaded(root, root + _light * _reach, faces))
                dark = kInShadow;
            dark = std::pow(dark, 1.5);
        }
        const double weight = std::max(kStrandRim * rim, double(job.look->shadow) * dark) + (facing > 0.0 ? kStrandRest : 0.0);
        return number < weight * most * std::max(std::abs(facing), kLeastFacing);
    }

    // Puts all strands of a job into the coat. False when `cancelled` stopped it.
    bool cover(const Job& job, const std::function<bool()>& cancelled)
    {
        const int radius = std::max(1, int(std::lround(kCoatRadius * _scale)));
        const std::vector<size_t>& firsts = job.strands->firsts();
        std::atomic<bool> stopped{false};
        WorkParallelForN(
            firsts.size() - 1,
            [&](size_t begin, size_t end) {
                if (stopped || cancelled())
                {
                    stopped = true;
                    return;
                }
                for (size_t s = begin; s < end; ++s)
                {
                    Camera::Seen before = _camera.at(job.point(firsts[s]));
                    for (size_t i = firsts[s] + 1; i < firsts[s + 1]; ++i)
                    {
                        const Camera::Seen here = _camera.at(job.point(i));
                        if (before.isInside && here.isInside)
                            _coat.add(before, here, radius);
                        before = here;
                    }
                }
            },
            kBlock);
        return !stopped;
    }

    // What is seen of one strand, each run a stroke.
    void draw(const Job& job, size_t strand, bool isBehind, Found* found) const
    {
        const Strands& strands = *job.strands;
        const size_t first = strands.firsts()[strand], count = strands.firsts()[strand + 1] - first;
        const bool hasWidths = !strands.widths().empty();
        // A place on the strand: a point of it, or one between two that are far apart in the picture.
        struct Place
        {
            GfVec3d world, own;
            double width = 0.0;  // in the world
            bool isPoint = false;
        };
        thread_local std::vector<Place> places;
        places.clear();
        double length = 0.0;
        Camera::Seen before;
        for (size_t k = 0; k < count; ++k)
        {
            Place place;
            place.own = GfVec3d(strands.points()[first + k]);
            place.world = job.toWorld.Transform(place.own);
            place.width = hasWidths ? double(strands.widths()[first + k]) * job.scale : 0.0;
            place.isPoint = true;
            const Camera::Seen seen = _camera.at(place.world);
            if (k > 0)
            {
                const Place from = places.back();
                length += (place.world - from.world).GetLength();
                // So that something thin between two points of a wire hides it.
                const bool isKnown = seen.isInside && before.isInside;
                const int steps = isKnown ? std::min(int(double((seen.p - before.p).GetLength()) / (kLook * _scale)), kMostLooks)
                                          : kMostLooks / 4;
                for (int i = 1; i <= steps; ++i)
                {
                    const double t = double(i) / double(steps + 1);
                    places.push_back({from.world + (place.world - from.world) * t, from.own + (place.own - from.own) * t,
                                      from.width + (place.width - from.width) * t, false});
                }
            }
            places.push_back(place);
            before = seen;
        }
        // The coat hides the far end of a strand that starts on the far side. Under the tips of the others it goes on
        // to where it starts, and a strand of the near side is not asked at all: fur that stands up is many strands
        // deep at its rim, and the coat would leave the ends of them only.
        size_t shown = places.size();
        if (isBehind && job.hasCoat && _coat.isThere())
        {
            const double deep = double(job.look->coat) * length;
            while (shown > 0 && !_isInCoat(places[shown - 1].world, deep))
                --shown;
            if (shown == 0)
                return;
        }
        // The pen is at least as wide as its style where the strand starts, and gets thin as the strand does.
        const double pen = hasWidths && places[0].width > 0.0 ? job.pen / places[0].width : 0.0;

        size_t runStart = found->points.size();
        StrokeEnd startEnd = kEndPoint;
        bool isWhole = shown == places.size();
        const auto add = [&](const Place& place) {
            const Camera::Seen seen = _camera.at(place.world);
            StrokePoint point;
            point.p = seen.p;
            point.depth = seen.depth;
            const double pixels = _camera.pixelsAt(seen.distance);
            point.width = float(std::max(hasWidths ? place.width * std::max(pixels, pen) : job.pen, kThinnest * _scale));
            const bool isFirst = found->points.size() == runStart;
            point.distance = isFirst ? 0.0f : found->points.back().distance + (seen.p - found->points.back().p).GetLength();
            point.primId = job.primId;
            point.instanceId = job.instanceId;
            point.elementId = int(strand);
            const GfVec3d own = place.own * job.scale;
            point.place = GfVec4d(own[0], own[1], own[2], 1.0) / _camera.divisor(seen.distance);
            found->points.push_back(point);
        };
        const auto end = [&](StrokeEnd why) {
            const size_t size = found->points.size() - runStart;
            if (size >= 2 && double(found->points.back().distance) >= kShortest * _scale)
            {
                Stroke stroke{runStart, found->points.size(), job.style, 0, false, false, false};
                stroke.ends[0] = startEnd;
                stroke.ends[1] = why;
                stroke.brush = scramble(uint32_t(strand) ^ job.key) | 1u;
                found->strokes.push_back(stroke);
            }
            else
                found->points.resize(runStart);
            runStart = found->points.size();
        };
        // Between two places, of which one is seen.
        const auto between = [](const Place& a, const Place& b, double t) {
            return Place{a.world + (b.world - a.world) * t, a.own + (b.own - a.own) * t, a.width + (b.width - a.width) * t,
                         false};
        };
        bool wasSeen = false;
        StrokeEnd whyNot = kEndHidden;
        for (size_t k = 0; k < places.size(); ++k)
        {
            StrokeEnd why = kEndHidden;
            // Beyond what the coat shows there is nothing, and up to there it is not asked again.
            const bool isSeen = k < shown && _sees(places[k].world, &why);
            if (k > 0 && isSeen != wasSeen)
            {
                // Where between the two places the strand comes into sight or leaves it.
                const Place& in = places[isSeen ? k : k - 1];
                const Place& out = places[isSeen ? k - 1 : k];
                const bool isCoat = !isSeen && k == shown;
                const double deep = isCoat ? double(job.look->coat) * length : 0.0;
                double a = 0.0, b = 1.0;
                for (int i = 0; i < 5; ++i)
                {
                    const double middle = 0.5 * (a + b);
                    const GfVec3d world = in.world + (out.world - in.world) * middle;
                    StrokeEnd unused = kEndHidden;
                    ((isCoat ? _isInCoat(world, deep) : _sees(world, &unused)) ? a : b) = middle;
                }
                if (isSeen)
                    startEnd = whyNot;
                add(between(in, out, a));
            }
            if (isSeen)
            {
                if (k == 0)
                    startEnd = kEndPoint;
                if (places[k].isPoint)
                    add(places[k]);
            }
            else
            {
                isWhole = false;
                whyNot = why;
                if (wasSeen)
                    end(why);
            }
            wasSeen = isSeen;
        }
        const size_t strokesBefore = found->strokes.size();
        if (wasSeen)
            end(kEndPoint);
        // A curve that goes around, and all of which is seen, has no ends.
        if (strands.isClosed() && isWhole && found->strokes.size() > strokesBefore)
            found->strokes.back().closed = true;
    }

private:
    // Whether surfaces let a place of a strand be seen. `why` says why not.
    bool _sees(const GfVec3d& world, StrokeEnd* why) const
    {
        const Camera::Seen seen = _camera.at(world);
        if (!seen.isInside)
        {
            *why = kEndCut;
            return false;
        }
        *why = kEndHidden;
        return !_hides || _scene.firstHit(_camera.start(seen), world) >= 1.0 - kOnSurface;
    }
    // Whether a place is less than `deep` behind the nearest strand there. Beside the picture nothing is.
    bool _isInCoat(const GfVec3d& world, double deep) const
    {
        const Camera::Seen seen = _camera.at(world);
        return !seen.isInside || seen.distance <= double(_coat.at(seen.p)) + deep;
    }

    const Scene& _scene;
    Camera _camera;
    bool _hides;
    double _scale;  // pixels of this picture for a pixel of the settings
    GfVec3d _light;
    double _reach;  // how far away something can throw a shadow
    Coat _coat;
};

}  // namespace

bool addStrands(const Scene& scene, const Frame& frame, const std::function<bool()>& cancelled, StyleTable* styles,
                Strokes* strokes, StrandStats* stats)
{
    *stats = {};
    if (scene.strands().empty())
        return true;
    std::vector<Job> jobs;
    for (const StrandsInstance& instance : scene.strands())
    {
        const StrandPlacement& placement = *instance.placement;
        const StrandLook& look = placement.look;
        const size_t count = instance.strands->count();
        const size_t binding = size_t(placement.instanceStyles[size_t(instance.index)]);
        const int style = styles->add(placement.styles[binding]) + StyleTable::index(kLineAuthored, false);
        if (look.draw == StrandLook::Draw::kNone || !styles->draws(style))
            continue;
        Job job;
        job.strands = instance.strands;
        job.look = &look;
        job.toWorld = placement.instances[size_t(instance.index)];
        job.scale = std::cbrt(std::abs(job.toWorld.GetDeterminant3()));
        job.style = style;
        job.pen = double(styles->styles()[size_t(style)].width);
        job.isChosen = look.draw == StrandLook::Draw::kChosen || (look.draw == StrandLook::Draw::kAuto && count > kMostWires);
        job.hasCoat = job.isChosen && look.coat > 0.0f && frame.settings.hideOccluded;
        job.primId = placement.primId;
        job.instanceId = instance.index;
        job.key = scramble(keyOf(*instance.id) + uint32_t(instance.index));
        jobs.push_back(std::move(job));
        ++stats->prims;
        stats->strands += count;
    }
    if (jobs.empty())
        return true;

    Drawer drawer(scene, frame, styles->scale());
    std::atomic<bool> stopped{false};
    for (Job& job : jobs)
    {
        const size_t count = job.strands->count();
        std::vector<char> isDrawn(count, 1);
        if (job.isChosen)
            WorkParallelForN(count, [&](size_t begin, size_t end) {
                if (stopped || cancelled())
                {
                    stopped = true;
                    return;
                }
                for (size_t s = begin; s < end; ++s)
                {
                    bool isBehind = false;
                    if (drawer.isWanted(job, s, unitOf(uint32_t(s), job.key, 77u), &isBehind))
                        isDrawn[s] = isBehind ? 2 : 1;
                    else
                        isDrawn[s] = 0;
                }
            });
        if (stopped)
            return false;
        for (size_t s = 0; s < count; ++s)
            if (isDrawn[s])
            {
                job.drawn.push_back(uint32_t(s));
                job.isBehind.push_back(isDrawn[s] == 2);
            }
        stats->drawn += job.drawn.size();
        if (job.hasCoat)
        {
            if (!drawer.coat().isThere())
                drawer.coat().reset(frame.window);
            if (!drawer.cover(job, cancelled))
                return false;
        }
    }

    for (const Job& job : jobs)
    {
        std::vector<Found> found((job.drawn.size() + kBlock - 1) / kBlock);
        WorkParallelForN(found.size(), [&](size_t begin, size_t end) {
            for (size_t block = begin; block < end; ++block)
            {
                if (stopped || cancelled())
                {
                    stopped = true;
                    return;
                }
                const size_t last = std::min(job.drawn.size(), (block + 1) * kBlock);
                for (size_t i = block * kBlock; i < last; ++i)
                    drawer.draw(job, job.drawn[i], job.isBehind[i] != 0, &found[block]);
            }
        });
        if (stopped)
            return false;
        for (const Found& part : found)
        {
            const size_t offset = strokes->points.size();
            strokes->points.insert(strokes->points.end(), part.points.begin(), part.points.end());
            for (Stroke stroke : part.strokes)
            {
                stroke.begin += offset;
                stroke.end += offset;
                stroke.line = strokes->strokes.size();
                strokes->strokes.push_back(stroke);
                ++stats->strokes;
            }
        }
    }
    return !cancelled();
}

}  // namespace usdcc_npr
