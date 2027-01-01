// Fur on meshes from a stage to a picture: what says that there is some, how it is, and what changes it.
#include "viewport.h"

#include <pxr/usd/usd/relationship.h>
#include <pxr/usd/usdGeom/pointInstancer.h>
#include <pxr/usd/usdGeom/sphere.h>
#include <pxr/usd/usdGeom/xform.h>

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
                                                     {"picking", testPicking},         {"instances", testInstances}};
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
