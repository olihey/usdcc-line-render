// Marks on solid surfaces, without Hydra: how much ink there is, where it is, and what stays as it is.
#include "core/renderer.h"
#include "core/scene.h"
#include "core/surfaceTone.h"
#include "solids.h"

#include <pxr/base/gf/rotation.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace pxr;
using namespace usdcc_npr;

namespace {

const GfVec3d kAslant = GfVec3d(-0.8, 0.9, 1.0).GetNormalized();

MarkEdits engraved(float spacing = 9.0f)
{
    MarkEdits marks;
    marks.marks = SurfaceMarks::kEngraving;
    marks.spacing = spacing;
    return marks;
}

// Each mesh has the next number as its id.
struct Things
{
    Scene scene;
    int count = 0;

    void add(const MeshInput& input, const MarkEdits& marks, const std::vector<GfMatrix4d>& instances = {GfMatrix4d(1.0)},
             const std::optional<float>& through = std::nullopt)
    {
        const auto mesh = std::make_shared<Mesh>();
        mesh->build(input);
        Placement placement;
        placement.instances = instances;
        placement.styles = {{}};
        placement.styles[0].marks = marks;
        placement.instanceStyles.assign(instances.size(), 0);
        placement.primId = count;
        placement.transmission = through;
        scene.setMesh(SdfPath("/Mesh" + std::to_string(count++)), mesh, placement);
        scene.applyEdits();
    }
};

// Marks alone, whose lengths are pixels of the picture.
Frame marksOnly(Frame frame, const GfVec3d& light = kAslant)
{
    frame.settings.styles.referenceHeight = 0.0f;
    frame.settings.styles.line.show = false;
    frame.settings.pickSurfaces = false;
    frame.settings.markLight = light;
    return frame;
}

Frame turned(Frame frame, double degrees)
{
    frame.view = GfMatrix4d().SetRotate(GfRotation(GfVec3d(0.2, 1, 0), degrees)) * frame.view;
    return frame;
}

Image draw(Scene* scene, const Frame& frame, RenderStats* stats = nullptr)
{
    Image image;
    RenderStats own;
    check(render(*scene, frame, kGoOn, &image, stats ? stats : &own), "a picture is drawn");
    return image;
}

std::string fileOf(Scene* scene, const Frame& frame)
{
    std::string svg;
    check(renderSvg(*scene, frame, kGoOn, &svg), "a file is made");
    return svg;
}

float inkAt(const Image& image, int x, int y) { return image.color[4 * (size_t(y) * size_t(image.width) + size_t(x)) + 3]; }

// The mean of the ink in the middle part of a picture, `part` of it to each side.
double inkOf(const Image& image, double part = 1.0)
{
    double sum = 0.0;
    size_t count = 0;
    for (int y = int(image.height * 0.5 * (1.0 - part)); y < int(image.height * 0.5 * (1.0 + part)); ++y)
        for (int x = int(image.width * 0.5 * (1.0 - part)); x < int(image.width * 0.5 * (1.0 + part)); ++x)
            sum += double(inkAt(image, x, y)), ++count;
    return sum / double(count);
}

// Its lines cover as much of a sheet as its tone says, however far apart they are and from wherever it is seen.
void testInk()
{
    const double tones[] = {0.35, 0.5, 0.66};
    for (const bool isParallel : {true, false})
        for (const float spacing : {5.0f, 9.0f, 20.0f})
            for (const double tilt : {0.0, 50.0, 75.0})
                for (const double tone : tones)
                {
                    const GfRotation turn(GfVec3d(1, 0.3, 0), tilt);
                    const GfVec3d normal = turn.TransformDir(GfVec3d(0, 0, 1));
                    // The light by which an open place has this tone.
                    const double facing = std::pow(std::max(0.66 - tone, 0.0) / 0.78, 1.25);
                    const GfVec3d light = normal * facing + GfCross(normal, GfVec3d(0.1, 0.9, 0.2)).GetNormalized() *
                                                                std::sqrt(1.0 - facing * facing);
                    Things things;
                    things.add(sheet(30.0f), engraved(spacing), {GfMatrix4d().SetRotate(turn)});
                    const double ink = inkOf(draw(&things.scene, marksOnly(frameOf(360, 360, isParallel), light)), 0.8);
                    const double due = 0.86 * std::pow(tone, 1.25);
                    // Lines that are thinner than a pixel can show are left out, which are more where they are close.
                    if (!isNear(ink, due, (spacing < 6.0f ? 0.1 : 0.05) * due + 0.01))
                        check(false, "tone " + text(tone) + " spacing " + text(spacing) + " tilt " + text(tilt) +
                                         (isParallel ? "" : " perspective") + ": " + text(ink) + " for " + text(due));
                }
    // A pale pen on a dark ground, and two layers.
    Things things;
    things.add(sheet(30.0f), engraved());
    const Frame lit = marksOnly(frameOf(360, 360), GfVec3d(0, 0, 1)), dark = marksOnly(frameOf(360, 360), GfVec3d(1, 0, -1));
    check(inkOf(draw(&things.scene, lit)) == 0.0, "where all light falls is no ink");
    const double plain = inkOf(draw(&things.scene, dark), 0.8);
    MarkEdits pale = engraved();
    pale.isOfLight = true;
    Things others;
    others.add(sheet(30.0f), pale);
    check(isNear(inkOf(draw(&others.scene, lit), 0.8), 0.86, 0.03), "marks of light are widest there");
    MarkEdits crossed = engraved();
    crossed.isCrossed = true;
    Things both;
    both.add(sheet(30.0f), crossed);
    RenderStats one, two;
    draw(&things.scene, dark, &one);
    const double inkOfBoth = inkOf(draw(&both.scene, dark, &two), 0.8);
    check(two.surfaceMarks > one.surfaceMarks * 3 / 2, "crossed ones have a second layer where it is dark: " +
                                                           std::to_string(one.surfaceMarks) + ", " +
                                                           std::to_string(two.surfaceMarks));
    check(plain > 0.4 && inkOfBoth > 0.3, "and both have ink: " + text(plain) + ", " + text(inkOfBoth));
}

// Both in one mesh.
MeshInput joined(MeshInput a, const MeshInput& b)
{
    const int first = int(a.points.size()), face = int(a.triangles.size());
    a.points.insert(a.points.end(), b.points.begin(), b.points.end());
    for (size_t i = 0; i < b.triangles.size(); ++i)
    {
        a.triangles.push_back(b.triangles[i] + GfVec3i(first));
        a.triangleFaces.push_back(face + b.triangleFaces[i]);
    }
    return a;
}

// Wide marks end where their object does on both of their sides, at a slant as well.
void testEnds()
{
    MarkEdits wide = engraved(40.0f);
    wide.axis = GfVec3f(1, 1, 0);
    Things things;
    things.add(sheet(1.0f), wide);
    const Image image = draw(&things.scene, marksOnly(frameOf(400, 400), GfVec3d(1, 0, -1)));
    double outside = 0.0, inside = 0.0, atSide = 0.0;
    for (int y = 0; y < 400; ++y)
        for (int x = 0; x < 400; ++x)
        {
            const bool isOn = x >= 99 && x < 301 && y >= 99 && y < 301;
            (isOn ? inside : outside) += double(inkAt(image, x, y));
            if (x >= 104 && x < 108 && y >= 120 && y < 280)
                atSide += double(inkAt(image, x, y)) / (4.0 * 160.0);
        }
    inside /= 202.0 * 202.0;
    check(inside > 0.35 && outside < 300.0, "none of a wide mark is beside the sheet: " + text(outside));
    check(isNear(atSide, inside, 0.12), "and they go up to its side: " + text(atSide) + " of " + text(inside));
}

// Where one part of a mesh covers another, lines end as if they were two.
void testFold()
{
    const MeshInput below = sheet(1.8f, -0.5f), above = sheet(0.8f, 0.7f);
    Things one, two;
    one.add(joined(below, above), engraved());
    two.add(below, engraved());
    two.add(above, engraved());
    for (const bool isParallel : {true, false})
    {
        const Frame frame = turned(marksOnly(frameOf(400, 400, isParallel), GfVec3d(1, 0, -1)), 35.0);
        RenderStats ofOne, ofTwo;
        const Image a = draw(&one.scene, frame, &ofOne), b = draw(&two.scene, frame, &ofTwo);
        size_t off = 0;
        for (int y = 0; y < 400; ++y)
            for (int x = 0; x < 400; ++x)
                off += std::abs(inkAt(a, x, y) - inkAt(b, x, y)) > 0.5f;
        check(ofTwo.surfaceMarks > 40 && ofOne.surfaceMarks == ofTwo.surfaceMarks && off < 100,
              "lines end at a fold: " + std::to_string(ofOne.surfaceMarks) + " and " + std::to_string(ofTwo.surfaceMarks) +
                  ", " + std::to_string(off) + " pixels");
    }
}

// Every mark is on the object that asks for it, and where that is seen.
void testInside()
{
    for (const bool isParallel : {true, false})
    {
        Things things;
        things.add(sheet(6.0f, -1.0f), engraved());
        things.add(ball(60, 0.8), engraved(6.0f), {GfMatrix4d().SetTranslate(GfVec3d(-0.6, 0.4, 0.3)),
                                                   GfMatrix4d().SetScale(GfVec3d(-0.7, 0.5, 0.6)) *
                                                       GfMatrix4d().SetTranslate(GfVec3d(0.9, 0.9, 0.0))});
        things.add(quad({0.1f, -1.5f, 0.4f}, {1.6f, -1.4f, 0.6f}, {1.5f, 0.1f, 0.2f}, {0.2f, 0.0f, 0.9f}), {});
        const Frame frame = marksOnly(frameOf(500, 500, isParallel));
        const Image image = draw(&things.scene, frame);
        std::vector<int> seen(500 * 500, -1);
        const std::vector<char> all(things.scene.instances().size(), 1);
        SurfaceTone tone;
        findTone(things.scene, frame, all, kAslant, kGoOn, &tone);
        for (size_t i = 0; i < seen.size(); ++i)
            if (tone.places[i].instance >= 0)
                seen[i] = things.scene.instances()[size_t(tone.places[i].instance)].mesh->placement.primId;
        size_t marked = 0, wrong = 0, onBare = 0;
        std::map<int, size_t> ink;
        constexpr int kReach = 2;
        for (int y = kReach; y < 500 - kReach; ++y)
            for (int x = kReach; x < 500 - kReach; ++x)
            {
                if (inkAt(image, x, y) < 0.5f)
                    continue;
                ++marked;
                const int id = image.primId[size_t(y) * 500 + size_t(x)];
                ++ink[id];
                onBare += id == 2;
                // As far as half the width of an outline, which lies over it.
                bool isThere = false;
                for (int dy = -kReach; dy <= kReach; ++dy)
                    for (int dx = -kReach; dx <= kReach; ++dx)
                        isThere = isThere || seen[size_t(y + dy) * 500 + size_t(x + dx)] == id;
                wrong += !isThere;
            }
        check(marked > 30000 && ink[0] > 10000 && ink[1] > 5000, "both have marks: " + std::to_string(marked));
        check(wrong == 0, "none is beside its object or on what covers it: " + std::to_string(wrong));
        check(onBare == 0, "what asks for none has none");
    }
}

// How many places on the objects are ink in one picture and paper in the next, as a part of all.
double changedOf(Things* things, const Frame& from, const Frame& to)
{
    const Image a = draw(&things->scene, from);
    SurfaceTone first, second;
    const std::vector<char> all(things->scene.instances().size(), 1);
    findTone(things->scene, from, all, kAslant, kGoOn, &first);
    const Image b = draw(&things->scene, to);
    findTone(things->scene, to, all, kAslant, kGoOn, &second);
    size_t count = 0, changed = 0;
    for (int y = 0; y < from.height; ++y)
        for (int x = 0; x < from.width; ++x)
        {
            const SurfaceTone::Place& place = first.at(x, y);
            if (place.instance < 0)
                continue;
            const GfMatrix4d& transform = things->scene.instances()[size_t(place.instance)].transform;
            const GfVec3d p = (to.view * to.projection).Transform(transform.Transform(GfVec3d(place.own)));
            const int tx = int(std::floor((p[0] + 1.0) * 0.5 * to.width)), ty = int(std::floor((p[1] + 1.0) * 0.5 * to.height));
            if (tx < 0 || ty < 0 || tx >= to.width || ty >= to.height || second.at(tx, ty).instance != place.instance ||
                (second.at(tx, ty).own - place.own).GetLength() > 0.05f)
                continue;
            ++count;
            changed += (inkAt(a, x, y) > 0.5f) != (inkAt(b, tx, ty) > 0.5f);
        }
    check(count > 10000, "places are seen in both: " + std::to_string(count));
    return double(changed) / double(count);
}

// Marks stay where they are on an object when the camera moves.
void testStill()
{
    Things things;
    things.add(ball(60, 1.0), engraved(), {GfMatrix4d().SetTranslate(GfVec3d(0.3, 0.2, 0.2))});
    things.add(sheet(1.7f, -1.0f), engraved());
    const Frame frame = marksOnly(frameOf(400, 400, false));
    double most = 0.0;
    for (int i = 0; i < 6; ++i)
        most = std::max(most, changedOf(&things, turned(frame, i * 1.0), turned(frame, i * 1.0 + 1.0)));
    check(most < 0.1, "a turn of a degree changes little: " + text(most));

    // By whole pixels, all of it moves along.
    const Frame still = marksOnly(frameOf(400, 400));
    Frame moved = still;
    moved.view = GfMatrix4d().SetTranslate(GfVec3d(0.13, 0.05, 0.0)) * still.view;  // 13 and 5 pixels
    const Image a = draw(&things.scene, still), b = draw(&things.scene, moved);
    size_t off = 0;
    for (int y = 20; y < 380; ++y)
        for (int x = 20; x < 380; ++x)
            off += std::abs(inkAt(a, x, y) - inkAt(b, x + 13, y + 5)) > 0.1f;
    check(off < 400, "and a move by whole pixels nothing: " + std::to_string(off));

    // Coming closer, lines appear between those that are there, bit by bit.
    Things flat;
    flat.add(sheet(30.0f), engraved());
    const GfVec3d dark(1, 0, -1);
    std::vector<double> inks;
    double jump = 0.0;
    std::optional<Image> last;
    for (int i = 0; i <= 24; ++i)
    {
        Frame closer = marksOnly(frameOf(300, 300), dark);
        closer.view = GfMatrix4d().SetScale(std::exp2(double(i) / 12.0)) * closer.view;
        const Image image = draw(&flat.scene, closer);
        inks.push_back(inkOf(image, 0.8));
        last = image;
    }
    const auto [low, high] = std::minmax_element(inks.begin(), inks.end());
    for (size_t i = 1; i < inks.size(); ++i)
        jump = std::max(jump, std::abs(inks[i] - inks[i - 1]));
    check(*high - *low < 0.03, "at every distance is as much ink: " + text(*low) + " to " + text(*high));
}

// A tile has what the whole picture has there, and every run the same.
void testParts()
{
    Things things;
    things.add(ball(60, 1.0), engraved());
    MarkEdits crossed = engraved(7.0f);
    crossed.isCrossed = true;
    things.add(sheet(3.0f, -1.0f), crossed);
    const Frame whole = marksOnly(frameOf(300, 300, false));
    const Image all = draw(&things.scene, whole), again = draw(&things.scene, whole);
    check(all.color == again.color && all.primId == again.primId, "every run is the same");
    Frame tile = whole;
    tile.width = 120;
    tile.height = 90;
    tile.window = GfRect2i(GfVec2i(-101, -131), 300, 300);
    const Image part = draw(&things.scene, tile);
    size_t off = 0;
    for (int y = 0; y < 90; ++y)
        for (int x = 0; x < 120; ++x)
            off += std::abs(inkAt(part, x, y) - inkAt(all, x + 101, y + 131)) > 0.02f;
    check(off < 20, "a tile has what the whole has there: " + std::to_string(off));
}

size_t countOf(const std::string& svg, const std::string& what)
{
    size_t count = 0;
    for (size_t at = svg.find(what); at != std::string::npos; at = svg.find(what, at + 1))
        ++count;
    return count;
}

// A file has the marks, as many at every size, and under the lines.
void testFile()
{
    Things things;
    things.add(ball(60, 1.0), engraved(30.0f));
    things.add(sheet(1.8f, -1.0f), engraved(30.0f));
    size_t counts[2];
    int i = 0;
    for (const int size : {300, 900})
    {
        Frame frame = marksOnly(frameOf(size, size));
        frame.settings.styles.referenceHeight = 1080.0f;
        frame.fullHeight = size;
        RenderStats stats;
        draw(&things.scene, frame, &stats);
        const std::string svg = fileOf(&things.scene, frame);
        counts[i] = countOf(svg, "<path") + countOf(svg, "<poly");
        check(counts[i] > 0 && stats.surfaceMarks > 30, "a file has marks: " + std::to_string(counts[i]) + " for " +
                                                          std::to_string(stats.surfaceMarks));
        ++i;
    }
    check(counts[0] == counts[1], "as many in a larger one");
    Frame frame = marksOnly(frameOf(300, 300));
    frame.settings.styles.line.show = true;
    frame.settings.styles.line.color = GfVec3f(1, 0, 0);
    const std::string svg = fileOf(&things.scene, frame);
    const size_t line = svg.find("#ff0000");
    check(countOf(svg, "<g id=\"marks\"") == 1 && countOf(svg, "<g id=\"outline\"") == 1, "they have a group of their own");
    check(line != std::string::npos && svg.rfind("#1", line) != std::string::npos && svg.find("#1", line) == std::string::npos,
          "and all of them before the lines, which so lie over them");
}

// Light goes through what is clear, for marks only: no line changes.
void testClear()
{
    const auto build = [](Things* things, const MarkEdits& marks, bool hasRoof, const std::optional<float>& through) {
        things->add(sheet(1.9f, -1.0f), marks);
        things->add(ball(40, 0.4), {}, {GfMatrix4d().SetTranslate(GfVec3d(-0.8, 0.8, -0.8))});
        // In the way of the light and not of the camera.
        if (hasRoof)
            things->add(sheet(1.2f), {}, {GfMatrix4d().SetTranslate(GfVec3d(-4.0, 4.5, 4.0))}, through);
    };
    MarkEdits axes = engraved();
    Things open, closed, clear;
    build(&open, axes, false, std::nullopt);
    build(&closed, axes, true, std::nullopt);
    build(&clear, axes, true, 1.0f);
    const Frame frame = marksOnly(frameOf(300, 300));
    const double none = inkOf(draw(&open.scene, frame)), roof = inkOf(draw(&closed.scene, frame));
    const double glass = inkOf(draw(&clear.scene, frame));
    check(roof > none + 0.1, "a roof throws a shadow: " + text(none) + ", " + text(roof));
    check(isNear(glass, none, 0.02), "one of glass does not: " + text(glass));

    // Glass before the camera hides lines, whether or not there are marks.
    const auto linesOf = [&](const MarkEdits& marks) {
        Things things;
        build(&things, marks, false, std::nullopt);
        things.add(sheet(1.0f, 2.0f), {}, {GfMatrix4d(1.0)}, 1.0f);
        Frame lines = frameOf(300, 300);
        RenderStats stats;
        draw(&things.scene, lines, &stats);
        check(!things.scene.hasClear(), "no lines are asked for behind it");
        check((stats.surfaceMarks > 0) == marks.marks.has_value(), "marks where they are asked for");
        return std::make_pair(stats.segments, stats.strokes);
    };
    check(linesOf(axes) == linesOf({}), "and the lines are the same with marks and without");
}

// What has no surface, no size or no numbers leaves no mark, and does no harm to others.
void testOdd()
{
    Things things;
    MeshInput none;
    none.points = {{0, 0, 0}};
    things.add(none, engraved());
    things.add(ball(12, 1.0), engraved(), {GfMatrix4d().SetScale(0.0), GfMatrix4d().SetScale(GfVec3d(1, 1, 0))});
    const float nan = std::numeric_limits<float>::quiet_NaN();
    things.add(quad({nan, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}), engraved());
    const Frame frame = marksOnly(frameOf(200, 200));
    RenderStats stats;
    draw(&things.scene, frame, &stats);
    check(stats.surfaceMarks == 0, "what is not there has no marks: " + std::to_string(stats.surfaceMarks));
    things.add(ball(60, 1.0), engraved(), {GfMatrix4d().SetTranslate(GfVec3d(0, 0, -3))});
    draw(&things.scene, frame, &stats);
    check(stats.surfaceMarks > 10, "but the ball beside it does");

    // Along one of the planes there is no line, whatever rounding says.
    for (const double away : {0.0, 1e6})
    {
        MarkEdits along = engraved();
        along.axis = GfVec3f(0, 0, 5);
        Things level;
        level.add(sheet(1.0f), along, {GfMatrix4d().SetTranslate(GfVec3d(away, 0, 0))});
        Frame there = frame;
        there.view = GfMatrix4d().SetTranslate(GfVec3d(-away, 0, 0)) * frame.view;
        draw(&level.scene, there, &stats);
        check(stats.surfaceMarks == 0, "a sheet along the planes has none: " + std::to_string(stats.surfaceMarks));
    }

    MarkEdits across = engraved();
    across.axis = GfVec3f(0.31f, 0.17f, 0.93f);
    const GfVec3f right = GfCross(GfVec3f(0, 1, 0), *across.axis).GetNormalized(), up = GfCross(*across.axis, right).GetNormalized();
    // Through the origin, where one of the planes is.
    const GfVec3f middle(0.0f);
    Things slanted;
    slanted.add(quad(middle - right - up, middle + right - up, middle + right + up, middle - right + up), across);
    draw(&slanted.scene, frame, &stats);
    check(stats.surfaceMarks == 0, "nor has one at a slant: " + std::to_string(stats.surfaceMarks));

    // From inside of a ball, and very near to a sheet.
    Things inside;
    inside.add(ball(60, 30.0), engraved());
    const double within = inkOf(draw(&inside.scene, marksOnly(frameOf(200, 200, false))));
    check(within > 0.4 && within < 0.8, "the inside of a ball has them: " + text(within));

    // Large and small things have as many, as their distance goes by the picture.
    std::vector<size_t> counts;
    for (const double size : {1e-4, 1.0, 1e5})
    {
        Things sized;
        sized.add(ball(60, size), engraved());
        Frame at = marksOnly(frameOf(200, 200));
        at.view = GfMatrix4d().SetScale(1.0 / size) * at.view;
        draw(&sized.scene, at, &stats);
        counts.push_back(stats.surfaceMarks);
    }
    check(counts[0] > 10 && counts[0] < 2 * counts[1] && counts[1] < 2 * counts[2] && counts[2] < 2 * counts[0],
          "at any size: " + std::to_string(counts[0]) + ", " + std::to_string(counts[1]) + ", " + std::to_string(counts[2]));

    // A pen that draws nothing, and one that stops.
    Things stopped;
    stopped.add(ball(60, 1.0), engraved());
    Image image;
    int calls = 0;
    check(!render(stopped.scene, frame, [&] { return ++calls > 3; }, &image, &stats), "it stops when asked to");
}

// A preview has the same lines, with a tone from fewer rays.
void testPreview()
{
    Things things;
    things.add(ball(60, 1.0), engraved(), {GfMatrix4d().SetTranslate(GfVec3d(0.3, 0.2, 0.2))});
    things.add(sheet(1.7f, -1.0f), engraved());
    const Frame whole = marksOnly(frameOf(400, 400, false));
    Frame quick = whole;
    quick.settings.preview = true;
    const Image a = draw(&things.scene, whole), b = draw(&things.scene, quick);
    size_t off = 0;
    for (int y = 0; y < 400; ++y)
        for (int x = 0; x < 400; ++x)
            off += std::abs(inkAt(a, x, y) - inkAt(b, x, y)) > 0.5f;
    check(a.color != b.color && off < 160000 / 50, "a preview is a bit different: " + std::to_string(off));
    check(isNear(inkOf(a), inkOf(b), 0.01), "with as much ink: " + text(inkOf(a)) + " and " + text(inkOf(b)));
    double most = 0.0;
    for (int i = 0; i < 4; ++i)
        most = std::max(most, changedOf(&things, turned(quick, i * 1.0), turned(quick, i * 1.0 + 1.0)));
    check(most < 0.1, "a turn of a degree changes little there, too: " + text(most));
    check(fileOf(&things.scene, whole) == fileOf(&things.scene, quick), "a file is the same");

    // Wherever it is stopped, it says so, and the next picture is whole.
    size_t stops = 0;
    for (int last = 1; last < 20000; last = last * 3 / 2 + 1)
    {
        std::atomic<int> calls{0};
        Image image;
        RenderStats stats;
        if (render(things.scene, whole, [&] { return ++calls > last; }, &image, &stats))
            break;
        ++stops;
    }
    check(stops > 5 && draw(&things.scene, whole).color == a.color, "stopped anywhere, it starts again: " + std::to_string(stops));
}

}  // namespace

int main(int argc, char** argv)
{
    const std::map<std::string, void (*)()> cases = {{"ink", testInk},     {"inside", testInside}, {"still", testStill},
                                                     {"parts", testParts}, {"file", testFile},     {"clear", testClear},
                                                     {"odd", testOdd},     {"ends", testEnds},     {"fold", testFold},
                                                     {"preview", testPreview}};
    const auto found = argc > 1 ? cases.find(argv[1]) : cases.end();
    if (found == cases.end())
    {
        std::fprintf(stderr, "usage: surface_marks_test <case>\n");
        return 2;
    }
    found->second();
    return failures == 0 ? 0 : 1;
}
