// Long hair as lines, without Hydra: its border, the edges of its locks, lines along its flow, and what it hides.
#include "core/hair.h"
#include "core/hairFlow.h"
#include "core/locks.h"
#include "core/noise.h"
#include "core/strands.h"
#include "solids.h"

#include <pxr/base/gf/rotation.h>

#include <set>

namespace {

constexpr int kSize = 400;  // of the picture, in which a length of 1 is 100 pixels at the middle of the scene
// Strands that hang down shine in the first light, and are dark in the second.
const GfVec3d kBright(0, 0, 1), kDark(0, -1, 0);

Frame pictureOf(const GfVec3d& light, bool isParallel = false)
{
    Frame frame = frameOf(kSize, kSize, isParallel);
    frame.settings.styles.referenceHeight = 0.0f;
    frame.settings.markLight = light;
    return frame;
}

GfVec2f pixel(double x, double y) { return GfVec2f(float(200.0 + 100.0 * x), float(200.0 + 100.0 * y)); }

// Strands that hang from `top` down to -1, between two places across.
void hang(StrandsInput* input, int count, double left, double right, double z, double top = 1.2)
{
    for (int i = 0; i < count; ++i)
    {
        const double x = left + (right - left) * unitOf(uint32_t(i), 1u, 5u), near = 0.02 * unitOf(uint32_t(i), 2u, 5u);
        for (int k = 0; k < 5; ++k)
            input->points.push_back(GfVec3f(float(x), float(top - (top + 1.0) * k / 4.0), float(z + near)));
        input->counts.push_back(5);
    }
}
StrandsInput curtain()
{
    StrandsInput input;
    hang(&input, 4000, -0.8, 0.8, 0.0);
    return input;
}

void setHair(Scene* scene, const StrandsInput& input, const std::vector<GfMatrix4d>& instances = {GfMatrix4d(1.0)},
             float shadow = StrandLook().shadow, bool hasGuides = true)
{
    const auto strands = std::make_shared<const Strands>(input);
    StrandPlacement placement;
    placement.instances = instances;
    placement.styles = {{}};
    placement.instanceStyles.assign(instances.size(), 0);
    placement.primId = 7;
    placement.look.draw = StrandLook::Draw::kFlow;
    placement.look.shadow = shadow;
    if (hasGuides)
        placement.guides = findHairGuides(*strands);
    scene->setStrands(SdfPath("/Hair"), strands, placement);
}

struct Drawn
{
    Strokes strokes;
    StrandStats stats;
    HairPixels pixels;
    bool isDone = false;
    float pen = 0.0f;

