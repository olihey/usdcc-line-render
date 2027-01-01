// Curves from a stage to a picture: which prims are drawn, in what style, and what changes them.
#include "viewport.h"

#include <pxr/imaging/hio/image.h>
#include <pxr/usd/usd/relationship.h>
#include <pxr/usd/usdGeom/basisCurves.h>
#include <pxr/usd/usdGeom/pointInstancer.h>
#include <pxr/usd/usdGeom/sphere.h>
#include <pxr/usd/usdGeom/primvarsAPI.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/shader.h>

#include <filesystem>
#include <map>
#include <set>
#include <string>

namespace {

const SdfPath kCamera("/Camera");
const GfVec3f kRed(1, 0, 0);

template <class T>
void say(const UsdPrim& prim, const char* name, const SdfValueTypeName& type, const T& value)
{
    prim.CreateAttribute(TfToken(name), type, true).Set(value);
}
void sayStrands(const UsdPrim& prim, const char* how)
{
    say(prim, "npr:strands", SdfValueTypeNames->Token, TfToken(how));
}

// A pixel for a place at the origin's plane, where one unit is 20 pixels.
int pixelOf(double along) { return kSize / 2 + int(std::lround(20.0 * along)); }

bool isInk(const Result& result, int x, int y) { return result.color[4 * at(x, y) + 3] >= 0.5f; }
// At a place that is between two columns.
bool isInkAt(const Result& result, double x, double y)
{
    return isInk(result, pixelOf(x) - 1, pixelOf(y)) || isInk(result, pixelOf(x), pixelOf(y));
}
int ink(const Result& result)
{
    int count = 0;
    for (size_t i = 0; i < result.primId.size(); ++i)
        count += result.color[4 * i + 3] >= 0.5f;
    return count;
}
// The ink in the rows around one, from one column to before another.
int inkAt(const Result& result, double y, double from = -4.5, double to = 4.5)
{
    int count = 0;
    for (int row = pixelOf(y) - 2; row <= pixelOf(y) + 2; ++row)
        for (int x = pixelOf(from); x < pixelOf(to); ++x)
            count += isInk(result, x, row);
    return count;
}

// Three level wires, at y = -2, 0 and 2, from x = -3 to 3.
UsdGeomBasisCurves addWires(const UsdStageRefPtr& stage, const char* path)
{
    UsdGeomBasisCurves curves = UsdGeomBasisCurves::Define(stage, SdfPath(path));
    curves.CreateTypeAttr().Set(UsdGeomTokens->linear);
    curves.CreatePointsAttr().Set(VtVec3fArray{GfVec3f(-3, -2, 0), GfVec3f(3, -2, 0), GfVec3f(-3, 0, 0), GfVec3f(0, 0, 0),
                                               GfVec3f(3, 0, 0), GfVec3f(-3, 2, 0), GfVec3f(3, 2, 0)});
    curves.CreateCurveVertexCountsAttr().Set(VtIntArray{2, 3, 2});
    return curves;
}

// Fur that stands up on a ball around the origin.
UsdGeomBasisCurves addFur(const UsdStageRefPtr& stage, const char* path, int count, double radius, double length)
{
    UsdGeomBasisCurves curves = UsdGeomBasisCurves::Define(stage, SdfPath(path));
    curves.CreateTypeAttr().Set(UsdGeomTokens->linear);
    VtVec3fArray points;
    VtIntArray counts;
    for (int i = 0; i < count; ++i)
    {
        const double y = 1.0 - 2.0 * (double(i) + 0.5) / double(count), around = std::sqrt(std::max(0.0, 1.0 - y * y));
        const double turn = double(i) * M_PI * (3.0 - std::sqrt(5.0));
        const GfVec3d out(std::cos(turn) * around, y, std::sin(turn) * around);
        for (int k = 0; k < 3; ++k)
            points.push_back(GfVec3f(out * (radius + 0.5 * length * k)));
        counts.push_back(3);
    }
    curves.CreatePointsAttr().Set(points);
    curves.CreateCurveVertexCountsAttr().Set(counts);
    return curves;
}

// Wires are drawn, each a line of its prim.
void testWires()
{
    const UsdStageRefPtr stage = newStage();
    const UsdPrim world = UsdGeomXform::Define(stage, SdfPath("/World")).GetPrim();
    UsdGeomBasisCurves wires = addWires(stage, "/World/Wires");
    Viewport viewport(stage, kCamera);
    const Result plain = viewport.render();
    check(viewport.stat("strands") == 3 && viewport.stat("strandsDrawn") == 3 && viewport.stat("strandStrokes") == 3,
          "three wires are three strokes: " + std::to_string(viewport.stat("strandStrokes")));
    check(inkAt(plain, -2) > 100 && inkAt(plain, 0) > 100 && inkAt(plain, 2) > 100 && inkAt(plain, 1) == 0,
          "where they are: " + std::to_string(inkAt(plain, 0)));
    check(inkAt(plain, 0, -4.5, -3.3) == 0 && inkAt(plain, 0, 3.3, 4.5) == 0, "and no longer than they are");

    // The curve's number is the element, and the prim is picked.
    std::set<int> elements;
    for (const double y : {-2.0, 0.0, 2.0})
        elements.insert(plain.elementId[at(pixelOf(1.0), pixelOf(y))]);
    check(elements == std::set<int>{0, 1, 2} && plain.elementId[at(pixelOf(1.0), pixelOf(0.0))] == 1,
          "each with the number of its curve");
    int instance = -1;
    // Hydra picks with a graphics device only.
    check(!engineParameters().gpuEnabled ||
              viewport.pick(pixelOf(1.0), pixelOf(0.0), &instance) == SdfPath("/World/Wires"),
          "a wire is picked");

    // The style of the prim is theirs.
    const UsdPrim pen = stage->DefinePrim(SdfPath("/Pen"), TfToken("LineStyle"));
    say(pen, "npr:color", SdfValueTypeNames->Color3f, kRed);
    say(pen, "npr:width", SdfValueTypeNames->Float, 4.0f);
    wires.GetPrim().CreateRelationship(TfToken("npr:style"), true).SetTargets({SdfPath("/Pen")});
    const Result red = viewport.render();
    const size_t middle = 4 * at(pixelOf(1.0), pixelOf(0.0));
    check(red.color[middle] > 0.9f && red.color[middle + 1] < 0.1f && inkAt(red, 0) > 2 * inkAt(plain, 0),
          "they have the style of their prim: " + std::to_string(inkAt(red, 0)) + " pixels of ink");

    // Their own widths count where they are more than the style's.
    wires.CreateWidthsAttr().Set(VtFloatArray{0.6f});
    wires.SetWidthsInterpolation(UsdGeomTokens->constant);
    const Result wide = viewport.render();
    check(ink(wide) > 2 * ink(red), "and the width of their curves, if that is more: " +
                                                                           std::to_string(ink(wide)) + " for " +
                                                                           std::to_string(ink(red)));
    wires.CreateWidthsAttr().Set(VtFloatArray{0.6f, 0.6f, 0.0f, 0.0f, 0.0f, 0.6f, 0.6f});
    wires.SetWidthsInterpolation(UsdGeomTokens->vertex);
    const Result some = viewport.render();
    check(inkAt(some, 0) < inkAt(wide, 0) && inkAt(some, 2) > inkAt(red, 2), "for each point");
    wires.CreateWidthsAttr().Set(VtFloatArray{0.6f, 0.0f, 0.6f});
    wires.SetWidthsInterpolation(UsdGeomTokens->uniform);
    const Result each = viewport.render();
    check(inkAt(each, 0) < inkAt(wide, 0) && inkAt(each, 2) > inkAt(red, 2) && inkAt(each, -2) > inkAt(red, -2),
          "or for each curve");
    wires.GetWidthsAttr().Block();

    // What a prim above says goes for them, and what they say themselves goes before that.
    sayStrands(world, "none");
    check(ink(viewport.render()) == 0 && viewport.stat("strands") == 0, "none if a prim above says so");
    sayStrands(wires.GetPrim(), "all");
    check(inkAt(viewport.render(), 0) == inkAt(red, 0), "but for what they say themselves");
    world.GetAttribute(TfToken("npr:strands")).Clear();

    // What moves them moves the strokes.
    UsdGeomXformCommonAPI(wires).SetTranslate(GfVec3d(0, 1, 0));
    const Result moved = viewport.render();
    check(inkAt(moved, 1) == inkAt(red, 0) && inkAt(moved, 0) == 0, "they move with their prim");
    UsdGeomXformCommonAPI(wires).SetTranslate(GfVec3d(0, 0, 0));
    VtVec3fArray points;
    wires.GetPointsAttr().Get(&points);
    points[5] = GfVec3f(-3, 3, 0);
    points[6] = GfVec3f(3, 3, 0);
    wires.GetPointsAttr().Set(points);
    const Result bent = viewport.render();
    check(inkAt(bent, 3) > 100 && inkAt(bent, 2) == 0 && inkAt(bent, 0) == inkAt(red, 0), "and with their points");

    UsdGeomImageable(wires).MakeInvisible();
    check(ink(viewport.render()) == 0 && viewport.stat("strands") == 0, "and are gone when they are invisible");
    UsdGeomImageable(wires).MakeVisible();
    check(inkAt(viewport.render(), 0) == inkAt(red, 0), "and back when they are not");
    stage->RemovePrim(SdfPath("/World/Wires"));
    check(ink(viewport.render()) == 0, "and gone with their prim");
}

// Smooth curves, and those that share points.
void testCurves()
{
    const UsdStageRefPtr stage = newStage();
    UsdGeomBasisCurves curve = UsdGeomBasisCurves::Define(stage, SdfPath("/Curve"));
    curve.CreateTypeAttr().Set(UsdGeomTokens->cubic);
    curve.CreateBasisAttr().Set(UsdGeomTokens->bezier);
    curve.CreatePointsAttr().Set(VtVec3fArray{GfVec3f(-3, 0, 0), GfVec3f(-3, 4, 0), GfVec3f(3, 4, 0), GfVec3f(3, 0, 0)});
    curve.CreateCurveVertexCountsAttr().Set(VtIntArray{4});
    Viewport viewport(stage, kCamera);
    const Result bezier = viewport.render();
    // It is at y = 3 in its middle, and its points are not on it.
    check(viewport.stat("strandStrokes") == 1 && inkAt(bezier, 2.95, -0.5, 0.5) > 15 && inkAt(bezier, 4) == 0 &&
              isInkAt(bezier, -3, 0.2) && isInkAt(bezier, 3, 0.2),
          "a Bezier curve is round: " + std::to_string(inkAt(bezier, 2.95, -0.5, 0.5)));

    // One number for each end of its one piece.
    curve.CreateWidthsAttr().Set(VtFloatArray{0.5f, 0.0f});
    curve.SetWidthsInterpolation(UsdGeomTokens->varying);
    const Result thin = viewport.render();
    check(inkAt(thin, 1, -4, -2) > 2 * inkAt(thin, 1, 2, 4) && inkAt(thin, 1, 2, 4) > 0,
          "with widths along it: " + std::to_string(inkAt(thin, 1, -4, -2)) + " and " + std::to_string(inkAt(thin, 1, 2, 4)));
    curve.GetWidthsAttr().Block();

    curve.CreateBasisAttr().Set(UsdGeomTokens->bspline);
    const Result spline = viewport.render();
    check(viewport.stat("strandStrokes") == 1 && !isInkAt(spline, -3, 0.2) && inkAt(spline, 3.75, -1, 1) > 20,
          "a B-spline stops short of its ends");
    curve.CreateWrapAttr().Set(UsdGeomTokens->pinned);
    check(isInkAt(viewport.render(), -3, 0.2), "and a pinned one does not");

    // Straight lines from one to the next, and back to the first.
    curve.CreateTypeAttr().Set(UsdGeomTokens->linear);
    curve.CreateWrapAttr().Set(UsdGeomTokens->periodic);
    const Result closed = viewport.render();
    check(inkAt(closed, 0, -2.5, 2.5) > 80 && inkAt(closed, 4, -2.5, 2.5) > 80, "a closed one goes back to where it starts");
    curve.CreateWrapAttr().Set(UsdGeomTokens->nonperiodic);
    check(inkAt(viewport.render(), 0, -2.5, 2.5) == 0, "and an open one does not");
}

// Fur on a ball: a choice of it, which the ball hides.
void testFur()
{
    const UsdStageRefPtr stage = newStage();
    const UsdPrim world = UsdGeomXform::Define(stage, SdfPath("/World")).GetPrim();
    UsdGeomSphere::Define(stage, SdfPath("/World/Skin")).CreateRadiusAttr().Set(3.0);
    const int count = 12000;
    const UsdGeomBasisCurves fur = addFur(stage, "/World/Fur", count, 3.0, 0.6);
    Viewport viewport(stage, kCamera);
    const Result chosen = viewport.render();
    const int some = viewport.stat("strandsDrawn"), strokes = viewport.stat("strandStrokes");
    check(viewport.stat("strands") == count && some > 50 && some < count / 4 && strokes > 50 && strokes <= some,
          "of many strands a few are drawn: " + std::to_string(some) + ", " + std::to_string(strokes) + " strokes");
    // Beyond the ball's outline there is fur, and beyond its ends nothing.
    int around = 0, beyond = 0;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
        {
            const double away = std::hypot(x + 0.5 - kSize / 2, y + 0.5 - kSize / 2) / 20.0;
            around += away > 3.1 && away < 3.55 && isInk(chosen, x, y);
            beyond += away > 3.75 && isInk(chosen, x, y);
        }
    check(around > 100 && beyond == 0, "it stands out over the outline: " + std::to_string(around) + " pixels");

    sayStrands(world, "all");
    viewport.render();
    // The ball hides the far half.
    check(viewport.stat("strandsDrawn") == count && viewport.stat("strandStrokes") < count * 9 / 10 &&
              viewport.stat("strandStrokes") > count / 2,
          "all of them if a prim above says so: " + std::to_string(viewport.stat("strandStrokes")) + " strokes");
    sayStrands(world, "chosen");
    viewport.render();
    check(viewport.stat("strandsDrawn") == some, "and the same choice again");

    say(fur.GetPrim(), "npr:strands:spacing", SdfValueTypeNames->Float, 12.0f);
    viewport.render();
    const int apart = viewport.stat("strandsDrawn");
    check(apart < some * 2 / 5 && apart > some / 8, "fewer with more space between them: " + std::to_string(apart));
    fur.GetPrim().GetAttribute(TfToken("npr:strands:spacing")).Clear();
    say(fur.GetPrim(), "npr:strands:shadow", SdfValueTypeNames->Float, 0.0f);
    viewport.render();
    check(viewport.stat("strandsDrawn") < some, "and without those in the shadow: " + std::to_string(viewport.stat("strandsDrawn")));
    fur.GetPrim().GetAttribute(TfToken("npr:strands:shadow")).Clear();

    // A few strands are wires, unless something says otherwise.
    stage->RemovePrim(SdfPath("/World/Fur"));
    world.GetAttribute(TfToken("npr:strands")).Clear();
    addFur(stage, "/World/Fur", 500, 3.0, 0.6);
    viewport.render();
    check(viewport.stat("strandsDrawn") == 500, "every one of a few strands is drawn");
}

// The instances of a point instancer each have their wires.
void testInstances()
{
    const UsdStageRefPtr stage = newStage();
    UsdGeomPointInstancer instancer = UsdGeomPointInstancer::Define(stage, SdfPath("/Instancer"));
    addWires(stage, "/Instancer/Wires");
    instancer.CreatePrototypesRel().SetTargets({SdfPath("/Instancer/Wires")});
    instancer.CreateProtoIndicesAttr().Set(VtIntArray{0, 0});
    instancer.CreatePositionsAttr().Set(VtVec3fArray{GfVec3f(0, -1.5f, 0), GfVec3f(0, 1, 0)});
    instancer.CreateScalesAttr().Set(VtVec3fArray{GfVec3f(0.5f), GfVec3f(0.5f)});
    Viewport viewport(stage, kCamera);
    const Result result = viewport.render();
    check(viewport.stat("strands") == 6 && viewport.stat("strandStrokes") == 6, "two instances are twice the strokes");
    // The wires at y = 0 of each.
    check(inkAt(result, -1.5, -1.5, 1.5) > 50 && inkAt(result, 1, -1.5, 1.5) > 50 && inkAt(result, 1, -3, -1.7) == 0,
          "where the instances are, and as large");
    const size_t low = at(pixelOf(0.5), pixelOf(-1.5)), high = at(pixelOf(0.5), pixelOf(1.0));
    check(result.instanceId[low] == 0 && result.instanceId[high] == 1 && result.elementId[low] == 1 &&
              result.elementId[high] == 1,
          "each with its number");
}

// Long hair that hangs before a ball, 3 wide: its guides come from where it is at rest.
void testFlow()
{
    const UsdStageRefPtr stage = newStage();
    const UsdPrim world = UsdGeomXform::Define(stage, SdfPath("/World")).GetPrim();
    UsdGeomSphere::Define(stage, SdfPath("/World/Ball")).CreateRadiusAttr().Set(2.0);
    UsdGeomBasisCurves hair = UsdGeomBasisCurves::Define(stage, SdfPath("/World/Hair"));
    hair.CreateTypeAttr().Set(UsdGeomTokens->linear);
    constexpr int kCount = 3000;
    // Swings to the right from the first frame to the last.
    const auto pointsAt = [&](double swing) {
        VtVec3fArray points;
        for (int i = 0; i < kCount; ++i)
            for (int k = 0; k < 4; ++k)
                points.push_back(GfVec3f(float(-1.5 + 3.0 * std::fmod(i * 0.618034, 1.0) + swing * k / 3.0),
                                         float(3.0 - 2.0 * k), float(2.5 + 0.001 * (i % 50))));
        return points;
    };
    hair.CreatePointsAttr().Set(pointsAt(0.0), 1.0);
    hair.GetPointsAttr().Set(pointsAt(1.0), 10.0);
    hair.CreateCurveVertexCountsAttr().Set(VtIntArray(size_t(kCount), 4));
    // Said above it, and dark: the light comes along the strands.
    sayStrands(world, "flow");
    say(world, "npr:strands:spacing", SdfValueTypeNames->Float, 2.0f);
    Viewport viewport(stage, kCamera);
    viewport.set("npr:marks:light", VtValue(GfVec3f(0, 1, 0)));
    viewport.setFrame(1.0);
    const Result first = viewport.render();
    const int strokes = viewport.stat("strandStrokes"), drawn = viewport.stat("strandsDrawn");
    check(viewport.stat("strands") == kCount && drawn > 5 && drawn < kCount / 10 && strokes > drawn,
          "a prim above can ask for it: " + std::to_string(drawn) + " strands have lines, in " + std::to_string(strokes) + " strokes");
    // The strands with a line within the hair: its border is on others in every frame.
    const auto idsOf = [](const Result& result) {
        std::set<int> ids;
        for (int y = pixelOf(0.0); y < pixelOf(2.0); ++y)
            for (int x = pixelOf(-1.0); x < pixelOf(1.3); ++x)
                if (isInk(result, x, y))
                    ids.insert(result.elementId[at(x, y)]);
        return ids;
    };

    // In another frame most lines are on the same strands, and that frame is the same for who starts there.
    viewport.setFrame(10.0);
    const Result last = viewport.render();
    const std::set<int> before = idsOf(first), after = idsOf(last);
    size_t stay = 0;
    for (const int id : before)
        stay += after.count(id);
    check(stay * 10 > before.size() * 6, "they stay on their strands: " + std::to_string(stay) + " of " + std::to_string(before.size()));
    Viewport fresh(stage, kCamera);
    fresh.set("npr:marks:light", VtValue(GfVec3f(0, 1, 0)));
    fresh.setFrame(10.0);
    check(fresh.render().color == last.color, "a frame is the same whatever was drawn before it");
    viewport.setFrame(1.0);
    check(viewport.render().color == first.color, "and so is the first one again");

    // To and fro.
    sayStrands(hair.GetPrim(), "none");
    const Result bare = viewport.render();
    check(viewport.stat("strandStrokes") == 0 && ink(bare) > 0, "without it the ball is left");
    sayStrands(hair.GetPrim(), "chosen");
    viewport.render();
    check(viewport.stat("strandStrokes") > 0, "or a choice of its strands");
    hair.GetPrim().GetAttribute(TfToken("npr:strands")).Clear();
    check(viewport.render().color == first.color, "and it comes back as it was");
    // The ball's outline is 2 from the middle. Beside the hair it is seen, and behind it there is none.
    check(inkAt(bare, 1.9, -0.9, -0.4) > 0, "the top of the ball without the hair");
    hair.GetPrim().GetAttribute(TfToken("npr:strands")).Clear();
    say(hair.GetPrim(), "npr:strands:shadow", SdfValueTypeNames->Float, 0.0f);
    check(inkAt(viewport.render(), 1.9, -0.9, -0.4) == 0, "is not there behind it");
    UsdGeomImageable(hair).MakeInvisible();
    check(viewport.render().color == bare.color, "hair that cannot be seen hides nothing");
}

// Locks that swing before a ball: they are found where the hair is at rest.
void testLocks()
{
    const UsdStageRefPtr stage = newStage();
    const UsdPrim world = UsdGeomXform::Define(stage, SdfPath("/World")).GetPrim();
    UsdGeomSphere::Define(stage, SdfPath("/World/Ball")).CreateRadiusAttr().Set(2.0);
    UsdGeomBasisCurves hair = UsdGeomBasisCurves::Define(stage, SdfPath("/World/Hair"));
    hair.CreateTypeAttr().Set(UsdGeomTokens->linear);
    constexpr int kCount = 3000;
    const auto pointsAt = [&](double swing) {
        VtVec3fArray points;
        // Three bundles.
        for (int i = 0; i < kCount; ++i)
            for (int k = 0; k < 4; ++k)
                points.push_back(GfVec3f(float(-1.5 + 1.5 * (i % 3) + 0.5 * std::fmod(i * 0.618034, 1.0) + swing * k / 3.0),
                                         float(3.0 - 2.0 * k), float(2.5 + 0.004 * (i % 50))));
        return points;
    };
    hair.CreatePointsAttr().Set(pointsAt(0.0), 1.0);
    hair.GetPointsAttr().Set(pointsAt(1.0), 10.0);
    hair.CreateCurveVertexCountsAttr().Set(VtIntArray(size_t(kCount), 4));
    sayStrands(world, "locks");
    say(world, "npr:strands:lockSize", SdfValueTypeNames->Float, 0.06f);
    Viewport viewport(stage, kCamera);
    viewport.setFrame(1.0);
    const Result first = viewport.render();
    const int strokes = viewport.stat("strandStrokes"), drawn = viewport.stat("strandsDrawn");
    check(viewport.stat("strands") == kCount && drawn >= 3 && drawn < 60 && strokes >= 6,
          "a prim above can ask for it: " + std::to_string(drawn) + " locks in " + std::to_string(strokes) + " strokes");
    viewport.setFrame(10.0);
    const Result last = viewport.render();
    Viewport fresh(stage, kCamera);
    fresh.setFrame(10.0);
    check(fresh.render().color == last.color && last.color != first.color, "a frame is the same whatever was drawn before it");
    viewport.setFrame(1.0);
    check(viewport.render().color == first.color, "and so is the first one again");

    say(world, "npr:strands:lockSize", SdfValueTypeNames->Float, 0.01f);
    viewport.render();
    check(viewport.stat("strandsDrawn") > 2 * drawn, "smaller locks are more: " + std::to_string(viewport.stat("strandsDrawn")));
    sayStrands(world, "flow");
    check(viewport.render().color != first.color, "the flow is another look");
    sayStrands(world, "none");
    viewport.render();
    check(viewport.stat("strandStrokes") == 0, "none has no lines");
    sayStrands(world, "locks");
    say(world, "npr:strands:lockSize", SdfValueTypeNames->Float, 0.06f);
    check(viewport.render().color == first.color, "and it comes back as it was");
}

// A picture that is red on the left and green on the right.
void writeHalves(const std::string& name)
{
    constexpr int kWidth = 16, kHeight = 4;
    std::vector<unsigned char> pixels;
    for (int i = 0; i < kWidth * kHeight; ++i)
        for (const int value : {i % kWidth < kWidth / 2 ? 255 : 0, i % kWidth < kWidth / 2 ? 0 : 255, 0})
            pixels.push_back(static_cast<unsigned char>(value));
    HioImage::StorageSpec storage;
    storage.width = kWidth;
    storage.height = kHeight;
    storage.depth = 1;
    storage.flipped = false;
    storage.format = HioFormatUNorm8Vec3srgb;
    storage.data = pixels.data();
    const HioImageSharedPtr image = HioImage::OpenForWriting(name);
    check(image && image->Write(storage), "a picture is written");
}

// The color on a wire, as the picture has it: of the pixel with the most ink there.
GfVec3f colorAt(const Result& result, double y)
{
    GfVec4f most(0.0f);
    for (int row = pixelOf(y) - 2; row <= pixelOf(y) + 2; ++row)
    {
        const float* const color = &result.color[4 * at(pixelOf(1.0), row)];
        if (color[3] > most[3])
            most = GfVec4f(color[0], color[1], color[2], color[3]);
    }
    return most[3] > 0.0f ? GfVec3f(most[0], most[1], most[2]) / most[3] : GfVec3f(-1.0f);
}
bool isAt(const Result& result, double y, const GfVec3f& color)
{
    const GfVec3f found = colorAt(result, y);
    const bool isIt = (found - color).GetLength() < 0.02f;
    if (!isIt)
        std::printf("  at %g: %g %g %g\n", y, double(found[0]), double(found[1]), double(found[2]));
    return isIt;
}

// Lines in the color of their strands: from the curves, or from their material.
void testColors()
{
    const UsdStageRefPtr stage = newStage();
    const UsdPrim world = UsdGeomXform::Define(stage, SdfPath("/World")).GetPrim();
    UsdGeomBasisCurves wires = addWires(stage, "/World/Wires");
    Viewport viewport(stage, kCamera);
    const Result plain = viewport.render();
    const GfVec3f black(0.0f), red(0.8f, 0, 0), green(0, 0.6f, 0), blue(0, 0, 1);

    UsdGeomPrimvar const shown = wires.CreateDisplayColorPrimvar(UsdGeomTokens->uniform);
    shown.Set(VtVec3fArray{red, green, blue});
    check(viewport.render().color == plain.color, "a displayColor alone changes nothing");
    // Said above the curves.
    say(world, "npr:strands:color", SdfValueTypeNames->Token, TfToken("own"));
    say(world, "npr:strands:shade", SdfValueTypeNames->Float, 1.0f);
    Result result = viewport.render();
    check(isAt(result, -2, red) && isAt(result, 0, green) && isAt(result, 2, blue), "each wire has its own color");
    say(world, "npr:strands:shade", SdfValueTypeNames->Float, 0.5f);
    result = viewport.render();
    check(isAt(result, -2, red * 0.5f) && isAt(result, 2, blue * 0.5f), "and half of its light");
    say(world, "npr:strands:shade", SdfValueTypeNames->Float, 1.0f);
    shown.Set(VtVec3fArray{green, red, blue});
    result = viewport.render();
    check(isAt(result, -2, green) && isAt(result, 0, red), "a change of the colors shows");

    // A plain surface has a color, which goes first.
    UsdShadeMaterial const plastic = UsdShadeMaterial::Define(stage, SdfPath("/World/Plastic"));
    UsdShadeShader surface = UsdShadeShader::Define(stage, SdfPath("/World/Plastic/Surface"));
    surface.CreateIdAttr(VtValue(TfToken("UsdPreviewSurface")));
    UsdShadeInput const diffuse = surface.CreateInput(TfToken("diffuseColor"), SdfValueTypeNames->Color3f);
    diffuse.Set(blue);
    plastic.CreateSurfaceOutput().ConnectToSource(surface.CreateOutput(TfToken("surface"), SdfValueTypeNames->Token));
    UsdShadeMaterialBindingAPI const binding = UsdShadeMaterialBindingAPI::Apply(wires.GetPrim());
    binding.Bind(plastic);
    result = viewport.render();
    check(isAt(result, -2, blue) && isAt(result, 0, blue), "that of a material goes first");
    diffuse.Set(red);
    check(isAt(viewport.render(), 2, red), "and a change of it shows");

    // Hair says how much light it takes away, for all strands or for each.
    UsdShadeMaterial const fiber = UsdShadeMaterial::Define(stage, SdfPath("/World/Fiber"));
    UsdShadeShader bsdf = UsdShadeShader::Define(stage, SdfPath("/World/Fiber/Bsdf"));
    bsdf.CreateIdAttr(VtValue(TfToken("ND_chiang_hair_bsdf")));
    UsdShadeInput const absorption = bsdf.CreateInput(TfToken("absorption_coefficient"), SdfValueTypeNames->Vector3f);
    absorption.Set(GfVec3f(0.0f, 0.04f, 9.0f));
    UsdShadeShader top = UsdShadeShader::Define(stage, SdfPath("/World/Fiber/Surface"));
    top.CreateIdAttr(VtValue(TfToken("ND_surface")));
    top.CreateInput(TfToken("bsdf"), SdfValueTypeNames->Token)
        .ConnectToSource(bsdf.CreateOutput(TfToken("out"), SdfValueTypeNames->Token));
    fiber.CreateSurfaceOutput(TfToken("mtlx")).ConnectToSource(top.CreateOutput(TfToken("out"), SdfValueTypeNames->Token));
    binding.Bind(fiber);
    // Nothing taken away is white, and the more the darker.
    check(isAt(viewport.render(), 0, GfVec3f(1.0f, std::exp(-5.9f * 0.2f), 0.0f)), "hair has the color that it lets through");

    UsdShadeShader reader = UsdShadeShader::Define(stage, SdfPath("/World/Fiber/Reader"));
    reader.CreateIdAttr(VtValue(TfToken("ND_geompropvalue_vector3")));
    reader.CreateInput(TfToken("geomprop"), SdfValueTypeNames->String).Set(std::string("absorption"));
    absorption.ConnectToSource(reader.CreateOutput(TfToken("out"), SdfValueTypeNames->Vector3f));
    UsdGeomPrimvarsAPI(wires)
        .CreatePrimvar(TfToken("absorption"), SdfValueTypeNames->Vector3fArray, UsdGeomTokens->uniform)
        .Set(VtVec3fArray{GfVec3f(0, 9, 9), GfVec3f(9, 0, 9), GfVec3f(9, 9, 0)});
    result = viewport.render();
    check(isAt(result, -2, GfVec3f(1, 0, 0)) && isAt(result, 0, GfVec3f(0, 1, 0)) && isAt(result, 2, GfVec3f(0, 0, 1)),
          "or each strand its own");
    Viewport fresh(stage, kCamera);
    check(fresh.render().color == result.color, "as in a viewport that starts there");

    say(world, "npr:strands:color", SdfValueTypeNames->Token, TfToken("style"));
    check(isAt(viewport.render(), 0, black) && viewport.render().color == plain.color, "and back to the color of the style");
}

// Lines in colors that a material works out of what the curves have for each strand.
void testMixedColors()
{
    const UsdStageRefPtr stage = newStage();
    const UsdPrim world = UsdGeomXform::Define(stage, SdfPath("/World")).GetPrim();
    UsdGeomBasisCurves wires = addWires(stage, "/World/Wires");
    say(world, "npr:strands:color", SdfValueTypeNames->Token, TfToken("own"));
    say(world, "npr:strands:shade", SdfValueTypeNames->Float, 1.0f);
    const GfVec3f red(1, 0, 0), green(0, 1, 0), blue(0, 0, 1), grey(0.25f);
    wires.CreateDisplayColorPrimvar(UsdGeomTokens->constant).Set(VtVec3fArray{grey});
    const UsdGeomPrimvarsAPI primvars(wires);
    primvars.CreatePrimvar(TfToken("random"), SdfValueTypeNames->FloatArray, UsdGeomTokens->uniform)
        .Set(VtFloatArray{0.0f, 0.5f, 1.0f});
    // From 0 where a wire starts to 1, for each of its points.
    primvars.CreatePrimvar(TfToken("along"), SdfValueTypeNames->FloatArray, UsdGeomTokens->varying)
        .Set(VtFloatArray{0, 1, 0, 0.5f, 1, 0, 1});

    const SdfValueTypeName number = SdfValueTypeNames->Float, color = SdfValueTypeNames->Color3f;
    const auto node = [&](const char* name, const char* id) {
        UsdShadeShader shader = UsdShadeShader::Define(stage, SdfPath("/World/Hair").AppendChild(TfToken(name)));
        shader.CreateIdAttr(VtValue(TfToken(id)));
        return shader;
    };
    const auto join = [](UsdShadeShader from, UsdShadeShader to, const char* input, const SdfValueTypeName& type,
                         const char* output = "out") {
        to.CreateInput(TfToken(input), type).ConnectToSource(from.CreateOutput(TfToken(output), type));
    };
    UsdShadeMaterial const hair = UsdShadeMaterial::Define(stage, SdfPath("/World/Hair"));
    UsdShadeShader surface = node("Surface", "ND_open_pbr_surface_surfaceshader");
    hair.CreateSurfaceOutput(TfToken("mtlx"))
        .ConnectToSource(surface.CreateOutput(TfToken("out"), SdfValueTypeNames->Token));
    UsdShadeMaterialBindingAPI::Apply(wires.GetPrim()).Bind(hair);

    UsdShadeShader random = node("Random", "ND_geompropvalue_float");
    random.CreateInput(TfToken("geomprop"), SdfValueTypeNames->String).Set(std::string("random"));
    UsdShadeShader two = node("Two", "ND_mix_color3");
    UsdShadeInput const first = two.CreateInput(TfToken("bg"), color);
    first.Set(red);
    two.CreateInput(TfToken("fg"), color).Set(blue);
    join(random, two, "mix", number);
    join(two, surface, "base_color", color);
    Viewport viewport(stage, kCamera);
    Result result = viewport.render();
    check(isAt(result, -2, red) && isAt(result, 0, GfVec3f(0.5f, 0, 0.5f)) && isAt(result, 2, blue),
          "each strand has as much of two colors as its number says");
    first.Set(green);
    check(isAt(viewport.render(), -2, green), "a change of one of them shows");
    first.Set(red);

    // Darker where its range says so, and as light as its root at the most.
    UsdShadeShader range = node("Range", "ND_range_float");
    range.CreateInput(TfToken("inlow"), number).Set(0.5f);
    range.CreateInput(TfToken("outlow"), number).Set(0.25f);
    range.CreateInput(TfToken("doclamp"), SdfValueTypeNames->Bool).Set(true);
    join(random, range, "in", number);
    UsdShadeShader darker = node("Darker", "ND_multiply_color3FA");
    join(two, darker, "in1", color);
    join(range, darker, "in2", number);
    join(darker, surface, "base_color", color);
    result = viewport.render();
    check(isAt(result, -2, red * 0.25f) && isAt(result, 2, blue), "a number made of its number makes it darker");

    // Red is green with a third of a turn, and blue is red.
    UsdShadeShader hsv = node("Hsv", "ND_rgbtohsv_color3"), split = node("Split", "ND_separate3_color3");
    UsdShadeShader turned = node("Turned", "ND_add_float"), joined = node("Joined", "ND_combine3_color3");
    UsdShadeShader rgb = node("Rgb", "ND_hsvtorgb_color3");
    join(two, hsv, "in", color);
    join(hsv, split, "in", color);
    join(split, turned, "in1", number, "outr");
    turned.CreateInput(TfToken("in2"), number).Set(1.0f / 3.0f);
    join(turned, joined, "in1", number);
    join(split, joined, "in2", number, "outg");
    join(split, joined, "in3", number, "outb");
    join(joined, rgb, "in", color);
    join(rgb, surface, "base_color", color);
    result = viewport.render();
    check(isAt(result, -2, green) && isAt(result, 0, GfVec3f(0.5f, 0.5f, 0)) && isAt(result, 2, red),
          "its hue can be turned");

    // Hair that is told its color by how much light it takes away.
    UsdShadeShader absorption = node("Absorption", "ND_chiang_hair_absorption_from_color");
    UsdShadeShader bsdf = node("Bsdf", "ND_chiang_hair_bsdf"), fiber = node("Fiber", "ND_surface");
    join(two, absorption, "color", color);
    join(absorption, bsdf, "absorption_coefficient", SdfValueTypeNames->Vector3f, "absorption");
    join(bsdf, fiber, "bsdf", SdfValueTypeNames->Token);
    UsdShadeOutput const shown = hair.GetSurfaceOutput(TfToken("mtlx"));
    shown.ConnectToSource(fiber.CreateOutput(TfToken("out"), SdfValueTypeNames->Token));
    result = viewport.render();
    check(isAt(result, -2, red) && isAt(result, 0, GfVec3f(0.5f, 0, 0.5f)), "hair has the color that its light is made from");
    shown.ConnectToSource(surface.GetOutput(TfToken("out")));

    // What changes along strands has that of the middle on a wire.
    random.GetInput(TfToken("geomprop")).Set(std::string("along"));
    join(two, surface, "base_color", color);
    result = viewport.render();
    check(isAt(result, -2, GfVec3f(0.5f, 0, 0.5f)) && isAt(result, 2, GfVec3f(0.5f, 0, 0.5f)), "or a color along them");

    // A picture on the skin has a place for each root.
    const std::string picture =
        (std::filesystem::temp_directory_path() / "usdcc_npr_strand_colors.png").generic_string();
    writeHalves(picture);
    primvars.CreatePrimvar(TfToken("skin"), SdfValueTypeNames->TexCoord2fArray, UsdGeomTokens->uniform)
        .Set(VtVec2fArray{GfVec2f(0.25f, 0.5f), GfVec2f(0.75f, 0.5f), GfVec2f(0.25f, 0.5f)});
    UsdShadeShader place = node("Place", "ND_geompropvalue_vector2");
    place.CreateInput(TfToken("geomprop"), SdfValueTypeNames->String).Set(std::string("skin"));
    UsdShadeShader image = node("Image", "ND_image_color3");
    image.CreateInput(TfToken("file"), SdfValueTypeNames->Asset).Set(SdfAssetPath(picture));
    join(place, image, "texcoord", SdfValueTypeNames->Float2);
    join(image, surface, "base_color", color);
    result = viewport.render();
    check(isAt(result, -2, red) && isAt(result, 0, green) && isAt(result, 2, red), "a texture has one for each strand");
    Viewport fresh(stage, kCamera);
    check(fresh.render().color == result.color, "as in a viewport that starts there");

    // What can't be told leaves it to the curves.
    UsdShadeShader noise = node("Noise", "ND_fractal3d_color3");
    join(noise, surface, "base_color", color);
    check(isAt(viewport.render(), 0, grey), "with a node that is not known they have their displayColor");
    random.GetInput(TfToken("geomprop")).Set(std::string("nothing"));
    join(two, surface, "base_color", color);
    check(isAt(viewport.render(), 0, grey), "and where the curves have nothing that is asked for");
}

// What the renderer says about the curves of a stage, and how long the second picture takes. Not a test:
// `strands_stage_test file <stage> <camera>`.
void tellAbout(const char* file, const char* camera)
{
    const UsdStageRefPtr stage = UsdStage::Open(file);
    if (!stage)
        return;
    Viewport viewport(stage, SdfPath(camera));
    viewport.set("npr:referenceHeight", VtValue(1080.0f));
    const auto start = std::chrono::steady_clock::now();
    viewport.render();
    const double first = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    // Once more, as after a move of the camera: what is built stays.
    viewport.set("npr:seed", VtValue(1));
    const Result again = viewport.render();
    std::printf("%d strands, %d chosen, %d strokes of them, %d strokes in all; %.2f s with reading, then %.3f s a picture\n",
                viewport.stat("strands"), viewport.stat("strandsDrawn"), viewport.stat("strandStrokes"), again.strokes,
                first, again.seconds);
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc > 3 && std::string(argv[1]) == "file")
    {
        tellAbout(argv[2], argv[3]);
        return 0;
    }
    method = argc > 2 ? argv[2] : "rounding";
    const std::map<std::string, void (*)()> cases = {
        {"wires", testWires}, {"curves", testCurves}, {"fur", testFur}, {"instances", testInstances},
        {"flow", testFlow},   {"colors", testColors}, {"mixed", testMixedColors}, {"locks", testLocks}};
    const auto found = argc > 1 ? cases.find(argv[1]) : cases.end();
    if (found == cases.end())
    {
        std::fprintf(stderr, "usage: strands_stage_test <case> [method]\n");
        return 2;
    }
    found->second();
    std::printf("%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
