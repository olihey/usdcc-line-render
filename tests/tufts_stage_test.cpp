// Fur on meshes from a stage to a picture: what says that there is some, how it is, and what changes it.
#include "viewport.h"

#include <pxr/usd/usd/relationship.h>
#include <pxr/usd/usdGeom/pointInstancer.h>
#include <pxr/usd/usdGeom/sphere.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/shader.h>

#include <map>

namespace {

const SdfPath kCamera("/Camera");
const GfVec3f kRed(1, 0, 0);
constexpr double kRadius = 3.0;
constexpr int kRings = 24, kSides = 48;

template <class T>
void say(const UsdPrim& prim, const char* name, const SdfValueTypeName& type, const T& value)
{
    prim.CreateAttribute(TfToken(name), type, true).Set(value);
}
void sayFur(const UsdPrim& prim, const char* how) { say(prim, "npr:fur", SdfValueTypeNames->Token, TfToken(how)); }
void sayNumber(const UsdPrim& prim, const char* name, float value)
{
    say(prim, name, SdfValueTypeNames->Float, value);
}
template <class T>
void sayPrimvar(const UsdGeomMesh& mesh, const char* name, const SdfValueTypeName& type, const TfToken& interpolation,
                const T& value)
{
    UsdGeomPrimvarsAPI(mesh).CreatePrimvar(TfToken(name), type, interpolation).Set(value);
}

// The points of a ball, ring by ring from the lowest, each ring with a point for every side.
VtVec3fArray ballPoints(double radius)
{
    VtVec3fArray points;
    for (int r = 0; r <= kRings; ++r)
        for (int s = 0; s < kSides; ++s)
        {
            // The poles are small holes, far from what the tests look at.
            const double up = M_PI * ((r + 0.02) / (kRings + 0.04) - 0.5), turn = 2.0 * M_PI * s / kSides;
            points.push_back(GfVec3f(GfVec3d(std::cos(up) * std::cos(turn), std::sin(up), -std::cos(up) * std::sin(turn)) * radius));
        }
    return points;
}
UsdGeomMesh addBall(const UsdStageRefPtr& stage, const char* path, double radius = kRadius)
{
    UsdGeomMesh mesh = UsdGeomMesh::Define(stage, SdfPath(path));
    VtIntArray counts, indices;
    for (int r = 0; r < kRings; ++r)
        for (int s = 0; s < kSides; ++s)
        {
            const int next = (s + 1) % kSides;
            counts.push_back(4);
            for (const int point : {r * kSides + s, r * kSides + next, (r + 1) * kSides + next, (r + 1) * kSides + s})
                indices.push_back(point);
        }
    mesh.CreatePointsAttr().Set(ballPoints(radius));
    mesh.CreateFaceVertexCountsAttr().Set(counts);
    mesh.CreateFaceVertexIndicesAttr().Set(indices);
    mesh.CreateSubdivisionSchemeAttr().Set(UsdGeomTokens->none);
    return mesh;
}

double xOf(int column) { return (column + 0.5 - kSize / 2) / 20.0; }
bool isInk(const Result& result, int x, int y) { return result.color[4 * at(x, y) + 3] >= 0.5f; }
// The ink between two distances from a place, and between two columns.
int inkAround(const Result& result, double from, double to, double left = -5.0, double right = 5.0, double centerX = 0.0,
              double centerY = 0.0)
{
    int count = 0;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
        {
            const double away = std::hypot(xOf(x) - centerX, xOf(y) - centerY);
            count += away >= from && away < to && xOf(x) > left && xOf(x) < right && isInk(result, x, y);
        }
    return count;
}
int ink(const Result& result) { return inkAround(result, 0.0, 100.0); }
std::string both(int a, int b) { return std::to_string(a) + " and " + std::to_string(b); }

// What says that there is fur, and how it is, goes for the prims below, and what they say goes before that.
void testInheritance()
{
    const UsdStageRefPtr stage = newStage();
    const UsdPrim world = UsdGeomXform::Define(stage, SdfPath("/World")).GetPrim();
    const UsdPrim ball = addBall(stage, "/World/Ball").GetPrim();
    Viewport viewport(stage, kCamera);
    const Result bare = viewport.render();
    check(viewport.stat("tufts") == 0 && viewport.stat("tuftStrokes") == 0 && bare.strokes > 0, "no fur unless it is asked for");

    sayFur(world, "tufts");
    sayNumber(world, "npr:fur:length", 0.6f);
    const Result furred = viewport.render();
    const int usual = viewport.stat("tuftStrokes");
    check(usual > 100 && inkAround(furred, 3.1, 3.7) > 100 && inkAround(furred, 3.9, 100.0) == 0,
          "tufts stand out over the outline: " + both(usual, inkAround(furred, 3.1, 3.7)));
    // Those of surfaces alone, as with strands.
    check(furred.strokes == 0, "and the skin has no lines of its own");
    sayFur(ball, "none");
    const Result again = viewport.render();
    check(viewport.stat("tuftStrokes") == 0 && ink(again) == ink(bare), "none if the prim itself says so");
    ball.GetAttribute(TfToken("npr:fur")).Clear();

    say(world, "npr:fur:skin", SdfValueTypeNames->Bool, true);
    const Result skin = viewport.render();
    check(viewport.stat("tuftStrokes") == usual && skin.strokes == bare.strokes, "the skin keeps its lines if that is asked for");
    world.GetAttribute(TfToken("npr:fur:skin")).Clear();

    sayNumber(world, "npr:fur:shadow", 0.0f);
    const Result rim = viewport.render();
    check(viewport.stat("tuftStrokes") < usual && inkAround(rim, 0.0, 1.5) == 0 && inkAround(furred, 0.0, 1.5) > 0,
          "without the shadow there is the rim alone: " + both(viewport.stat("tuftStrokes"), usual));
    world.GetAttribute(TfToken("npr:fur:shadow")).Clear();

    sayNumber(world, "npr:fur:spacing", 12.0f);
    viewport.render();
    const int apart = viewport.stat("tuftStrokes");
    check(apart < usual * 2 / 5 && apart > usual / 8, "fewer with more space between them: " + std::to_string(apart));
    sayNumber(ball, "npr:fur:spacing", 6.0f);
    viewport.render();
    check(viewport.stat("tuftStrokes") == usual, "and what the prim itself says goes before that");
    world.GetAttribute(TfToken("npr:fur:spacing")).Clear();
    ball.GetAttribute(TfToken("npr:fur:spacing")).Clear();

    sayNumber(ball, "npr:fur:length", 1.2f);
    const Result longer = viewport.render();
    check(inkAround(longer, 3.4, 5.0) > 2 * inkAround(furred, 3.4, 5.0) && inkAround(longer, 3.75, 5.0) > 0 &&
              inkAround(furred, 3.75, 5.0) == 0,
          "longer: " + both(inkAround(furred, 3.4, 5.0), inkAround(longer, 3.4, 5.0)));
    ball.GetAttribute(TfToken("npr:fur:length")).Clear();
    sayNumber(world, "npr:fur:lift", 0.0f);
    const Result flat = viewport.render();
    check(inkAround(flat, 3.25, 5.0) < inkAround(furred, 3.25, 5.0) / 2,
          "flatter: " + both(inkAround(flat, 3.25, 5.0), inkAround(furred, 3.25, 5.0)));
    world.GetAttribute(TfToken("npr:fur:lift")).Clear();

    // The way it is combed: it hangs over on the side where it goes.
    const auto right = [](const Result& result) { return inkAround(result, 3.15, 5.0, 2.0, 5.0); };
    const auto left = [](const Result& result) { return inkAround(result, 3.15, 5.0, -5.0, -2.0); };
    say(world, "npr:fur:direction", SdfValueTypeNames->Vector3f, GfVec3f(1, 0, 0));
    const Result combed = viewport.render();
    check(right(combed) > left(combed), "combed to the right: " + both(left(combed), right(combed)));
    say(world, "npr:fur:direction", SdfValueTypeNames->Vector3f, GfVec3f(-1, 0, 0));
    const Result back = viewport.render();
    check(right(back) < left(back), "and to the left: " + both(left(back), right(back)));
    world.GetAttribute(TfToken("npr:fur:direction")).Clear();

    // The pen of a prim above.
    const UsdPrim pen = stage->DefinePrim(SdfPath("/Pen"), TfToken("LineStyle"));
    say(pen, "npr:color", SdfValueTypeNames->Color3f, kRed);
    say(pen, "npr:width", SdfValueTypeNames->Float, 3.0f);
    world.CreateRelationship(TfToken("npr:fur:style"), true).SetTargets({SdfPath("/Pen")});
    say(world, "npr:fur:skin", SdfValueTypeNames->Bool, true);
    const Result red = viewport.render();
    int reds = 0, others = 0;
    for (size_t i = 0; i < red.primId.size(); ++i)
        if (red.color[4 * i + 3] >= 0.9f)
            ++(red.color[4 * i] > 0.5f ? reds : others);
    check(viewport.stat("tuftStrokes") == usual && reds > 200 && others > 0,
          "tufts have their own pen, and the lines of the skin do not: " + both(reds, others));
}

// A mesh may say for each of its points how long its fur is, where it goes and how it stands.
void testPrimvars()
{
    const UsdStageRefPtr stage = newStage();
    UsdGeomMesh ball = addBall(stage, "/Ball");
    sayFur(ball.GetPrim(), "tufts");
    sayNumber(ball.GetPrim(), "npr:fur:length", 0.6f);
    Viewport viewport(stage, kCamera);
    viewport.render();
    const int usual = viewport.stat("tuftStrokes");

    const VtVec3fArray points = ballPoints(kRadius);
    VtIntArray indices;
    ball.GetFaceVertexIndicesAttr().Get(&indices);
    const auto length = [&](size_t point) { return points.cdata()[point][0] > 0.2f ? 0.6f : 0.0f; };
    const auto remove = [&](const char* name) { UsdGeomPrimvarsAPI(ball).RemovePrimvar(TfToken(name)); };

    std::map<std::string, VtFloatArray> values;
    for (size_t p = 0; p < points.size(); ++p)
        values["vertex"].push_back(length(p));
    values["varying"] = values["vertex"];
    for (const int point : indices)
        values["faceVarying"].push_back(length(size_t(point)));
    for (size_t corner = 0; corner < indices.size(); corner += 4)
        values["uniform"].push_back(length(size_t(indices.cdata()[corner])));
    for (const auto& [interpolation, each] : values)
    {
        sayPrimvar(ball, "npr:fur:length", SdfValueTypeNames->FloatArray, TfToken(interpolation), each);
        const Result half = viewport.render();
        check(viewport.stat("tuftStrokes") > usual / 4 && viewport.stat("tuftStrokes") < usual * 3 / 4 &&
                  inkAround(half, 0.0, 5.0, 0.6) > 100 && inkAround(half, 0.0, 5.0, -5.0, -0.4) == 0,
              "bare skin where the length is 0, " + interpolation + ": " + std::to_string(viewport.stat("tuftStrokes")));
        remove("npr:fur:length");
    }
    VtDoubleArray doubles;
    for (size_t p = 0; p < points.size(); ++p)
        doubles.push_back(length(p));
    sayPrimvar(ball, "npr:fur:length", SdfValueTypeNames->DoubleArray, UsdGeomTokens->vertex, doubles);
    const Result precise = viewport.render();
    check(inkAround(precise, 0.0, 5.0, 0.6) > 100 && inkAround(precise, 0.0, 5.0, -5.0, -0.4) == 0, "in doubles as well");
    remove("npr:fur:length");
    sayPrimvar(ball, "npr:fur:length", SdfValueTypeNames->Float, UsdGeomTokens->constant, 0.0f);
    viewport.render();
    check(viewport.stat("tuftStrokes") == 0, "one number for all of it");
    remove("npr:fur:length");
    viewport.render();
    check(viewport.stat("tuftStrokes") == usual, "and without it the attribute goes again");

    // To the right on its upper half, and to the left on its lower one.
    VtVec3fArray ways;
    VtFloatArray lifts;
    for (const GfVec3f& p : points)
    {
        ways.push_back(GfVec3f(p[1] > 0.0f ? 1.0f : -1.0f, 0, 0));
        lifts.push_back(p[0] > 0.0f ? 1.0f : 0.0f);
    }
    sayPrimvar(ball, "npr:fur:direction", SdfValueTypeNames->Vector3fArray, UsdGeomTokens->vertex, ways);
    const Result combed = viewport.render();
    int count[2][2] = {};
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
            if (std::hypot(xOf(x), xOf(y)) > 3.15 && std::abs(xOf(x)) > 1.0 && std::abs(xOf(y)) > 1.0 && isInk(combed, x, y))
                ++count[xOf(y) > 0.0][xOf(x) > 0.0];
    check(count[1][1] > count[1][0] && count[0][0] > count[0][1],
          "a way for each point: " + both(count[1][0], count[1][1]) + ", below " + both(count[0][0], count[0][1]));
    remove("npr:fur:direction");

    sayPrimvar(ball, "npr:fur:lift", SdfValueTypeNames->FloatArray, UsdGeomTokens->vertex, lifts);
    const Result stands = viewport.render();
    check(inkAround(stands, 3.3, 5.0, 1.0, 5.0) > 2 * inkAround(stands, 3.3, 5.0, -5.0, -1.0),
          "and how it stands: " + both(inkAround(stands, 3.3, 5.0, -5.0, -1.0), inkAround(stands, 3.3, 5.0, 1.0, 5.0)));
}

// Surfaces that get their triangles here.
void testShapes()
{
    const UsdStageRefPtr stage = newStage();
    const UsdPrim world = UsdGeomXform::Define(stage, SdfPath("/World")).GetPrim();
    sayFur(world, "tufts");
    sayNumber(world, "npr:fur:length", 0.6f);
    UsdGeomMesh ball = addBall(stage, "/World/Ball");
    Viewport viewport(stage, kCamera);
    viewport.render();
    const int polygons = viewport.stat("tuftStrokes");
    ball.GetSubdivisionSchemeAttr().Set(UsdGeomTokens->catmullClark);
    const Result smooth = viewport.render();
    const int subdivided = viewport.stat("tuftStrokes");
    check(std::abs(subdivided - polygons) < polygons / 10 && inkAround(smooth, 3.1, 3.7) > 100,
          "as many on a subdivision surface: " + both(polygons, subdivided));
    // Its values are refined with it.
    VtFloatArray lengths;
    for (const GfVec3f& p : ballPoints(kRadius))
        lengths.push_back(p[0] > 0.2f ? 0.6f : 0.0f);
    sayPrimvar(ball, "npr:fur:length", SdfValueTypeNames->FloatArray, UsdGeomTokens->vertex, lengths);
    const Result half = viewport.render();
    check(inkAround(half, 0.0, 5.0, 0.6) > 100 && inkAround(half, 0.0, 5.0, -5.0, -0.4) == 0, "with the values of its points");

    stage->RemovePrim(SdfPath("/World/Ball"));
    UsdGeomSphere::Define(stage, SdfPath("/World/Sphere")).CreateRadiusAttr().Set(kRadius);
    const Result round = viewport.render();
    check(std::abs(viewport.stat("tuftStrokes") - polygons) < polygons / 5 && inkAround(round, 3.1, 3.7) > 100,
          "and on a sphere: " + both(polygons, viewport.stat("tuftStrokes")));
}

// What changes while the stage is open.
void testEdits()
{
    const UsdStageRefPtr stage = newStage();
    UsdGeomMesh ball = addBall(stage, "/Ball", 2.0);
    Viewport viewport(stage, kCamera);
    viewport.render();
    sayFur(ball.GetPrim(), "tufts");
    sayNumber(ball.GetPrim(), "npr:fur:length", 0.4f);
    const Result first = viewport.render();
    const int usual = viewport.stat("tuftStrokes");
    check(usual > 50, "fur on a mesh that had none: " + std::to_string(usual));

    UsdGeomXformCommonAPI(ball).SetTranslate(GfVec3d(1, 0, 0));
    const Result moved = viewport.render();
    check(inkAround(moved, 2.5, 100.0, -5, 5, 1.0) == 0 && inkAround(moved, 1.9, 2.5, -5, 5, 1.0) > 50, "it moves with the mesh");
    UsdGeomXformCommonAPI(ball).SetTranslate(GfVec3d(0, 0, 0));
    check(ink(viewport.render()) == ink(first), "and back");

    // The same faces, and other points.
    ball.GetPointsAttr().Set(ballPoints(3.0));
    const Result larger = viewport.render();
    check(inkAround(larger, 2.95, 3.5) > 100 && inkAround(larger, 3.6, 100.0) == 0 && viewport.stat("tuftStrokes") > usual,
          "with its points: " + both(usual, viewport.stat("tuftStrokes")));
    ball.GetPointsAttr().Set(ballPoints(2.0));
    check(ink(viewport.render()) == ink(first), "and back again");

    UsdGeomImageable(ball).MakeInvisible();
    check(ink(viewport.render()) == 0 && viewport.stat("tufts") == 0, "none when it is invisible");
    UsdGeomImageable(ball).MakeVisible();
    check(ink(viewport.render()) == ink(first), "and back when it is not");

    // Something before it hides it.
    const UsdGeomMesh panel = addPanel(stage, "/Panel", 4.0f, 5.0f);
    viewport.render();
    check(viewport.stat("tuftStrokes") == 0, "what is before it hides it");
    stage->RemovePrim(panel.GetPath());
    viewport.render();
    check(viewport.stat("tuftStrokes") == usual, "until that is gone");

    // What cannot be meant changes nothing.
    sayNumber(ball.GetPrim(), "npr:fur:lift", std::nanf(""));
    say(ball.GetPrim(), "npr:fur:direction", SdfValueTypeNames->Vector3f, GfVec3f(0.0f));
    check(ink(viewport.render()) == ink(first), "a number that is none counts for nothing");

    sayFur(ball.GetPrim(), "none");
    viewport.render();
    check(viewport.stat("tuftStrokes") == 0, "and none when it is taken away");
}

// A tuft says which prim and which of its faces it is on.
void testPicking()
{
    const UsdStageRefPtr stage = newStage();
    UsdGeomMesh ball = addBall(stage, "/Ball");
    sayFur(ball.GetPrim(), "tufts");
    sayNumber(ball.GetPrim(), "npr:fur:length", 0.6f);
    Viewport viewport(stage, kCamera);
    const Result result = viewport.render();
    int wrong = 0, seen = 0, pickX = -1, pickY = -1;
    const VtVec3fArray points = ballPoints(kRadius);
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
        {
            if (result.primId[at(x, y)] < 0)
                continue;
            ++seen;
            const int face = result.elementId[at(x, y)];
            if (face < 0 || face >= kRings * kSides)
            {
                ++wrong;
                continue;
            }
            // The face is where the tuft starts, which is no further than it is long.
            const GfVec3f& p = points.cdata()[face];
            wrong += std::hypot(p[0] - xOf(x), p[1] - xOf(y)) > 1.5;
            if (std::hypot(xOf(x), xOf(y)) > 3.2 && isInk(result, x, y))
                pickX = x, pickY = y;
        }
    check(seen > 300 && wrong == 0, "each has the number of its face: " + both(seen, wrong));
    int instance = -1;
    // Hydra picks with a graphics device only.
    check(pickX >= 0 && (!engineParameters().gpuEnabled || viewport.pick(pickX, pickY, &instance) == SdfPath("/Ball")),
          "and its prim is picked beyond the outline of its skin");
}

// The instances of a point instancer each have their fur.
void testInstances()
{
    const UsdStageRefPtr stage = newStage();
    UsdGeomPointInstancer instancer = UsdGeomPointInstancer::Define(stage, SdfPath("/Instancer"));
    addBall(stage, "/Instancer/Ball", 1.5);
    instancer.CreatePrototypesRel().SetTargets({SdfPath("/Instancer/Ball")});
    instancer.CreateProtoIndicesAttr().Set(VtIntArray{0, 0});
    instancer.CreatePositionsAttr().Set(VtVec3fArray{GfVec3f(-2.2f, 0, 0), GfVec3f(2.2f, 0, 0)});
    instancer.CreateScalesAttr().Set(VtVec3fArray{GfVec3f(0.6f), GfVec3f(1.0f)});
    sayFur(instancer.GetPrim(), "tufts");
    sayNumber(instancer.GetPrim(), "npr:fur:length", 0.4f);
    Viewport viewport(stage, kCamera);
    const Result result = viewport.render();
    const int small = inkAround(result, 0.85, 1.25, -5, 0, -2.2), large = inkAround(result, 1.45, 2.0, 0, 5, 2.2);
    check(small > 30 && large > 60 && inkAround(result, 1.3, 2.0, -5, 0, -2.2) == 0,
          "fur around both, as large as they are: " + both(small, large));
    int counts[2] = {}, wrong = 0;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
            if (result.primId[at(x, y)] >= 0)
            {
                const int instance = result.instanceId[at(x, y)];
                if (instance != int(xOf(x) > 0.0))
                    ++wrong;
                else
                    ++counts[instance];
            }
    check(wrong == 0 && counts[0] > 30 && counts[1] > counts[0], "each with its number: " + both(counts[0], counts[1]));
}

// Fur as paint: strokes of a brush all over a skin, in the color of its material.
void testPaint()
{
    const UsdStageRefPtr stage = newStage();
    const UsdPrim world = UsdGeomXform::Define(stage, SdfPath("/World")).GetPrim();
    const UsdPrim ball = addBall(stage, "/World/Ball").GetPrim();
    const UsdShadeMaterial coat = UsdShadeMaterial::Define(stage, SdfPath("/Coat"));
    UsdShadeShader surface = UsdShadeShader::Define(stage, SdfPath("/Coat/Surface"));
    surface.CreateIdAttr(VtValue(TfToken("UsdPreviewSurface")));
    surface.CreateInput(TfToken("diffuseColor"), SdfValueTypeNames->Color3f).Set(GfVec3f(0.8f, 0.1f, 0.05f));
    coat.CreateSurfaceOutput().ConnectToSource(surface.ConnectableAPI(), TfToken("surface"));
    UsdShadeMaterialBindingAPI::Apply(ball).Bind(coat);
    Viewport viewport(stage, kCamera);
    const Result bare = viewport.render();

    // The pixels of the ball that are not near its rim, and those of them with paint that is mostly of one color.
    const auto inside = [](int x, int y) { return std::hypot(xOf(x), xOf(y)) < 2.5; };
    const auto painted = [&](const Result& result, int channel) {
        int count = 0;
        for (int y = 0; y < kSize; ++y)
            for (int x = 0; x < kSize; ++x)
            {
                const float* const color = &result.color[4 * at(x, y)];
                count += inside(x, y) && color[3] >= 0.9f && color[channel] > color[(channel + 1) % 3] &&
                         color[channel] > color[(channel + 2) % 3];
            }
        return count;
    };
    int all = 0;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
            all += inside(x, y);

    sayFur(world, "paint");
    sayNumber(world, "npr:fur:length", 0.6f);
    const Result fur = viewport.render();
    const int usual = viewport.stat("tuftStrokes");
    check(usual > 100 && painted(fur, 0) > all * 85 / 100 && painted(bare, 0) == 0,
          "strokes all over the skin, in the color of its material: " + both(usual, painted(fur, 0)) + " of " +
              std::to_string(all) + " pixels");
    check(fur.strokes == 0, "and the skin has no lines of its own");
    say(world, "npr:fur:skin", SdfValueTypeNames->Bool, true);
    const Result skin = viewport.render();
    check(viewport.stat("tuftStrokes") == usual && skin.strokes == bare.strokes && painted(skin, 0) > all * 85 / 100,
          "the skin keeps its lines if that is asked for");
    world.GetAttribute(TfToken("npr:fur:skin")).Clear();

    // How many strokes there are, and how wide they are.
    sayNumber(world, "npr:fur:cover", 5.0f);
    viewport.render();
    const int more = viewport.stat("tuftStrokes");
    check(more > usual * 16 / 10 && more < usual * 24 / 10, "twice the cover is twice as many: " + both(usual, more));
    sayNumber(ball, "npr:fur:cover", 2.5f);
    viewport.render();
    check(viewport.stat("tuftStrokes") == usual, "and what the prim itself says goes before that");
    world.GetAttribute(TfToken("npr:fur:cover")).Clear();
    ball.GetAttribute(TfToken("npr:fur:cover")).Clear();
    sayNumber(world, "npr:fur:width", 0.84f);
    viewport.render();
    const int fewer = viewport.stat("tuftStrokes");
    check(fewer > usual * 4 / 10 && fewer < usual * 65 / 100, "wider ones are fewer: " + both(usual, fewer));
    world.GetAttribute(TfToken("npr:fur:width")).Clear();
    // Long fur is a few leaves, and more locks if they are to be no wider than half a unit.
    sayNumber(world, "npr:fur:length", 3.0f);
    viewport.render();
    const int leaves = viewport.stat("tuftStrokes");
    sayNumber(world, "npr:fur:widest", 0.5f);
    viewport.render();
    check(leaves > 0 && viewport.stat("tuftStrokes") > 2 * leaves, "long fur that is no wider than it may be: " +
                                                                        both(leaves, viewport.stat("tuftStrokes")));
    world.GetAttribute(TfToken("npr:fur:widest")).Clear();
    sayNumber(world, "npr:fur:length", 0.6f);

    // What cannot be meant changes nothing.
    sayNumber(world, "npr:fur:cover", std::nanf(""));
    sayNumber(world, "npr:fur:width", std::nanf(""));
    viewport.render();
    check(viewport.stat("tuftStrokes") == usual, "a number that is none counts for nothing");
    world.GetAttribute(TfToken("npr:fur:cover")).Clear();
    world.GetAttribute(TfToken("npr:fur:width")).Clear();

    // The brush of a style has its own color.
    const UsdPrim brush = stage->DefinePrim(SdfPath("/Brush"), TfToken("LineStyle"));
    say(brush, "npr:color", SdfValueTypeNames->Color3f, GfVec3f(0.05f, 0.1f, 0.8f));
    world.CreateRelationship(TfToken("npr:fur:style"), true).SetTargets({SdfPath("/Brush")});
    const Result blue = viewport.render();
    check(viewport.stat("tuftStrokes") == usual && painted(blue, 2) > all * 85 / 100 && painted(blue, 0) == 0,
          "the color of its style in place of the material's: " + std::to_string(painted(blue, 2)));
    world.GetRelationship(TfToken("npr:fur:style")).ClearTargets(true);

    // How much one stroke differs from the next: how far the green of the pixels is from its mean, for their red.
    const auto spread = [&](const Result& result) {
        double sum = 0.0, squares = 0.0;
        int count = 0;
        for (int y = 0; y < kSize; ++y)
            for (int x = 0; x < kSize; ++x)
                if (const float* const color = &result.color[4 * at(x, y)]; inside(x, y) && color[3] >= 0.9f && color[0] > 0.05f)
                {
                    const double share = double(color[1]) / double(color[0]);
                    sum += share;
                    squares += share * share;
                    ++count;
                }
        return count > 0 ? std::sqrt(std::max(squares / count - sum * sum / count / count, 0.0)) : 0.0;
    };
    const double some = spread(viewport.render());
    sayNumber(world, "npr:fur:variety", 0.0f);
    const double none = spread(viewport.render());
    sayNumber(world, "npr:fur:variety", 2.0f);
    const double much = spread(viewport.render());
    check(viewport.stat("tuftStrokes") == usual && none < 0.9 * some && much > 1.2 * some,
          "as much variety as asked: " + std::to_string(none) + ", " + std::to_string(some) + " and " + std::to_string(much));
    world.GetAttribute(TfToken("npr:fur:variety")).Clear();

    // A knob before the ball, on the side of the light: its shadow on the fur, and the strokes that lie over it.
    const UsdGeomMesh knob = addBall(stage, "/World/Knob", 0.5);
    knob.AddTranslateOp().Set(GfVec3d(-0.8, 0.0, 3.6));
    sayFur(knob.GetPrim(), "none");
    // How light the fur is where the knob is not, and how many pixels of the knob have paint.
    const auto light = [&](const Result& result) {
        double sum = 0.0;
        for (int y = 0; y < kSize; ++y)
            for (int x = 0; x < kSize; ++x)
                if (const float* const color = &result.color[4 * at(x, y)];
                    inside(x, y) && std::hypot(xOf(x) + 0.8, xOf(y)) > 0.7 && color[3] >= 0.9f)
                    sum += double(color[0]);
        return sum;
    };
    const auto onKnob = [&](const Result& result) {
        int count = 0;
        for (int y = 0; y < kSize; ++y)
            for (int x = 0; x < kSize; ++x)
                count += std::hypot(xOf(x) + 0.8, xOf(y)) < 0.4 && result.color[4 * at(x, y) + 3] >= 0.9f &&
                         result.color[4 * at(x, y)] > 2.0f * result.color[4 * at(x, y) + 1];
        return count;
    };
    const Result knobbed = viewport.render();
    sayNumber(world, "npr:fur:shade", 0.0f);
    const Result unshaded = viewport.render();
    check(light(unshaded) > 1.002 * light(knobbed),
          "no shadow on the fur if that is asked for: " + std::to_string(light(knobbed)) + " and " + std::to_string(light(unshaded)));
    world.GetAttribute(TfToken("npr:fur:shade")).Clear();
    sayNumber(world, "npr:fur:shade:soft", 0.0f);
    const Result hard = viewport.render();
    sayNumber(world, "npr:fur:shade:soft", 6.0f);
    const Result soft = viewport.render();
    int changed = 0;
    for (size_t i = 0; i < hard.color.size(); ++i)
        changed += std::abs(hard.color[i] - soft.color[i]) > 0.02f;
    check(changed > 20 && viewport.stat("tuftStrokes") > 0, "a softer border of that shadow: " + std::to_string(changed) + " numbers differ");
    world.GetAttribute(TfToken("npr:fur:shade:soft")).Clear();
    // Wide strokes, which reach far over it.
    sayNumber(world, "npr:fur:width", 1.2f);
    sayNumber(world, "npr:fur:overlap", 1.0f);
    const int over = onKnob(viewport.render());
    sayNumber(world, "npr:fur:overlap", 0.0f);
    const int off = onKnob(viewport.render());
    check(over > 2 * off + 10, "no stroke lies over the knob if none may: " + both(over, off) + " pixels of it with paint");
    world.GetAttribute(TfToken("npr:fur:overlap")).Clear();
    world.GetAttribute(TfToken("npr:fur:width")).Clear();
    stage->RemovePrim(SdfPath("/World/Knob"));

    sayFur(world, "tufts");
    const Result tufts = viewport.render();
    check(viewport.stat("tuftStrokes") > 0 && painted(tufts, 0) == 0, "and tufts again, which are lines");
}

// What the renderer says about the fur of a stage, and how long the second picture takes. Not a test:
// `tufts_stage_test file <stage> <camera>`.
void tellAbout(const char* file, const char* camera)
{
    const UsdStageRefPtr stage = UsdStage::Open(file);
    if (!stage)
        return;
    Viewport viewport(stage, SdfPath(camera));
    viewport.set("npr:referenceHeight", VtValue(1080.0f));
    const Result first = viewport.render();
    // Once more, as after a move of the camera: what is built stays.
    viewport.set("npr:seed", VtValue(1));
    const Result again = viewport.render();
    std::printf("%d tufts, %d strokes of them, %d strokes in all; %.3f s, then %.3f s a picture\n", viewport.stat("tufts"),
                viewport.stat("tuftStrokes"), again.strokes, first.seconds, again.seconds);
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
    const std::map<std::string, void (*)()> cases = {{"inheritance", testInheritance}, {"primvars", testPrimvars},
                                                     {"shapes", testShapes},           {"edits", testEdits},
                                                     {"picking", testPicking},         {"instances", testInstances},
                                                     {"paint", testPaint}};
    const auto found = argc > 1 ? cases.find(argv[1]) : cases.end();
    if (found == cases.end())
    {
        std::fprintf(stderr, "usage: tufts_stage_test <case> [method]\n");
        return 2;
    }
    found->second();
    std::printf("%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