    // The ink inside of a box in the picture, in pixels of length.
    double length(const GfVec2f& low, const GfVec2f& high) const
    {
        double sum = 0.0;
        for (const Stroke& stroke : strokes.strokes)
            for (size_t i = stroke.begin; i + 1 < stroke.end; ++i)
            {
                const GfVec2f &a = strokes.points[i].p, &b = strokes.points[i + 1].p, middle = (a + b) * 0.5f;
                if (middle[0] > low[0] && middle[0] < high[0] && middle[1] > low[1] && middle[1] < high[1])
                    sum += double((b - a).GetLength());
            }
        return sum;
    }
    std::set<int> elements() const
    {
        std::set<int> all;
        for (const Stroke& stroke : strokes.strokes)
            all.insert(strokes.points[stroke.begin].elementId);
        return all;
    }
};

Drawn draw(Scene* scene, const Frame& frame, const Strokes& before = {}, const std::function<bool()>& cancelled = kGoOn)
{
    Drawn drawn;
    scene->applyEdits();
    if (!scene->commit(frame, kGoOn))
        return drawn;
    StyleTable styles(frame.settings.styles, [](const SdfPath&) { return nullptr; }, double(frame.height));
    drawn.pen = styles.styles()[size_t(styles.add({}) + StyleTable::index(kLineAuthored, false))].width;
    drawn.strokes = before;
    drawn.isDone = addHairFlow(*scene, frame, cancelled, &styles, &drawn.strokes, &drawn.stats, &drawn.pixels);
    return drawn;
}

bool isSame(const Strokes& a, const Strokes& b)
{
    if (a.points.size() != b.points.size() || a.strokes.size() != b.strokes.size())
        return false;
    for (size_t i = 0; i < a.points.size(); ++i)
        if (a.points[i].p != b.points[i].p || a.points[i].width != b.points[i].width || a.points[i].depth != b.points[i].depth)
            return false;
    for (size_t i = 0; i < a.strokes.size(); ++i)
        if (a.strokes[i].begin != b.strokes[i].begin || a.strokes[i].brush != b.strokes[i].brush)
            return false;
    return true;
}

// There is a line around the hair, and none where a body lies before it.
void testBorder()
{
    for (const bool isParallel : {false, true})
    {
        const std::string name = isParallel ? "parallel: " : "";
        Scene scene;
        setHair(&scene, curtain());
        const Drawn whole = draw(&scene, pictureOf(kBright, isParallel));
        const double left = whole.length(pixel(-0.9, -0.5), pixel(-0.72, 1.0)), right = whole.length(pixel(0.72, -0.5), pixel(0.9, 1.0)),
                     top = whole.length(pixel(-0.6, 1.1), pixel(0.6, 1.3));
        check(left > 140 && left < 200 && right > 140 && right < 200 && top > 110 && top < 160,
              name + "a line on each side: " + text(left) + ", " + text(right) + " and above " + text(top));
        check(whole.length(pixel(-0.7, -0.5), pixel(0.7, 1.0)) == 0.0, name + "and none within, where it shines");
        check(whole.length(pixel(-2, -2), pixel(-0.9, 2)) == 0.0, name + "or beside it");

        // Where the last strands are, though strands are wider in the picture that it is found in.
        double least = 1e9, most = -1e9;
        for (const StrokePoint& point : whole.strokes.points)
            if (point.p[1] > pixel(0, -0.5)[1] && point.p[1] < pixel(0, 0.8)[1])
            {
                least = std::min(least, double(point.p[0]));
                most = std::max(most, double(point.p[0]));
            }
        check(isNear(least, 120.0, 1.5) && isNear(most, 280.0, 1.5), name + "at its edge: " + text(least) + " to " + text(most));

        // A board before its right half.
        addMesh(&scene, "/Board", quad({0, -2, 1}, {2, -2, 1}, {2, 2, 1}, {0, 2, 1}));
        const Drawn half = draw(&scene, pictureOf(kBright, isParallel));
        check(half.length(pixel(-0.05, -0.7), pixel(2, 2)) < 6.0, name + "none before or along a board that hides it: " +
                                                                    text(half.length(pixel(-0.05, -0.7), pixel(2, 2))));
        check(half.length(pixel(-0.9, -0.5), pixel(-0.72, 1.0)) > 140, name + "the rest stays");
        Frame through = pictureOf(kBright, isParallel);
        through.settings.hideOccluded = false;
        check(isNear(draw(&scene, through).length(pixel(0.72, -0.5), pixel(0.9, 1.0)), right, 5.0),
              name + "if surfaces hide nothing it is all there");
        // One behind it changes nothing.
        scene.removeMesh(SdfPath("/Board"));
        addMesh(&scene, "/Back", sheet(1.5f, -1.0f));
        check(isSame(draw(&scene, pictureOf(kBright, isParallel)).strokes, whole.strokes), name + "a board behind it changes nothing");
    }
}

// Lines along the strands where they are dark.
void testFlow()
{
    Scene scene;
    setHair(&scene, curtain());
    const GfVec2f low = pixel(-0.7, -0.6), high = pixel(0.7, 1.0);
    const Drawn dark = draw(&scene, pictureOf(kDark));
    const double most = dark.length(low, high);
    check(most > 600.0, "lines along the flow in the dark: " + text(most) + " pixels");
    bool isLevel = false;
    float widest = 0.0f;
    for (const Stroke& stroke : dark.strokes.strokes)
        for (size_t i = stroke.begin; i + 1 < stroke.end; ++i)
        {
            const StrokePoint &a = dark.strokes.points[i], &b = dark.strokes.points[i + 1];
            if (a.p[0] > low[0] && a.p[0] < high[0] && a.p[1] > low[1] && a.p[1] < high[1])
            {
                isLevel = isLevel || std::abs(b.p[0] - a.p[0]) > std::abs(b.p[1] - a.p[1]);
                widest = std::max(widest, a.width);
            }
        }
    check(!isLevel, "the way the strands go");
    check(widest < 0.7f * dark.pen && widest > 0.3f * dark.pen, "thinner than the border: " + text(widest) + " of " + text(dark.pen));

    setHair(&scene, curtain(), {GfMatrix4d(1.0)}, 0.0f);
    check(draw(&scene, pictureOf(kDark)).length(low, high) == 0.0, "none if nothing is asked for in the shadow");
    setHair(&scene, curtain(), {GfMatrix4d(1.0)}, 0.8f, false);
    const Drawn bare = draw(&scene, pictureOf(kDark));
    check(bare.length(low, high) == 0.0 && bare.stats.strokes > 0, "only the border without guides");

    // Ten times as many strands are as many lines, as far as the eye can tell.
    StrandsInput dense;
    hang(&dense, 40000, -0.8, 0.8, 0.0);
    setHair(&scene, dense);
    const double more = draw(&scene, pictureOf(kDark)).length(low, high);
    check(more > 0.6 * most && more < 1.7 * most, "ten times the strands: " + text(more));

    check(!draw(&scene, pictureOf(kDark), {}, [] { return true; }).isDone, "it can be stopped");
}

// A lock that hangs before others has a line at both sides, also where hair shines.
void testEdges()
{
    Scene scene;
    StrandsInput input = curtain();
    hang(&input, 1500, -0.2, 0.2, 0.4);
    setHair(&scene, input);
    const Drawn drawn = draw(&scene, pictureOf(kBright));
    const double left = drawn.length(pixel(-0.3, -0.5), pixel(-0.14, 0.9)), right = drawn.length(pixel(0.14, -0.5), pixel(0.3, 0.9));
    check(left > 80 && right > 80, "a line at each side of the lock: " + text(left) + " and " + text(right));
    check(drawn.length(pixel(-0.1, -0.5), pixel(0.1, 0.9)) < 10 && drawn.length(pixel(0.4, -0.5), pixel(0.7, 0.9)) < 10,
          "and none beside them");
}

// Hair hides the lines behind it.
void testHides()
{
    Scene scene;
    setHair(&scene, curtain(), {GfMatrix4d(1.0)}, 0.0f);
    const Frame frame = pictureOf(kBright);
    const HairCamera camera(frame);
    const auto lineAt = [&](double z, double y) {
        Strokes strokes;
        Stroke stroke{0, 2, StyleTable::index(kLineOutline, false), 0, false, false, false};
        for (const double x : {-1.5, 1.5})
        {
            const HairCamera::Seen seen = camera.at(GfVec3d(x, y, z));
            StrokePoint point{};
            point.p = seen.p;
            point.depth = seen.depth;
            point.width = 1.0f;
            point.primId = 3;
            point.distance = strokes.points.empty() ? 0.0f : (seen.p - strokes.points[0].p).GetLength();
            strokes.points.push_back(point);
        }
        strokes.strokes.push_back(stroke);
        return strokes;
    };
    const auto lengthOf = [](const Drawn& drawn, int* parts) {
        double sum = 0.0;
        *parts = 0;
        for (const Stroke& stroke : drawn.strokes.strokes)
            if (drawn.strokes.points[stroke.begin].primId == 3)
            {
                sum += double((drawn.strokes.points[stroke.end - 1].p - drawn.strokes.points[stroke.begin].p).GetLength());
                ++*parts;
            }
        return sum;
    };
    int parts = 0;
    const double behind = lengthOf(draw(&scene, frame, lineAt(-0.5, 0.0)), &parts);
    check(parts == 2 && isNear(behind, 3.0 * 100 / 1.05 - 160, 8.0), "a line behind it is cut in two: " + text(behind));
    const double front = lengthOf(draw(&scene, frame, lineAt(0.5, 0.0)), &parts);
    check(parts == 1 && isNear(front, 3.0 * 100 / 0.95, 1.0), "one before it is whole: " + text(front));
    Frame through = frame;
    through.settings.hideOccluded = false;
    lengthOf(draw(&scene, through, lineAt(-0.5, 0.0)), &parts);
    check(parts == 1, "and so is one behind it where nothing is hidden");

    const Drawn drawn = draw(&scene, frame);
    const auto at = [&](double x, double y) {
        const GfVec2f p = pixel(x, y);
        return drawn.pixels.all[size_t(p[1]) * kSize + size_t(p[0])];
    };
    check(at(0, 0).primId == 7 && at(0, 0).instanceId == 0 && at(0, 0).elementId >= 0 && at(1.2, 0).primId < 0,
          "its pixels have its ids");
    check(isNear(at(0, 0).depth, camera.at(GfVec3d(0, 0, 0.02)).depth, 1e-3), "and its depth");
}

// A picture is the same whatever was drawn before it, and its lines stay on their strands.
void testSteady()
{
    Scene scene;
    setHair(&scene, curtain());
    const Frame frame = pictureOf(GfVec3d(0.3, -1, 0.3).GetNormalized());
    const Drawn first = draw(&scene, frame);
    check(isSame(first.strokes, draw(&scene, frame).strokes), "the same picture twice");
    Frame turned = frame;
    turned.view = GfMatrix4d().SetRotate(GfRotation(GfVec3d(0, 1, 0), 3.0)) * frame.view;
    const Drawn other = draw(&scene, turned);
    check(!isSame(first.strokes, other.strokes), "another from the side");
    check(isSame(first.strokes, draw(&scene, frame).strokes), "and the first one again after it");
    const std::set<int> before = first.elements(), after = other.elements();
    size_t stay = 0;
    for (const int i : before)
        stay += after.count(i);
    check(double(stay) > 0.85 * double(before.size()),
          "lines stay on their strands: " + std::to_string(stay) + " of " + std::to_string(before.size()));

    // The guides of a groom are the same ones each time, and the first few stand for all.
    const Strands strands(curtain());
    const auto guides = findHairGuides(strands), again = findHairGuides(strands);
    check(guides->strands == again->strands && guides->room == again->room, "the same guides");
    check(std::set<uint32_t>(guides->strands.begin(), guides->strands.end()).size() == guides->strands.size(), "each of them once");
    check(guides->room.size() == guides->strands.size() * size_t(kHairPoints) && guides->room[3 * kHairPoints] > 0.2f &&
              guides->room[1000 * kHairPoints] < 0.02f,
          "with less and less room: " + text(guides->room[3 * kHairPoints]) + ", " + text(guides->room[1000 * kHairPoints]));
    check(findHairGuides(Strands(StrandsInput()))->strands.empty(), "and none of no hair");
}

// Each instance is where it is and as large, with its number.
void testInstances()
{
    Scene scene;
    setHair(&scene, curtain(), {GfMatrix4d().SetScale(0.5) * GfMatrix4d().SetTranslate(GfVec3d(-1, 0, 0)),
                                GfMatrix4d().SetScale(0.5) * GfMatrix4d().SetTranslate(GfVec3d(1, 0, 0))});
    const Drawn drawn = draw(&scene, pictureOf(kDark));
    bool isRight = true;
    std::set<int> instances;
    for (const Stroke& stroke : drawn.strokes.strokes)
    {
        const StrokePoint& point = drawn.strokes.points[stroke.begin];
        instances.insert(point.instanceId);
        isRight = isRight && (point.p[0] > 200.0f) == (point.instanceId == 1) && point.primId == 7;
    }
    check(isRight && instances == std::set<int>{0, 1} && drawn.stats.prims == 2, "two instances");
    const double left = drawn.length(pixel(-2, -2), pixel(0, 2)), right = drawn.length(pixel(0, -2), pixel(2, 2));
    check(left > 200 && isNear(left, right, 0.15 * left), "with as much ink: " + text(left) + " and " + text(right));
}

// Hair with a gap in it has a border there, but not around a small one.
void testHoles()
{
    for (const double half : {0.06, 0.4})
    {
        StrandsInput input;
        hang(&input, 2000, -0.8, -half, 0.0);
        hang(&input, 2000, half, 0.8, 0.0);
        // Across the gap, above and below it.
        for (int i = 0; i < 1500; ++i)
        {
            const double y = (half + 0.7 * unitOf(uint32_t(i), 3u, 5u)) * (i % 2 ? 1.0 : -1.0);
            for (int k = 0; k < 3; ++k)
                input.points.push_back(GfVec3f(float(-0.7 + 0.7 * k), float(y), 0.0f));
            input.counts.push_back(3);
        }
        Scene scene;
        setHair(&scene, input, {GfMatrix4d(1.0)}, 0.8f, false);
        const double reach = half + 0.1, length = draw(&scene, pictureOf(kBright)).length(pixel(-reach, -reach), pixel(reach, reach));
        check(half < 0.1 ? length == 0.0 : isNear(length, 320.0, 60.0),
              "a gap " + text(2.0 * half) + " wide: " + text(length) + " pixels of border");
    }
}

// From close up there is hair everywhere, and no border, though most strands are beside the picture.
void testClose()
{
    StrandsInput input;
    for (int i = 0; i < 200000; ++i)
    {
        const double x = 30.0 * unitOf(uint32_t(i), 1u, 5u) - 15.0, y = 30.0 * unitOf(uint32_t(i), 2u, 5u) - 15.0;
        for (int k = 0; k < 3; ++k)
            input.points.push_back(GfVec3f(float(x), float(y - 0.3 * k), float(0.05 * k)));
        input.counts.push_back(3);
    }
    Scene scene;
    setHair(&scene, input, {GfMatrix4d(1.0)}, 0.8f, false);
    const Drawn drawn = draw(&scene, pictureOf(kBright));
    size_t covered = 0;
    for (const auto& pixel : drawn.pixels.all)
        covered += pixel.primId == 7;
    check(double(covered) > 0.995 * kSize * kSize, "hair everywhere: " + std::to_string(covered) + " pixels");
    check(drawn.length(pixel(-1.9, -1.9), pixel(1.9, 1.9)) == 0.0, "and no border");
}

// A groom written as pieces of strands is drawn like the same one of whole strands.
void testPieces()
{
    const int count = 1000, pieces = 8;
    const auto at = [](int strand, int k) {
        return GfVec3f(float(-0.8 + 1.6 * unitOf(uint32_t(strand), 1u, 5u) + 0.05 * std::sin(k)), float(1.2 - 0.25 * k), 0.0f);
    };
    StrandsInput whole, ends, over;
    over.kind = CurveKind::kBezier;
    for (int s = 0; s < count; ++s)
    {
        for (int k = 0; k <= pieces; ++k)
            whole.points.push_back(at(s, k));
        whole.counts.push_back(pieces + 1);
        for (int k = 0; k < pieces; ++k)
        {
            ends.points.insert(ends.points.end(), {at(s, k), at(s, k + 1)});
            ends.counts.push_back(2);
        }
        for (int k = 0; k + 3 <= pieces; ++k)
        {
            over.points.insert(over.points.end(), {at(s, k), at(s, k + 1), at(s, k + 2), at(s, k + 3)});
            over.counts.push_back(4);
        }
    }
    const Strands strands(whole), joined(ends), smooth(over);
    check(joined.points() == strands.points() && joined.firsts() == strands.firsts(), "curves from end to end are strands");
    check(joined.curveOf(3) == 3 * pieces && strands.curveOf(3) == 3, "with the number of their first curve");
    bool isThere = smooth.count() == size_t(count);
    for (size_t s = 0; isThere && s < smooth.count(); ++s)
        for (const int k : {0, 4, pieces})
        {
            float nearest = 1e9f;
            for (size_t i = smooth.firsts()[s]; i < smooth.firsts()[s + 1]; ++i)
                nearest = std::min(nearest, (smooth.points()[i] - at(int(s), k)).GetLength());
            isThere = isThere && nearest < 1e-5f;
        }
    check(isThere, "and so are curves that lie over each other");

    // Separate strands stay so, and so do a few wires that touch.
    check(Strands(curtain()).count() == 4000, "strands that do not touch stay as they are");
    StrandsInput wires;
    wires.points.assign(ends.points.begin(), ends.points.begin() + 20);
    wires.counts.assign(10, 2);
    check(Strands(wires).count() == 10, "and a few wires that touch");
}

// Lines in the color of their strands.
void testColors()
{
    const StrandsInput input = curtain();
    const auto strands = std::make_shared<const Strands>(input);
    StrandPlacement placement;
    placement.instances = {GfMatrix4d(1.0)};
    placement.styles = {{}};
    placement.instanceStyles = {0};
    placement.look.draw = StrandLook::Draw::kFlow;
    placement.look.hasStrandColor = true;
    placement.look.shade = 0.5f;
    placement.guides = findHairGuides(*strands);
    placement.material = SdfPath("/Looks/Hair");
    const GfVec3f red(1, 0, 0), blue(0, 0, 1), green(0, 1, 0);
    Scene scene;
    const auto drawWith = [&](std::shared_ptr<const StrandColors> colors, bool isOfMaterial = false) {
        placement.colors = std::move(colors);
        placement.areColorsOfMaterial = isOfMaterial;
        scene.setStrands(SdfPath("/Hair"), strands, placement);
        return draw(&scene, pictureOf(kDark));
    };
    const auto isAll = [](const Drawn& drawn, std::optional<GfVec3f> color) {
        return !drawn.strokes.strokes.empty() &&
               std::all_of(drawn.strokes.strokes.begin(), drawn.strokes.strokes.end(),
                           [&](const Stroke& stroke) { return stroke.color == color; });
    };
    const Drawn plain = drawWith(nullptr);
    check(isAll(plain, std::nullopt), "without any color that of the style");

    // Each strand has its own: red on the left, blue on the right.
    auto sides = std::make_shared<StrandColors>();
    for (size_t i = 0; i < strands->count(); ++i)
        sides->colors.push_back(input.points[i * 5][0] < 0.0f ? red : blue);
    const Drawn two = drawWith(sides);
    size_t wrong = 0, reds = 0, blues = 0;
    for (const Stroke& stroke : two.strokes.strokes)
    {
        const float x = two.strokes.points[(stroke.begin + stroke.end) / 2].p[0];
        if (std::abs(x - pixel(0, 0)[0]) < 30.0f)
            continue;  // where they meet
        const bool isLeft = x < pixel(0, 0)[0];
        ++(isLeft ? reds : blues);
        wrong += !stroke.color || (*stroke.color - (isLeft ? red : blue) * 0.5f).GetLength() > 0.01f;
    }
    check(wrong == 0 && reds > 3 && blues > 3, "lines have the color of their strands, so much darker: " + std::to_string(wrong) +
                                                  " of " + std::to_string(reds + blues) + " do not");
    const GfVec2f all0 = pixel(-2, -2), all1 = pixel(2, 2);
    check(std::abs(two.length(all0, all1) - plain.length(all0, all1)) < 0.01, "and lie where they were");

    // From red at the top to blue at the tip.
    auto along = std::make_shared<StrandColors>();
    along->each = 2;
    for (size_t i = 0; i < strands->count(); ++i)
        along->colors.insert(along->colors.end(), {red, blue});
    const Drawn faded = drawWith(along);
    bool isFaded = true;
    for (const Stroke& stroke : faded.strokes.strokes)
    {
        const double down = (1.2 - (double(faded.strokes.points[(stroke.begin + stroke.end) / 2].p[1]) - 200.0) / 100.0) / 2.2;
        isFaded = isFaded && stroke.color && std::abs((*stroke.color)[2] - 0.5 * down) < 0.06;
    }
    check(isFaded && faded.strokes.strokes.size() > plain.strokes.strokes.size(), "a color that changes along them does so in the lines");
    check(std::abs(faded.length(all0, all1) - plain.length(all0, all1)) < 0.01, "without a gap");

    // What the material says goes before what the curves say, unless it asks them.
    ColorMaterial material;
    material.ofStrands = green;
    scene.setColorMaterial(placement.material, material);
    check(isAll(drawWith(sides), green * 0.5f), "the color of the material goes first");
    check(!isAll(drawWith(sides, true), green * 0.5f), "unless it asks for theirs");
    material.ofStrands.reset();
    material.hasMean = true;
    material.key = "picture";
    material.load = [&] { return std::optional<GfVec3f>(blue); };
    scene.setColorMaterial(placement.material, material);
    check(!isAll(drawWith(sides), blue * 0.5f), "the mean of a texture is not better than theirs");
    check(isAll(drawWith(nullptr), blue * 0.5f), "but better than nothing");
    placement.look.hasStrandColor = false;
    check(isAll(drawWith(sides), std::nullopt), "and nobody has to ask for it");

    // The same for a choice of strands.
    placement.look.hasStrandColor = true;
    placement.look.draw = StrandLook::Draw::kChosen;
    placement.colors = nullptr;
    scene.setStrands(SdfPath("/Hair"), strands, placement);
    scene.applyEdits();
    const Frame frame = pictureOf(kDark);
    check(scene.commit(frame, kGoOn), "a choice is there");
    StyleTable styles(frame.settings.styles, [](const SdfPath&) { return nullptr; }, double(frame.height));
    Drawn chosen;
    addStrands(scene, frame, kGoOn, &styles, &chosen.strokes, &chosen.stats);
    check(isAll(chosen, blue * 0.5f), "chosen strands have it too");
}

// Strands that hang together, in four bundles with air between them.
StrandsInput bundles(double z = 0.0)
{
    StrandsInput input;
    for (const double x : {-1.2, -0.4, 0.4, 1.2})
        hang(&input, 300, x - 0.12, x + 0.12, z);
    return input;
}

void setLocks(Scene* scene, const StrandsInput& input, const std::shared_ptr<const HairLocks>& locks,
              const std::vector<GfMatrix4d>& instances = {GfMatrix4d(1.0)}, float shadow = StrandLook().shadow)
{
    StrandPlacement placement;
    placement.instances = instances;
    placement.styles = {{}};
    placement.instanceStyles.assign(instances.size(), 0);
    placement.primId = 7;
    placement.look.draw = StrandLook::Draw::kLocks;
    placement.look.shadow = shadow;
    placement.locks = locks;
    scene->setStrands(SdfPath("/Hair"), std::make_shared<const Strands>(input), placement);
}

// Which strands are a lock.
void testLocks()
{
    const Strands four(bundles());
    const std::shared_ptr<const HairLocks> found = findHairLocks(four, 0.05);
    bool isPure = true;
    size_t all = 0;
    for (const std::vector<uint32_t>& lock : found->strands)
    {
        all += lock.size();
        for (const uint32_t strand : lock)
            isPure = isPure && strand / 300 == lock.front() / 300;
    }
    check(isPure && found->strands.size() >= 4 && all == four.count(),
          "bundles are not mixed: " + std::to_string(found->strands.size()) + " locks");
    bool isIn = found->middle.size() == found->strands.size();
    for (size_t m = 0; m < found->middle.size() && isIn; ++m)
        isIn = std::count(found->strands[m].begin(), found->strands[m].end(), found->middle[m]) == 1;
    check(isIn, "and one of its strands stands for each");
    const size_t few = found->strands.size(), many = findHairLocks(four, 0.01)->strands.size();
    check(many > 2 * few, "smaller locks are more: " + std::to_string(many));
    check(findHairLocks(four, 0.05)->strands == found->strands, "the same ones every time");

    // Short hair beside long hair.
    StrandsInput mixed;
    hang(&mixed, 1000, -0.5, 0.5, 0.0);
    for (int i = 0; i < 60; ++i)
    {
        const float x = 0.1f * float(unitOf(uint32_t(i), 3u, 5u)) + 0.6f;
        mixed.points.insert(mixed.points.end(), {GfVec3f(x, 1.2f, 0.0f), GfVec3f(x, 1.0f, 0.0f)});
        mixed.counts.push_back(2);
    }
    bool isApart = true;
    const std::shared_ptr<const HairLocks> ofMixed = findHairLocks(Strands(mixed), 0.03);
    for (const std::vector<uint32_t>& lock : ofMixed->strands)
        isApart = isApart && (lock.front() >= 1000) == (lock.back() >= 1000);
    check(isApart, "a short bundle is no part of a long one");

    check(findHairLocks(Strands(StrandsInput()), 0.02)->strands.empty(), "no hair has none");
    const std::vector<GfVec3d> tube = tubeOf(four, found->strands[0], GfMatrix4d(1.0));
    GfRange3d root, tip;
    for (int i = 0; i < kLockSides; ++i)
    {
        root.UnionWith(tube[size_t(5 * kLockSides + i)]);
        tip.UnionWith(tube[size_t((kHairPoints - 1) * kLockSides + i)]);
    }
    check(tube.size() == size_t(kHairPoints * kLockSides) && tip.GetSize().GetLength() < 0.01 * root.GetSize().GetLength(),
          "its form ends in a point");
}

// Their lines.
void testLockLines()
{
    const StrandsInput input = bundles();
    // So large that each bundle is one.
    const std::shared_ptr<const HairLocks> locks = findHairLocks(Strands(input), 0.05);
    for (const bool isParallel : {false, true})
    {
        const std::string name = isParallel ? "parallel: " : "";
        Scene scene;
        setLocks(&scene, input, locks);
        const Drawn bright = draw(&scene, pictureOf(kBright, isParallel));
        check(bright.isDone, name + "done");
        for (const double x : {-1.2, -0.4, 0.4, 1.2})
        {
            const double left = bright.length(pixel(x - 0.25, -0.5), pixel(x, 0.8)), right = bright.length(pixel(x, -0.5), pixel(x + 0.25, 0.8));
            check(left > 90 && right > 90 && left < 300 && right < 300,
                  name + "an outline on each side of a lock: " + text(left) + ", " + text(right));
        }
        check(bright.length(pixel(-0.95, -0.9), pixel(-0.65, 1.0)) == 0.0, name + "and none between them");
        bool isNear = true;
        for (const StrokePoint& point : bright.strokes.points)
            isNear = isNear && point.p[1] > pixel(0, -1.1)[1] && point.p[1] < pixel(0, 1.3)[1] && point.primId == 7;
        check(isNear, name + "or beyond the hair");
        const Drawn dark = draw(&scene, pictureOf(kDark, isParallel));
        check(dark.length(pixel(-2, -2), pixel(2, 2)) > 1.2 * bright.length(pixel(-2, -2), pixel(2, 2)), name + "more where it is dark");
        check(isSame(dark.strokes, draw(&scene, pictureOf(kDark, isParallel)).strokes), name + "the same again");
    }

    // A body before the two on the left, and lines behind those on the right.
    Scene scene;
    setLocks(&scene, input, locks);
    MeshInput body;
    body.points = {GfVec3f(-2.5f, -2.5f, 1), GfVec3f(0, -2.5f, 1), GfVec3f(0, 2.5f, 1), GfVec3f(-2.5f, 2.5f, 1)};
    body.triangles = {GfVec3i(0, 1, 2), GfVec3i(0, 2, 3)};
    body.triangleFaces = {0, 0};
    addMesh(&scene, "/Body", body);
    const Drawn half = draw(&scene, pictureOf(kDark));
    check(half.length(pixel(-1.6, -1), pixel(-0.25, 1)) == 0.0 && half.length(pixel(0.2, -1), pixel(1.6, 1)) > 300.0,
          "a body hides the locks behind it");

    // Two instances, one of them moved down.
    Scene twice;
    GfMatrix4d below(1.0);
    below.SetTranslate(GfVec3d(0.0, 0.0, -3.0));
    setLocks(&twice, input, locks, {GfMatrix4d(1.0), below});
    std::set<int> instances;
    for (const StrokePoint& point : draw(&twice, pictureOf(kDark)).strokes.points)
        instances.insert(point.instanceId);
    check(instances == std::set<int>{0, 1}, "each instance has its own");

    // Who has no locks yet has the border, as with the flow.
    Scene bare;
    setLocks(&bare, input, nullptr);
    check(draw(&bare, pictureOf(kDark)).stats.strokes > 0, "only the border without locks");
    setLocks(&bare, input, locks);
    int asked = 0;
    for (int stop = 1; stop < 6; ++stop)
    {
        asked = 0;
        check(!draw(&bare, pictureOf(kDark), {}, [&] { return ++asked >= stop; }).isDone, "it can be stopped");
    }

    // In the color of the strands: that of the one in the middle.
    const auto strands = std::make_shared<const Strands>(input);
    StrandPlacement placement;
    placement.instances = {GfMatrix4d(1.0)};
    placement.styles = {{}};
    placement.instanceStyles = {0};
    placement.look.draw = StrandLook::Draw::kLocks;
    placement.look.hasStrandColor = true;
    placement.look.shade = 1.0f;
    placement.locks = locks;
    auto colors = std::make_shared<StrandColors>();
    for (size_t i = 0; i < strands->count(); ++i)
        colors->colors.push_back(i < 600 ? GfVec3f(1, 0, 0) : GfVec3f(0, 0, 1));
    placement.colors = colors;
    bare.setStrands(SdfPath("/Hair"), strands, placement);
    bool isRight = true;
    const Drawn colored = draw(&bare, pictureOf(kDark));
    for (const Stroke& stroke : colored.strokes.strokes)
        isRight = isRight && stroke.color &&
                  (*stroke.color)[colored.strokes.points[stroke.begin].p[0] < pixel(0, 0)[0] ? 0 : 2] > 0.99f;
    check(isRight && !colored.strokes.strokes.empty(), "each in its own color");

    // Odd hair.
    StrandsInput odd;
    hang(&odd, 50, 0.0, 0.0, 0.0);
    hang(&odd, 50, 0.5, 0.6, 30.0);
    odd.points.insert(odd.points.end(), 20, GfVec3f(0.0f));
    odd.counts.insert(odd.counts.end(), 10, 2);
    odd.points[3] = GfVec3f(NAN);
    Scene strange;
    setLocks(&strange, odd, findHairLocks(Strands(odd), 0.02), {GfMatrix4d(1.0), GfMatrix4d(0.0)});
    const Drawn drawn = draw(&strange, pictureOf(kDark));
    bool isFine = drawn.isDone;
    for (const StrokePoint& point : drawn.strokes.points)
        isFine = isFine && std::isfinite(point.p[0]) && std::isfinite(point.p[1]) && std::isfinite(point.width);
    check(isFine, "odd hair does no harm");
}

// The forms of locks stay from one picture to the next, which must not show: each picture is that of a new scene.
void testKept()
{
    const StrandsInput input = bundles();
    StrandsInput bent = input;
    for (GfVec3f& p : bent.points)
        p[0] += 0.1f * (1.2f - p[1]) * (1.2f - p[1]);
    const auto locks = findHairLocks(Strands(input), 0.05), others = findHairLocks(Strands(input), 0.02);
    GfMatrix4d aside(1.0);
    aside.SetTranslate(GfVec3d(0.3, 0.1, 0.0));
    Frame turned = pictureOf(kDark);
    turned.view = GfMatrix4d().SetRotate(GfRotation(GfVec3d(0, 1, 0), 25.0)) * turned.view;
    Scene scene;
    const auto isAsNew = [&](const StrandsInput& hair, const std::shared_ptr<const HairLocks>& of,
                             const std::vector<GfMatrix4d>& instances, const Frame& frame) {
        Scene fresh;
        setLocks(&fresh, hair, of, instances);
        const Drawn kept = draw(&scene, frame), made = draw(&fresh, frame);
        return kept.isDone && !kept.strokes.strokes.empty() && isSame(kept.strokes, made.strokes);
    };
    const std::vector<GfMatrix4d> one{GfMatrix4d(1.0)};
    setLocks(&scene, input, locks);
    check(isAsNew(input, locks, one, pictureOf(kDark)), "the first picture");
    const std::shared_ptr<LockForms> forms = scene.lockForms();
    check(isAsNew(input, locks, one, turned) && forms && scene.lockForms() == forms, "another camera");
    setLocks(&scene, bent, locks);
    check(isAsNew(bent, locks, one, turned), "hair that moved");
    setLocks(&scene, bent, others);
    check(isAsNew(bent, others, one, turned), "more locks");
    setLocks(&scene, bent, locks);
    check(isAsNew(bent, locks, one, turned), "fewer locks");
    setLocks(&scene, bent, locks, {aside});
    check(isAsNew(bent, locks, {aside}, turned), "hair in another place");
    setLocks(&scene, bent, locks, {GfMatrix4d(1.0), aside});
    check(isAsNew(bent, locks, {GfMatrix4d(1.0), aside}, turned), "one more instance");

    // Stopped on the way.
    setLocks(&scene, input, others);
    for (int stop = 1; stop < 12; ++stop)
    {
        int asked = 0;
        draw(&scene, turned, {}, [&] { return ++asked >= stop; });
    }
    check(isAsNew(input, others, one, turned), "after some that were stopped");
    scene.removeStrands(SdfPath("/Hair"));
    check(draw(&scene, turned).strokes.strokes.empty(), "nothing of hair that is gone");
    setLocks(&scene, input, locks);
    check(isAsNew(input, locks, one, turned), "and all of it once it is back");
}

// The nearest strand is at each pixel, in whatever order they come and wherever the picture is cut into parts.
void testOrder()
{
    const StrandsInput input = curtain();
    StrandsInput reversed;
    for (size_t i = input.counts.size(); i-- > 0;)
    {
        reversed.points.insert(reversed.points.end(), &input.points[5 * i], &input.points[5 * i] + 5);
        reversed.counts.push_back(5);
    }
    MeshInput body;
    body.points = {GfVec3f(-0.5f, -0.5f, 1), GfVec3f(0.2f, -0.5f, 1), GfVec3f(0.2f, 0.3f, 1), GfVec3f(-0.5f, 0.3f, 1)};
    body.triangles = {GfVec3i(0, 1, 2), GfVec3i(0, 2, 3)};
    body.triangleFaces = {0, 0};
    Scene one, other;
    for (Scene* const scene : {&one, &other})
        addMesh(scene, "/Body", body);
    setHair(&one, input);
    setHair(&other, reversed);
    const Drawn a = draw(&one, pictureOf(kDark)), b = draw(&other, pictureOf(kDark));
    size_t differ = 0, hair = 0;
    for (size_t i = 0; i < a.pixels.all.size(); ++i)
    {
        const HairPixels::Pixel &p = a.pixels.all[i], &q = b.pixels.all[i];
        hair += p.primId >= 0;
        // At the same distance it is the first one.
        differ += p.primId != q.primId || p.depth != q.depth;
    }
    check(hair > 20000 && differ == 0, std::to_string(differ) + " of " + std::to_string(hair) + " pixels depend on the order");

    // The short question and the long one have the same answer.
    size_t wrong = 0, hits = 0;
    for (const bool isClear : {false, true})
    {
        if (isClear)
        {
            Placement placement;
            placement.instances = {GfMatrix4d(1.0)};
            placement.styles = {{}};
            placement.instanceStyles = {0};
            placement.transmission = 0.5f;
            auto pane = std::make_shared<Mesh>();
            MeshInput glass = body;
            for (GfVec3f& p : glass.points)
                p += GfVec3f(0.3f, 0.3f, 0.5f);
            pane->build(glass);
            one.setMesh(SdfPath("/Pane"), pane, placement);
        }
        Frame frame = pictureOf(kDark);
        frame.settings.styles.through.show = true;
        draw(&one, frame);
        for (uint32_t i = 0; i < 20000; ++i)
        {
            const auto any = [&](uint32_t n) { return 1.5 * (2.0 * unitOf(i, n, 9u) - 1.0); };
            const GfVec3d from(any(1), any(2), 3.0), to(any(3), any(4), any(5));
            for (const double until : {1.0, 1.0 - 1e-3, 0.7})
            {
                const bool isHit = one.isHit(from, to, until);
                wrong += isHit != (one.firstHit(from, to) < until);
                hits += isHit;
            }
        }
    }
    check(wrong == 0 && hits > 5000 && hits < 100000, std::to_string(wrong) + " wrong, " + std::to_string(hits) + " hits");
}

// What is no hair at all, or odd, does no harm.
void testOdd()
{
    for (const int kind : {0, 1, 2, 3, 4})
    {
        StrandsInput input;
        if (kind == 1)
            hang(&input, 1, 0.0, 0.0, 0.0);
        else if (kind == 2)  // all at one place
            for (int i = 0; i < 30; ++i)
            {
                input.points.insert(input.points.end(), 3, GfVec3f(0.0f));
                input.counts.push_back(3);
            }
        else if (kind == 3)  // behind the camera and through it
            for (int i = 0; i < 500; ++i)
            {
                input.points.push_back(GfVec3f(0.001f * float(i), -1, 30));
                input.points.push_back(GfVec3f(0.001f * float(i), 1, -30));
                input.counts.push_back(2);
            }
        else if (kind == 4)
        {
            hang(&input, 300, -0.5, 0.5, 0.0);
            input.points[700] = GfVec3f(NAN);
        }
        Scene scene;
        setHair(&scene, input, {GfMatrix4d(1.0), GfMatrix4d(0.0)});
        const Drawn drawn = draw(&scene, pictureOf(kDark));
        bool isFine = drawn.isDone;
        for (const StrokePoint& point : drawn.strokes.points)
            isFine = isFine && std::isfinite(point.p[0]) && std::isfinite(point.p[1]) && std::isfinite(point.width) &&
                     std::isfinite(point.depth);
        check(isFine, "odd hair " + std::to_string(kind) + ": " + std::to_string(drawn.strokes.strokes.size()) + " strokes");
    }
}

}  // namespace

int main(int argc, char** argv)
{
    const std::string which = argc > 1 ? argv[1] : "";
    const std::vector<std::pair<std::string, void (*)()>> cases = {
        {"border", testBorder}, {"flow", testFlow},           {"edges", testEdges}, {"hides", testHides},
        {"steady", testSteady}, {"instances", testInstances}, {"odd", testOdd},
        {"holes", testHoles},   {"close", testClose},         {"pieces", testPieces},
        {"colors", testColors}, {"locks", testLocks},         {"locklines", testLockLines},
        {"kept", testKept},     {"order", testOrder}};
    for (const auto& [name, run] : cases)
        if (name == which)
        {
            run();
            return failures ? 1 : 0;
        }
    std::printf("no case '%s'\n", which.c_str());
    return 2;
}
