// Curves as lines, without Hydra: which are drawn, what hides them, and how wide they are.
#include "core/noise.h"
#include "core/renderer.h"
#include "core/strandLines.h"
#include "core/strands.h"
#include "solids.h"

#include <pxr/base/gf/rotation.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace pxr;
using namespace usdcc_npr;

namespace {

constexpr int kSize = 400;  // of the picture, in which a length of 1 is 100 pixels at the middle of the scene
const GfVec3d kLightFrom = GfVec3d(-0.6, 0.7, 0.4).GetNormalized();

// Lengths are pixels of the picture, and the light is the same wherever the camera is.
Frame pictureOf(int size = kSize, bool isParallel = false)
{
    Frame frame = frameOf(size, size, isParallel);
    frame.settings.styles.referenceHeight = 0.0f;
    frame.settings.markLight = kLightFrom;
    return frame;
}

struct Drawn
{
    Strokes strokes;
    StrandStats stats;
    float pen = 0.0f;  // the width of the style
    bool isDone = false;

    // The curves that have a stroke.
    std::set<int> elements() const
    {
        std::set<int> all;
        for (const Stroke& stroke : strokes.strokes)
            all.insert(strokes.points[stroke.begin].elementId);
        return all;
    }
    // How long the strokes of these curves are together, in pixels.
    double length(const std::function<bool(int)>& isWanted = {}) const
    {
        double sum = 0.0;
        for (const Stroke& stroke : strokes.strokes)
            if (!isWanted || isWanted(strokes.points[stroke.begin].elementId))
                sum += double(strokes.points[stroke.end - 1].distance);
        return sum;
    }
};

Drawn draw(Scene* scene, const Frame& frame, const std::function<bool()>& cancelled = kGoOn)
{
    Drawn drawn;
    scene->applyEdits();
    if (!scene->commit(frame, kGoOn))
        return drawn;
    StyleTable styles(frame.settings.styles, [](const SdfPath&) { return nullptr; }, double(frame.height));
    drawn.pen = styles.styles()[size_t(styles.add({}) + StyleTable::index(kLineAuthored, false))].width;
    drawn.isDone = addStrands(*scene, frame, cancelled, &styles, &drawn.strokes, &drawn.stats);
    return drawn;
}

void addStrands(Scene* scene, const std::string& path, const StrandsInput& input, StrandLook::Draw how,
                const std::vector<GfMatrix4d>& instances = {GfMatrix4d(1.0)}, float coat = StrandLook().coat,
                int primId = 7)
{
    StrandPlacement placement;
    placement.instances = instances;
    placement.styles = {{}};
    placement.instanceStyles.assign(instances.size(), 0);
    placement.primId = primId;
    placement.look.draw = how;
    placement.look.coat = coat;
    scene->setStrands(SdfPath(path), std::make_shared<const Strands>(input), placement);
}

StrandsInput wires(const std::vector<std::vector<GfVec3f>>& all)
{
    StrandsInput input;
    for (const std::vector<GfVec3f>& wire : all)
    {
        input.points.insert(input.points.end(), wire.begin(), wire.end());
        input.counts.push_back(int(wire.size()));
    }
    return input;
}

// Where strand `i` of `count` starts on a ball around the middle: spread evenly, in no rows.
GfVec3d rootOf(int i, int count)
{
    const double y = 1.0 - 2.0 * (double(i) + 0.5) / double(count), around = std::sqrt(std::max(0.0, 1.0 - y * y));
    const double turn = double(i) * M_PI * (3.0 - std::sqrt(5.0));
    return GfVec3d(std::cos(turn) * around, y, std::sin(turn) * around);
}

// Fur that stands straight up on a ball, each strand of four points.
StrandsInput fur(int count, double radius, double length, bool hasWidths = false)
{
    StrandsInput input;
    for (int i = 0; i < count; ++i)
    {
        const GfVec3d out = rootOf(i, count);
        for (int k = 0; k < 4; ++k)
        {
            input.points.push_back(GfVec3f(out * (radius + length * double(k) / 3.0)));
            if (hasWidths)
                input.widths.push_back(0.02f * float(3 - k) / 3.0f);
        }
        input.counts.push_back(4);
    }
    return input;
}

// A ball with fur, as many strands as asked for.
void addAnimal(Scene* scene, int count, StrandLook::Draw how, const GfMatrix4d& place = GfMatrix4d(1.0))
{
    addMesh(scene, "/Skin", ball(64, 1.0), {place});
    addStrands(scene, "/Fur", fur(count, 1.0, 0.15), how, {place});
}

// How much a ball around the middle faces the camera at a place on it: 1 towards it, 0 at its rim.
double facingOf(const GfVec3d& normal, bool isParallel)
{
    const GfVec3d eye(0, 0, 10);
    return GfDot(normal, isParallel ? GfVec3d(0, 0, 1) : (eye - normal).GetNormalized());
}

GfVec2f pixel(double x, double y)
{
    return GfVec2f(float(0.5 * kSize + 100.0 * x), float(0.5 * kSize + 100.0 * y));
}
bool isAt(const GfVec2f& p, const GfVec2f& wanted, float tolerance = 1.0f)
{
    return (p - wanted).GetLength() <= tolerance;
}

// Every wire is a stroke, from its first point to its last.
void testAll()
{
    Scene scene;
    const StrandsInput three = wires({{{-1, 1, 0}, {0, 1, 0}, {1, 1, 0}}, {{-1, 0, 0}, {1, 0, 0}}, {{-1, -1, 0}, {1, -1, 0}}});
    addStrands(&scene, "/Wires", three, StrandLook::Draw::kAll);
    const Drawn drawn = draw(&scene, pictureOf());
    const Strokes& strokes = drawn.strokes;
    check(drawn.isDone && strokes.strokes.size() == 3 && drawn.stats.strokes == 3 && drawn.stats.strands == 3 &&
              drawn.stats.drawn == 3 && drawn.stats.prims == 1,
          "a stroke for each wire: " + std::to_string(strokes.strokes.size()));
    if (strokes.strokes.size() != 3)
        return;
    const Stroke& first = strokes.strokes[0];
    check(first.end - first.begin == 3 && isAt(strokes.points[first.begin].p, pixel(-1, 1)) &&
              isAt(strokes.points[first.end - 1].p, pixel(1, 1)) && !first.closed,
          "from its first point to its last");
    check(isNear(strokes.points[first.end - 1].distance, 200.0, 1.0), "as long as it is in the picture");
    bool hasIds = true, isPen = true;
    for (size_t s = 0; s < 3; ++s)
        for (size_t i = strokes.strokes[s].begin; i < strokes.strokes[s].end; ++i)
        {
            const StrokePoint& point = strokes.points[i];
            hasIds = hasIds && point.primId == 7 && point.instanceId == 0 && point.elementId == int(s);
            isPen = isPen && point.width == drawn.pen;
        }
    check(hasIds, "with the ids of the prim, the instance and the curve");
    check(isPen && drawn.pen > 0.0f, "as wide as the style, as the curves say nothing: " + text(drawn.pen));
    check(StyleTable::typeOf(first.style) == kLineAuthored, "as an authored line");

    // A file has them too.
    std::string svg;
    scene.applyEdits();
    const bool isWritten = renderSvg(scene, pictureOf(), kGoOn, &svg);
    size_t paths = 0;
    for (size_t at = svg.find("<path"); at != std::string::npos; at = svg.find("<path", at + 1))
        ++paths;
    check(isWritten && paths == 3, "an SVG file has a path for each: " + std::to_string(paths));

    addStrands(&scene, "/Wires", three, StrandLook::Draw::kNone);
    check(draw(&scene, pictureOf()).strokes.strokes.empty(), "none if the prim says so");
    scene.removeStrands(SdfPath("/Wires"));
    check(draw(&scene, pictureOf()).stats.prims == 0, "and none once it is gone");

    // One that goes around has no ends.
    StrandsInput ring = wires({{{-1, -1, 0}, {1, -1, 0}, {0, 1, 0}}});
    ring.wrap = CurveWrap::kClosed;
    addStrands(&scene, "/Ring", ring, StrandLook::Draw::kAll);
    const Drawn around = draw(&scene, pictureOf());
    check(around.strokes.strokes.size() == 1 && around.strokes.strokes[0].closed &&
              around.strokes.strokes[0].end - around.strokes.strokes[0].begin == 4,
          "a closed curve is a closed stroke");

    std::atomic<int> asked{0};
    const Drawn stopped = draw(&scene, pictureOf(), [&] { return ++asked > 0; });
    check(!stopped.isDone, "it stops when it is cancelled");
}

// A surface hides what is behind it.
void testHidden(bool isParallel)
{
    Scene scene;
    addMesh(&scene, "/Ball", ball(96, 1.0));
    addStrands(&scene, "/Wire", wires({{{-1.8f, 0, -2}, {1.8f, 0, -2}}}), StrandLook::Draw::kAll);
    Frame frame = pictureOf(kSize, isParallel);
    const Drawn drawn = draw(&scene, frame);
    const Strokes& strokes = drawn.strokes;
    check(strokes.strokes.size() == 2, "a wire behind a ball is two strokes: " + std::to_string(strokes.strokes.size()));
    if (strokes.strokes.size() == 2)
    {
        // Where the ball's outline is: at 1 from the middle, or a little further from a camera that is near.
        const double rim = isParallel ? 100.0 : 100.0 * 10.0 / std::sqrt(99.0);
        const GfVec2f left = strokes.points[strokes.strokes[0].end - 1].p, right = strokes.points[strokes.strokes[1].begin].p;
        check(isNear(left[0], 200.0 - rim, 2.5) && isNear(right[0], 200.0 + rim, 2.5),
              "which end at the ball's outline: " + text(left[0]) + " and " + text(right[0]));
        check(strokes.strokes[0].ends[1] == kEndHidden && strokes.strokes[1].ends[0] == kEndHidden &&
                  strokes.strokes[0].ends[0] == kEndPoint,
              "and say that they are hidden there");
    }
    frame.settings.hideOccluded = false;
    check(draw(&scene, frame).strokes.strokes.size() == 1, "and one if nothing is hidden");

    // What leaves the picture ends there.
    Scene wide;
    addStrands(&wide, "/Wire", wires({{{-1, 0, 0}, {9, 0, 0}}}), StrandLook::Draw::kAll);
    const Drawn cut = draw(&wide, pictureOf(kSize, isParallel));
    check(cut.strokes.strokes.size() == 1 && cut.strokes.points.back().p[0] > float(kSize) &&
              cut.strokes.points.back().p[0] < 2.5f * float(kSize) && cut.strokes.strokes[0].ends[1] == kEndCut,
          "a wire that leaves the picture ends beside it");
}

// Of many strands a few are drawn: about as many whatever the groom has, and where the form needs them.
void testChosen(bool isParallel)
{
    const Frame frame = pictureOf(kSize, isParallel);
    size_t counts[2] = {0, 0};
    for (int g = 0; g < 2; ++g)
    {
        const int count = g == 0 ? 6000 : 60000;
        Scene scene;
        addAnimal(&scene, count, StrandLook::Draw::kChosen);
        const Drawn drawn = draw(&scene, frame);
        const std::set<int> chosen = drawn.elements();
        counts[g] = chosen.size();
        if (g == 0)
            continue;
        // How many of the strands at the rim, in the shadow and in the light.
        int all[3] = {0, 0, 0}, some[3] = {0, 0, 0};
        for (int i = 0; i < count; ++i)
        {
            const GfVec3d normal = rootOf(i, count);
            const double facing = facingOf(normal, isParallel), lit = GfDot(normal, kLightFrom);
            const int where = facing > 0.0 && facing < 0.1 ? 0 : facing > 0.4 && lit < -0.3 ? 1 : facing > 0.5 && lit > 0.6 ? 2 : -1;
            if (where < 0)
                continue;
            ++all[where];
            some[where] += int(chosen.count(i));
        }
        const double rim = double(some[0]) / all[0], shadow = double(some[1]) / all[1], light = double(some[2]) / all[2];
        check(rim > 6.0 * light && shadow > 6.0 * light && light > 0.0,
              "more at the rim and in the shadow than in the light: " + text(rim) + ", " + text(shadow) + ", " + text(light));
        check(drawn.stats.drawn < size_t(count) / 8 && drawn.stats.strands == size_t(count),
              "a small part of all: " + std::to_string(drawn.stats.drawn));
        int behind = 0;
        for (const int i : chosen)
            behind += facingOf(rootOf(i, count), isParallel) < -0.5 ? 1 : 0;
        check(behind == 0, "none from the far side of the skin: " + std::to_string(behind));

        // The same strands, and the same strokes in the same order, the next time.
        const Drawn again = draw(&scene, frame);
        bool isSame = again.strokes.points.size() == drawn.strokes.points.size() &&
                      again.strokes.strokes.size() == drawn.strokes.strokes.size();
        for (size_t i = 0; isSame && i < drawn.strokes.points.size(); ++i)
            isSame = again.strokes.points[i].p == drawn.strokes.points[i].p &&
                     again.strokes.points[i].elementId == drawn.strokes.points[i].elementId;
        check(isSame, "the same picture twice");
    }
    const double ratio = double(counts[1]) / double(std::max(counts[0], size_t(1)));
    check(counts[0] > 300 && ratio > 0.75 && ratio < 1.3,
          "about as many from ten times the strands: " + std::to_string(counts[0]) + " and " + std::to_string(counts[1]));

    // Fewer with more space between them, and only the rim without the shadow.
    Scene scene;
    addAnimal(&scene, 60000, StrandLook::Draw::kChosen);
    StrandPlacement placement;
    placement.instances = {GfMatrix4d(1.0)};
    placement.styles = {{}};
    placement.instanceStyles = {0};
    placement.look.draw = StrandLook::Draw::kChosen;
    placement.look.spacing = 12.0f;
    const auto strands = std::make_shared<const Strands>(fur(60000, 1.0, 0.15));
    scene.setStrands(SdfPath("/Fur"), strands, placement);
    const size_t apart = draw(&scene, frame).elements().size();
    check(double(apart) < 0.4 * double(counts[1]) && apart > counts[1] / 8,
          "a quarter with twice the spacing: " + std::to_string(apart));
    placement.look.spacing = 6.0f;
    placement.look.shadow = 0.0f;
    scene.setStrands(SdfPath("/Fur"), strands, placement);
    const Drawn rimOnly = draw(&scene, frame);
    int inside = 0;
    for (const int i : rimOnly.elements())
        inside += rootOf(i, 60000)[2] > 0.6 ? 1 : 0;
    check(rimOnly.elements().size() < counts[1] && double(inside) < 0.1 * double(rimOnly.elements().size()),
          "without the shadow hardly any inside the rim: " + std::to_string(inside) + " of " +
              std::to_string(rimOnly.elements().size()));
}

// A strand that grows beside the picture, or behind the camera, is drawn where it comes into it.
void testBeside(bool isParallel)
{
    // Hair that hangs from a strip above the picture down to its middle, and as much that hangs beside it.
    const int count = 4000;
    const auto hair = [&](double left, double z) {
        StrandsInput input;
        for (int i = 0; i < count; ++i)
        {
            const double x = left + 2.0 * unitOf(uint32_t(i), 1u, 5u), deep = z + unitOf(uint32_t(i), 2u, 5u);
            for (int k = 0; k < 12; ++k)
                input.points.push_back(GfVec3f(GfVec3d(x, 3.0 - 3.0 * double(k) / 11.0, deep)));
            input.counts.push_back(12);
        }
        return input;
    };
    Scene scene;
    addStrands(&scene, "/Hair", hair(-1.0, 0.0), StrandLook::Draw::kChosen);
    const Drawn drawn = draw(&scene, pictureOf(kSize, isParallel));
    bool isCut = true, comesIn = true;
    for (const Stroke& stroke : drawn.strokes.strokes)
    {
        isCut = isCut && stroke.ends[0] == kEndCut && stroke.ends[1] == kEndPoint;
        comesIn = comesIn && drawn.strokes.points[stroke.begin].p[1] > float(kSize) &&
                  drawn.strokes.points[stroke.end - 1].p[1] < 0.6f * float(kSize);
    }
    check(drawn.stats.drawn > 50 && drawn.stats.drawn < size_t(count) / 2,
          "hair from above the picture: a choice of " + std::to_string(drawn.stats.drawn));
    check(drawn.strokes.strokes.size() == drawn.stats.drawn && isCut && comesIn, "each from the edge to its end");

    Scene beside;
    addStrands(&beside, "/Hair", hair(6.0, 0.0), StrandLook::Draw::kChosen);
    check(draw(&beside, pictureOf(kSize, isParallel)).stats.drawn == 0, "and none of hair that is all beside it");

    if (isParallel)
        return;
    // From behind the camera, which is 10 from the middle, past it and into the picture.
    StrandsInput past = hair(-1.0, 0.0);
    for (size_t i = 0; i < past.points.size(); ++i)
        past.points[i] = GfVec3f(past.points[i][0], past.points[i][2], 12.0f - float(i % 12));
    Scene behind;
    addStrands(&behind, "/Hair", past, StrandLook::Draw::kChosen);
    const Drawn through = draw(&behind, pictureOf());
    check(through.stats.drawn > 50 && !through.strokes.strokes.empty(),
          "hair from behind the camera: " + std::to_string(through.strokes.strokes.size()) + " strokes");
}

// All strands together hide those behind them.
void testCoat()
{
    // Long hair on nothing: without a skin the far side would show between the chosen strands.
    const int count = 20000;
    const StrandsInput tuft = fur(count, 0.5, 0.7);
    const auto isFar = [&](int i) { return facingOf(rootOf(i, count), false) < -0.05; };
    const auto isNearSide = [&](int i) { return facingOf(rootOf(i, count), false) > 0.05; };
    Drawn drawn[2];
    for (int c = 0; c < 2; ++c)
    {
        Scene scene;
        addStrands(&scene, "/Tuft", tuft, StrandLook::Draw::kChosen, {GfMatrix4d(1.0)}, c == 0 ? 0.0f : StrandLook().coat);
        drawn[c] = draw(&scene, pictureOf());
    }
    const double farOpen = drawn[0].length(isFar), farCoat = drawn[1].length(isFar);
    check(farOpen > 2000.0 && farCoat < 0.25 * farOpen,
          "much less is seen of the far side: " + text(farCoat) + " of " + text(farOpen) + " pixels");
    // The coat asks for more at the rim, so compare what is seen of a strand.
    const auto each = [&](const Drawn& d) {
        int strands = 0;
        for (const int i : d.elements())
            strands += isNearSide(i) ? 1 : 0;
        return strands ? d.length(isNearSide) / strands : 0.0;
    };
    const double nearOpen = each(drawn[0]), nearCoat = each(drawn[1]);
    check(isNear(nearCoat, nearOpen, 0.1 * nearOpen) && nearOpen > 5.0,
          "and as much of a strand on the near side: " + text(nearCoat) + " of " + text(nearOpen));
    // No strand is cut into pieces by it.
    check(drawn[1].strokes.strokes.size() == drawn[1].elements().size(), "no strand is in pieces");

    // Wires have no coat: each is drawn as far as surfaces let it.
    Scene scene;
    addStrands(&scene, "/Tuft", fur(1500, 0.5, 0.7), StrandLook::Draw::kAll);
    const Drawn all = draw(&scene, pictureOf());
    check(all.elements().size() == 1500 && all.strokes.strokes.size() == 1500, "wires are not hidden by each other");
}

// A strand is as wide as its curve, but where it starts at least as wide as its style.
void testWidth()
{
    for (const int size : {100, 4000})
    {
        Scene scene;
        addStrands(&scene, "/Fur", fur(40, 1.0, 0.5, true), StrandLook::Draw::kAll);
        Frame frame = pictureOf(size);
        frame.settings.hideOccluded = false;
        const Drawn drawn = draw(&scene, frame);
        // The curve is 0.02 wide where it starts: half a pixel in the small picture, and 20 in the large one.
        const double pixels = 0.02 * size / 4.0;
        float least = 1e9f, most = 0.0f, tip = 0.0f;
        bool getsThin = true;
        for (const Stroke& stroke : drawn.strokes.strokes)
        {
            const float root = drawn.strokes.points[stroke.begin].width;
            least = std::min(least, root);
            most = std::max(most, root);
            tip = std::max(tip, drawn.strokes.points[stroke.end - 1].width);
            for (size_t i = stroke.begin + 1; i < stroke.end; ++i)
                getsThin = getsThin && drawn.strokes.points[i].width <= drawn.strokes.points[i - 1].width;
        }
        const std::string name = std::to_string(size) + " pixels high: ";
        if (pixels < double(drawn.pen))
            check(isNear(least, drawn.pen, 1e-3) && isNear(most, drawn.pen, 1e-3),
                  name + "as wide as the style where it starts: " + text(least));
        else
            check(least > 0.8 * pixels && most < 1.25 * pixels && least > drawn.pen,
                  name + "as wide as the curve: " + text(least) + " to " + text(most));
        check(getsThin && tip < 0.5f * least && tip > 0.0f, name + "thin at its end: " + text(tip));
    }
}

// Most of the choice stays when the animal turns a little.
void testStable()
{
    const int count = 30000;
    std::set<int> chosen[2];
    for (int v = 0; v < 2; ++v)
    {
        Scene scene;
        addAnimal(&scene, count, StrandLook::Draw::kChosen,
                  GfMatrix4d().SetRotate(GfRotation(GfVec3d(0, 1, 0), 2.0 * v)));
        chosen[v] = draw(&scene, pictureOf()).elements();
    }
    size_t both = 0;
    for (const int i : chosen[0])
        both += chosen[1].count(i);
    const double part = double(both) / double(std::max(chosen[0].size(), size_t(1)));
    check(part > 0.85 && chosen[0] != chosen[1],
          "2 degrees on: " + text(100.0 * part) + " % of " + std::to_string(chosen[0].size()) + " strands are the same");
}

// Smooth curves are straight pieces, which end where the curve does.
void testCubic()
{
    const std::vector<GfVec3f> four = {{-1, 0, 0}, {-1, 1, 0}, {1, 1, 0}, {1, 0, 0}};
    const auto isAtPoint = [](const GfVec3f& a, const GfVec3f& b) { return (a - b).GetLength() < 1e-5f; };
    StrandsInput input = wires({four});
    input.widths = {0.4f, 0.3f, 0.2f, 0.1f};

    // How near a curve comes to a place.
    const auto away = [](const Strands& curve, const GfVec3f& place) {
        float least = 1e9f;
        for (size_t i = 0; i + 1 < curve.points().size(); ++i)
        {
            const GfVec3f a = curve.points()[i], along = curve.points()[i + 1] - a;
            const float t = std::clamp(GfDot(place - a, along) / along.GetLengthSq(), 0.0f, 1.0f);
            least = std::min(least, (a + along * t - place).GetLength());
        }
        return least;
    };
    input.kind = CurveKind::kBezier;
    const Strands bezier(input);
    check(bezier.count() == 1 && isAtPoint(bezier.points().front(), four[0]) && isAtPoint(bezier.points().back(), four[3]),
          "a Bezier curve from its first point to its last");
    check(bezier.points().size() > 8 && bezier.points().size() <= size_t(kMostStrandPieces + 1) &&
              away(bezier, GfVec3f(0, 0.75f, 0)) < 0.01f && away(bezier, GfVec3f(-0.6875f, 0.5625f, 0)) < 0.01f,
          "round, of " + std::to_string(bezier.points().size() - 1) + " pieces");
    check(isNear(bezier.widths().front(), 0.4, 1e-5) && isNear(bezier.widths().back(), 0.1, 1e-5) &&
              bezier.widths()[1] < bezier.widths()[0],
          "with its widths");
    // One that is nearly straight is few pieces.
    StrandsInput hair = wires({{{0, 0, 0}, {0, 1, 0}, {0.05f, 2, 0}, {0.1f, 3, 0}}});
    hair.kind = CurveKind::kBezier;
    check(Strands(hair).points().size() == 2, "a straight one is one piece");

    input.kind = CurveKind::kBSpline;
    const Strands spline(input);
    check(isAtPoint(spline.points().front(), (four[0] + four[1] * 4.0f + four[2]) / 6.0f) &&
              isAtPoint(spline.points().back(), (four[1] + four[2] * 4.0f + four[3]) / 6.0f),
          "a B-spline near its points");
    input.wrap = CurveWrap::kPinned;
    const Strands pinned(input);
    check(isAtPoint(pinned.points().front(), four[0]) && isAtPoint(pinned.points().back(), four[3]) &&
              pinned.points().size() > spline.points().size(),
          "a pinned one reaches its ends");
    input.wrap = CurveWrap::kClosed;
    const Strands closed(input);
    check(closed.isClosed() && isAtPoint(closed.points().front(), closed.points().back()) &&
              closed.points().size() > pinned.points().size(),
          "a closed one ends where it starts");

    input.wrap = CurveWrap::kOpen;
    input.kind = CurveKind::kCatmullRom;
    const Strands through(input);
    check(isAtPoint(through.points().front(), four[1]) && isAtPoint(through.points().back(), four[2]),
          "a Catmull-Rom curve through its points");

    // Curves with too few points are nothing, and the others keep their numbers.
    StrandsInput odd = wires({{{0, 0, 0}}, {{-1, 0, 0}, {1, 0, 0}}, {}});
    Scene scene;
    addStrands(&scene, "/Odd", odd, StrandLook::Draw::kAll);
    const Drawn drawn = draw(&scene, pictureOf());
    check(Strands(odd).count() == 3 && drawn.strokes.strokes.size() == 1 && drawn.elements() == std::set<int>{1},
          "a curve of one point is not drawn");
    odd.counts = {1, 2, 40};
    check(Strands(odd).count() == 2, "nor one that has more points than there are");

    Scene smooth;
    input.kind = CurveKind::kBezier;
    input.widths.clear();
    addStrands(&smooth, "/Curve", input, StrandLook::Draw::kAll);
    const Drawn curve = draw(&smooth, pictureOf());
    check(curve.strokes.strokes.size() == 1 && isAt(curve.strokes.points.front().p, pixel(-1, 0)) &&
              isAt(curve.strokes.points.back().p, pixel(1, 0)) &&
              curve.strokes.strokes[0].end == Strands(input).points().size(),
          "and it is drawn so");

    // How much skin a strand stands for: all of it together, for strands in rows and without an order.
    const int count = 20000;
    double sum = 0.0;
    const Strands even(fur(count, 1.0, 0.1));
    for (const float area : *even.areas())
        sum += double(area);
    check(isNear(sum, 4.0 * M_PI, 0.15 * 4.0 * M_PI), "evenly spread strands stand for all of a ball: " + text(sum));
    StrandsInput loose;
    for (int i = 0; i < count; ++i)
    {
        const double y = 1.0 - 2.0 * unitOf(uint32_t(i), 1u, 5u), turn = 2.0 * M_PI * unitOf(uint32_t(i), 2u, 5u);
        const double around = std::sqrt(1.0 - y * y);
        const GfVec3f out(float(std::cos(turn) * around), float(y), float(std::sin(turn) * around));
        loose.points.push_back(out);
        loose.points.push_back(out * 1.1f);
        loose.counts.push_back(2);
    }
    sum = 0.0;
    const Strands scattered(loose);
    for (const float area : *scattered.areas())
        sum += double(area);
    check(isNear(sum, 4.0 * M_PI, 0.2 * 4.0 * M_PI), "and so do strands without an order: " + text(sum));
    // A groom that moves keeps them.
    check(Strands(fur(count, 1.5, 0.1), even.areas()).areas() == even.areas(), "they are kept if they are given");
}

// Each instance has its own strokes, where it is.
void testInstances()
{
    Scene scene;
    const std::vector<GfMatrix4d> places = {GfMatrix4d().SetTranslate(GfVec3d(-1, 1, 0)),
                                            GfMatrix4d().SetScale(2.0) * GfMatrix4d().SetTranslate(GfVec3d(0, -1, 0))};
    addStrands(&scene, "/Wire", wires({{{-0.5f, 0, 0}, {0.5f, 0, 0}}}), StrandLook::Draw::kAll, places);
    const Drawn drawn = draw(&scene, pictureOf());
    const Strokes& strokes = drawn.strokes;
    check(strokes.strokes.size() == 2 && drawn.stats.prims == 2, "a stroke for each instance");
    if (strokes.strokes.size() != 2)
        return;
    check(strokes.points[0].instanceId == 0 && strokes.points[2].instanceId == 1, "with its number");
    check(isAt(strokes.points[0].p, pixel(-1.5, 1)) && isAt(strokes.points[1].p, pixel(-0.5, 1)) &&
              isAt(strokes.points[2].p, pixel(-1, -1)) && isAt(strokes.points[3].p, pixel(1, -1)),
          "where it is, and as large");

    // Two grooms do not choose alike, and a larger one has more strands drawn.
    Scene two;
    addStrands(&two, "/A", fur(20000, 1.0, 0.15), StrandLook::Draw::kChosen);
    const std::set<int> one = draw(&two, pictureOf()).elements();
    two.removeStrands(SdfPath("/A"));
    addStrands(&two, "/B", fur(20000, 1.0, 0.15), StrandLook::Draw::kChosen);
    const std::set<int> other = draw(&two, pictureOf()).elements();
    size_t both = 0;
    for (const int i : one)
        both += other.count(i);
    check(both < one.size() * 9 / 10 && isNear(double(one.size()), double(other.size()), 0.15 * double(one.size())),
          "two grooms choose other strands: " + std::to_string(both) + " of " + std::to_string(one.size()));
    two.removeStrands(SdfPath("/B"));
    addStrands(&two, "/A", fur(20000, 1.0, 0.15), StrandLook::Draw::kChosen, {GfMatrix4d().SetScale(1.5)});
    const size_t large = draw(&two, pictureOf()).elements().size();
    check(double(large) > 1.6 * double(one.size()) && double(large) < 2.9 * double(one.size()),
          "one and a half times as large: " + std::to_string(large) + " strands for " + std::to_string(one.size()));
}

// A prim that says nothing has every curve drawn if they are few, and a choice if they are many.
void testAuto()
{
    for (const size_t count : {kMostWires, kMostWires + 1})
    {
        Scene scene;
        addAnimal(&scene, int(count), StrandLook::Draw::kAuto);
        const Drawn drawn = draw(&scene, pictureOf());
        if (count <= kMostWires)
            check(drawn.stats.drawn == count, std::to_string(count) + " strands: every one is looked at");
        else
            check(drawn.stats.drawn < count / 2 && drawn.stats.drawn > 0,
                  std::to_string(count) + " strands: a choice of " + std::to_string(drawn.stats.drawn));
    }
}

// How long it takes, for a number of strands on a ball in a picture 1000 high. Not a test: `strands_test time 300000`.
void tellTime(int count)
{
    const auto now = [] { return std::chrono::steady_clock::now(); };
    const auto since = [&](std::chrono::steady_clock::time_point start) {
        return std::chrono::duration<double>(now() - start).count();
    };
    Scene scene;
    addMesh(&scene, "/Skin", ball(128, 1.0));
    const StrandsInput input = fur(count, 1.0, 0.15, true);
    auto start = now();
    const auto strands = std::make_shared<const Strands>(input);
    std::printf("%d strands, %zu points: built in %.3f s\n", count, strands->points().size(), since(start));
    for (const StrandLook::Draw how : {StrandLook::Draw::kChosen, StrandLook::Draw::kAll})
    {
        StrandPlacement placement;
        placement.instances = {GfMatrix4d(1.0)};
        placement.styles = {{}};
        placement.instanceStyles = {0};
        placement.look.draw = how;
        scene.setStrands(SdfPath("/Fur"), strands, placement);
        draw(&scene, pictureOf(1000));
        start = now();
        const Drawn drawn = draw(&scene, pictureOf(1000));
        std::printf("%s: %zu looked at, %zu strokes of %zu points, in %.3f s\n",
                    how == StrandLook::Draw::kChosen ? "chosen" : "all", drawn.stats.drawn, drawn.strokes.strokes.size(),
                    drawn.strokes.points.size(), since(start));
    }
}

}  // namespace

int main(int argc, char** argv)
{
    const std::string which = argc > 1 ? argv[1] : "";
    if (which == "all")
        testAll();
    else if (which == "hidden")
        testHidden(false);
    else if (which == "chosen")
        testChosen(false);
    else if (which == "beside")
        testBeside(false);
    else if (which == "coat")
        testCoat();
    else if (which == "width")
        testWidth();
    else if (which == "stable")
        testStable();
    else if (which == "cubic")
        testCubic();
    else if (which == "instances")
        testInstances();
    else if (which == "auto")
        testAuto();
    else if (which == "time")
        tellTime(argc > 2 ? std::atoi(argv[2]) : 300000);
    else if (which == "parallel")
    {
        testHidden(true);
        testChosen(true);
        testBeside(true);
    }
    else
    {
        std::printf("no case '%s'\n", which.c_str());
        return 2;
    }
    return failures ? 1 : 0;
}
