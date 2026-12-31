// Marks on surfaces, from a stage to a picture: who has them, and what changes them.
#include "viewport.h"

#include <pxr/base/tf/diagnosticMgr.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usd/relationship.h>
#include <pxr/usd/usdGeom/pointInstancer.h>
#include <pxr/usd/usdGeom/sphere.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdRender/settings.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/shader.h>

#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <utility>

namespace {

const SdfPath kCamera("/Camera");
const GfVec3f kRed(1, 0, 0), kGreen(0, 1, 0), kBlue(0, 0, 1);

template <class T>
void say(const UsdPrim& prim, const char* name, const SdfValueTypeName& type, const T& value)
{
    prim.CreateAttribute(TfToken(name), type, true).Set(value);
}
void sayMarks(const UsdPrim& prim, const char* marks)
{
    say(prim, "npr:marks", SdfValueTypeNames->Token, TfToken(marks));
}

// The errors and warnings that are given while it exists.
class Said : public TfDiagnosticMgr::Delegate
{
public:
    Said() { TfDiagnosticMgr::GetInstance().AddDelegate(this); }
    ~Said() override { TfDiagnosticMgr::GetInstance().RemoveDelegate(this); }
    void IssueError(const TfError& error) override { _add(error.GetCommentary()); }
    void IssueFatalError(const TfCallContext&, const std::string&) override {}
    void IssueStatus(const TfStatus&) override {}
    void IssueWarning(const TfWarning& warning) override { _add(warning.GetCommentary()); }
    std::string take()
    {
        const std::lock_guard<std::mutex> lock(_mutex);
        return std::exchange(_all, std::string());
    }

private:
    void _add(const std::string& text)
    {
        const std::lock_guard<std::mutex> lock(_mutex);
        _all += text + "\n";
    }

    std::mutex _mutex;
    std::string _all;
};

UsdPrim addPen(const UsdStageRefPtr& stage, const char* path, const GfVec3f& color)
{
    const UsdPrim pen = stage->DefinePrim(SdfPath(path), TfToken("LineStyle"));
    say(pen, "npr:color", SdfValueTypeNames->Color3f, color);
    return pen;
}

void setPen(const UsdPrim& prim, const char* path)
{
    prim.CreateRelationship(TfToken("npr:marks:style"), true).SetTargets({SdfPath(path)});
}

// How many pixels are ink from one column to before another, of one color if that is given. The outlines of the panels
// here are outside of that.
int inkIn(const Result& result, int from, int to, const std::optional<GfVec3f>& color = std::nullopt)
{
    int count = 0;
    for (int y = 85; y < 115; ++y)
        for (int x = from; x < to; ++x)
        {
            const size_t i = 4 * at(x, y);
            const float alpha = result.color[i + 3];
            if (alpha < 0.5f)
                continue;
            const GfVec3f own = GfVec3f(result.color[i], result.color[i + 1], result.color[i + 2]) / alpha;
            count += !color || GfIsClose(own, *color, 0.05);
        }
    return count;
}

size_t changedIn(const Result& a, const Result& b)
{
    size_t count = 0;
    for (size_t i = 0; i < a.color.size(); ++i)
        count += std::abs(a.color[i] - b.color[i]) > 0.05f;
    return count;
}

// All that faces the camera is dark, so its marks are wide.
void darken(Viewport* viewport) { viewport->set("npr:marks:light", VtValue(std::string("1 0 -1"))); }

// Three panels side by side, 60 pixels wide each and their middles at the columns 30, 100 and 170.
constexpr double kApart = 3.5;
UsdPrim addPart(const UsdStageRefPtr& stage, const char* path, double x)
{
    const UsdGeomMesh panel = addPanel(stage, path, 1.5f, 0.0f);
    UsdGeomXformCommonAPI(panel).SetTranslate(GfVec3d(x, 0, 0));
    return panel.GetPrim();
}

void testInheritance()
{
    const UsdStageRefPtr stage = newStage();
    UsdPrim world = UsdGeomXform::Define(stage, SdfPath("/World")).GetPrim();
    UsdPrim group = UsdGeomXform::Define(stage, SdfPath("/World/Group")).GetPrim();
    addPart(stage, "/World/Left", -kApart);
    UsdPrim middle = addPart(stage, "/World/Group/Middle", 0.0);
    addPart(stage, "/World/Group/Right", kApart);
    Said said;
    Viewport viewport(stage, kCamera);
    darken(&viewport);
    const Result none = viewport.render();
    check(viewport.stat("surfaceMarks") == 0 && inkIn(none, 75, 95) == 0, "no marks without being asked for");

    const auto left = [](const Result& r, auto... color) { return inkIn(r, 5, 25, color...); };
    const auto inMiddle = [](const Result& r, auto... color) { return inkIn(r, 75, 95, color...); };
    const auto right = [](const Result& r, auto... color) { return inkIn(r, 145, 165, color...); };
    sayMarks(world, "engraving");
    const Result all = viewport.render();
    check(viewport.stat("surfaceMarks") > 10 && left(all) > 50 && inMiddle(all) > 50 && right(all) > 50,
          "what a parent says goes for all below it: " + std::to_string(left(all)));
    sayMarks(middle, "none");
    Result result = viewport.render();
    check(left(result) == left(all) && inMiddle(result) == 0 && right(result) == right(all), "but for one that says none");
    sayMarks(group, "none");
    sayMarks(middle, "engraving");
    result = viewport.render();
    check(left(result) > 50 && inMiddle(result) > 50 && right(result) == 0, "and one below that says otherwise again");
    middle.GetAttribute(TfToken("npr:marks")).Block();
    check(inMiddle(viewport.render()) == 0, "one without a value takes what is above it");
    group.RemoveProperty(TfToken("npr:marks"));
    middle.RemoveProperty(TfToken("npr:marks"));

    addPen(stage, "/Styles/Red", kRed);
    const UsdPrim blue = addPen(stage, "/Styles/Blue", kBlue);
    setPen(world, "/Styles/Red");
    setPen(group, "/Styles/Blue");
    result = viewport.render();
    check(left(result, kRed) > 50 && right(result, kBlue) > 50 && inMiddle(result, kRed) == 0, "each has the nearest pen");
    say(blue, "npr:color", SdfValueTypeNames->Color3f, kGreen);
    check(right(viewport.render(), kGreen) > 50, "which can be edited");
    say(blue, "npr:show", SdfValueTypeNames->Bool, false);
    result = viewport.render();
    check(left(result, kRed) > 50 && right(result) == 0, "one that does not show draws nothing");
    const std::string text = said.take();
    check(text.empty(), "nothing was said: " + text);

    // The prims that were there keep their old picture without marks.
    world.RemoveProperty(TfToken("npr:marks"));
    result = viewport.render();
    check(result.color == none.color && result.primId == none.primId, "without marks the picture is the first one again");
}

void testEdits()
{
    const UsdStageRefPtr stage = newStage();
    const UsdGeomXform world = UsdGeomXform::Define(stage, SdfPath("/World"));
    UsdGeomSphere ball = UsdGeomSphere::Define(stage, SdfPath("/World/Ball"));
    ball.CreateRadiusAttr().Set(3.0);
    addPanel(stage, "/World/Panel", 4.8f, -3.0f);
    const UsdPrim prim = world.GetPrim();
    sayMarks(prim, "engraving");
    UsdPrim settings = UsdRenderSettings::Define(stage, SdfPath("/Render/Settings")).GetPrim();
    Said said;
    Viewport viewport(stage, kCamera);
    viewport.activate("/Render/Settings");
    viewport.render();
    check(viewport.stat("surfaceMarks") > 20, "a sphere has marks as a mesh does");
    const auto changes = [&](const UsdPrim& on, const char* name, const SdfValueTypeName& type, const auto& value) {
        const Result before = viewport.render();
        say(on, name, type, value);
        const Result after = viewport.render();
        check(changedIn(before, after) > 200, std::string(name) + " changes it: " + std::to_string(changedIn(before, after)));
    };
    changes(prim, "npr:marks:spacing", SdfValueTypeNames->Float, 6.0f);
    changes(prim, "npr:marks:pattern", SdfValueTypeNames->Token, TfToken("crossed"));
    changes(prim, "npr:marks:axis", SdfValueTypeNames->Vector3f, GfVec3f(1, 0.2f, 0));
    changes(prim, "npr:marks:tone", SdfValueTypeNames->Token, TfToken("light"));
    changes(prim, "npr:marks", SdfValueTypeNames->Token, TfToken("dots"));
    changes(prim, "npr:marks:spacing", SdfValueTypeNames->Float, 9.0f);
    changes(prim, "npr:marks", SdfValueTypeNames->Token, TfToken("engraving"));
    changes(ball.GetPrim(), "npr:marks:shades", SdfValueTypeNames->Bool, false);
    changes(settings, "npr:marks:light", SdfValueTypeNames->Vector3f, GfVec3f(1, 0, 0.5f));
    settings.RemoveProperty(TfToken("npr:marks:light"));
    const Result usual = viewport.render();
    viewport.set("npr:marks:light", VtValue(std::string("1, 0, 0.5")));
    check(changedIn(usual, viewport.render()) > 200, "a host may say where the light is, too");
    const std::string text = said.take();
    check(text.empty(), "nothing was said: " + text);

    // What can't be used is as if nobody had said it.
    const auto isIgnored = [&](UsdPrim on, const char* name, const SdfValueTypeName& type, const auto& value,
                               bool isSaid) {
        on.RemoveProperty(TfToken(name));
        const Result before = viewport.render();
        said.take();
        say(on, name, type, value);
        const Result after = viewport.render();
        const std::string text = said.take();
        check(before.color == after.color && text.empty() != isSaid,
              std::string(name) + " that is of no use does nothing" + (isSaid ? ", with a warning: " : ": ") +
                  std::to_string(changedIn(before, after)) + " " + text);
        on.RemoveProperty(TfToken(name));
    };
    isIgnored(prim, "npr:marks:pattern", SdfValueTypeNames->Token, TfToken("knitted"), true);
    isIgnored(prim, "npr:marks:tone", SdfValueTypeNames->Token, TfToken("loud"), true);
    isIgnored(prim, "npr:marks:axis", SdfValueTypeNames->Vector3f, GfVec3f(0.0f), true);
    isIgnored(prim, "npr:marks:spacing", SdfValueTypeNames->Float, std::numeric_limits<float>::quiet_NaN(), false);
    // One on the ball hides what is said above it, as any value does.
    sayMarks(ball.GetPrim(), "none");
    const Result bare = viewport.render();
    said.take();
    sayMarks(ball.GetPrim(), "stitches");
    check(viewport.render().color == bare.color && !said.take().empty(), "unknown marks are none, with a warning");
    viewport.set("npr:marks:light", VtValue(std::string()));
    isIgnored(settings, "npr:marks:light", SdfValueTypeNames->Vector3f, GfVec3f(0.0f), false);
}

void testInstances()
{
    const UsdStageRefPtr stage = newStage();
    stage->CreateClassPrim(SdfPath("/Part"));
    addPanel(stage, "/Part/Panel", 1.5f, 0.0f);
    UsdGeomXform::Define(stage, SdfPath("/World"));
    addPen(stage, "/Styles/Red", kRed);
    std::map<std::string, UsdPrim> placed;
    for (const auto& [name, x] : std::map<std::string, double>{{"A", -kApart}, {"B", 0.0}, {"C", kApart}})
    {
        UsdGeomXform one = UsdGeomXform::Define(stage, SdfPath("/World/" + name));
        one.GetPrim().GetReferences().AddInternalReference(SdfPath("/Part"));
        one.GetPrim().SetInstanceable(true);
        UsdGeomXformCommonAPI(one).SetTranslate(GfVec3d(x, 0, 0));
        placed[name] = one.GetPrim();
    }
    Viewport viewport(stage, kCamera);
    darken(&viewport);
    viewport.render();
    check(placed["A"].IsInstance() && viewport.stat("surfaceMarks") == 0, "native instances without marks");
    sayMarks(placed["A"], "engraving");
    sayMarks(placed["C"], "engraving");
    setPen(placed["C"], "/Styles/Red");
    Result result = viewport.render();
    check(inkIn(result, 5, 25) > 50 && inkIn(result, 5, 25, kRed) == 0 && inkIn(result, 75, 95) == 0 &&
              inkIn(result, 145, 165, kRed) > 50,
          "each has what is said on it");
    sayMarks(stage->GetPrimAtPath(SdfPath("/World")), "engraving");
    result = viewport.render();
    check(inkIn(result, 75, 95) > 50, "and what is said above all of them");

    // Those of a point instancer have what it says, and its prototypes.
    stage->RemovePrim(SdfPath("/World"));
    UsdGeomPointInstancer many = UsdGeomPointInstancer::Define(stage, SdfPath("/Many"));
    addPanel(stage, "/Many/Protos/Panel", 1.5f, 0.0f);
    many.CreatePrototypesRel().SetTargets({SdfPath("/Many/Protos/Panel")});
    many.CreateProtoIndicesAttr().Set(VtIntArray{0, 0});
    many.CreatePositionsAttr().Set(VtVec3fArray{GfVec3f(-float(kApart), 0, 0), GfVec3f(float(kApart), 0, 0)});
    sayMarks(many.GetPrim(), "engraving");
    result = viewport.render();
    check(inkIn(result, 5, 25) > 50 && inkIn(result, 145, 165) > 50 && inkIn(result, 75, 95) == 0,
          "points have marks, too");
}

// A click on a mark is one on its object, and a line lies over it.
void testPicking()
{
    const UsdStageRefPtr stage = newStage();
    const UsdGeomMesh panel = addPanel(stage, "/Panel", 3.0f, 0.0f);
    setPairs(panel, "npr:forcedEdges", VtIntArray{1, 4});
    addPen(stage, "/Styles/Red", kRed);
    sayMarks(panel.GetPrim(), "engraving");
    setPen(panel.GetPrim(), "/Styles/Red");
    Viewport viewport(stage, kCamera);
    darken(&viewport);
    viewport.set("npr:width", VtValue(3.0f));
    const Result result = viewport.render();
    int marks = 0, others = 0, lines = 0;
    for (int y = 60; y < 140; ++y)
    {
        for (int x = 60; x < 90; ++x)
            if (result.color[4 * at(x, y) + 3] > 0.9f)
            {
                ++marks;
                others += result.primId[at(x, y)] < 0 || result.elementId[at(x, y)] != 0 || result.depth[at(x, y)] >= 1.0f;
            }
        lines += result.color[4 * at(100, y)] < 0.01f && result.color[4 * at(100, y) + 3] > 0.9f;
    }
    check(marks > 200 && others == 0, "marks have the ids and the depth of their object: " + std::to_string(others));
    check(lines == 80, "a line lies over all of them: " + std::to_string(lines));
    int x = 0, y = 0, instance = -1;
    for (int i = 60; i < 90; ++i)
        for (int j = 60; j < 140; ++j)
            if (result.color[4 * at(i, j) + 3] > 0.9f)
                x = i, y = j;
    // Hydra picks on a graphics device only. Without one there is nothing to check but the ids above.
    check(!engineParameters().gpuEnabled || viewport.pick(x, y, &instance) == panel.GetPath(), "a click on one finds it");
}

// The light goes through glass, whose material is read for that, and no line changes.
void testGlass()
{
    const UsdStageRefPtr stage = newStage();
    const UsdGeomMesh floor = addPanel(stage, "/Floor", 4.0f, 0.0f);
    // Above it, and beside the picture.
    const UsdGeomMesh roof = addPanel(stage, "/Roof", 4.0f, 0.0f);
    UsdGeomXformCommonAPI(roof).SetTranslate(GfVec3d(12, 0, 6));
    const UsdShadeMaterial glass = UsdShadeMaterial::Define(stage, SdfPath("/Glass"));
    UsdShadeShader shader = UsdShadeShader::Define(stage, SdfPath("/Glass/Surface"));
    shader.CreateIdAttr().Set(TfToken("UsdPreviewSurface"));
    shader.CreateInput(TfToken("opacity"), SdfValueTypeNames->Float).Set(1.0f);
    glass.CreateSurfaceOutput().ConnectToSource(shader.ConnectableAPI(), TfToken("surface"));
    UsdShadeMaterialBindingAPI::Apply(roof.GetPrim()).Bind(glass);
    Said said;
    Viewport viewport(stage, kCamera);
    viewport.set("npr:marks:light", VtValue(std::string("2 0 1")));
    viewport.render();
    check(viewport.stat("materialsRead") == 0, "no material is read without marks");
    sayMarks(floor.GetPrim(), "engraving");
    const int dark = inkIn(viewport.render(), 60, 95);
    check(viewport.stat("materialsRead") == 1, "with them it is");
    shader.GetInput(TfToken("opacity")).Set(0.0f);
    const int lit = inkIn(viewport.render(), 60, 95);
    check(dark > 100 && lit < dark * 3 / 4, "a clear roof throws no shadow: " + std::to_string(lit) + " for " +
                                               std::to_string(dark));
    const std::string text = said.take();
    check(text.empty(), "nothing was said: " + text);
}

}  // namespace

int main(int argc, char** argv)
{
    method = argc > 2 ? argv[2] : "rounding";
    const std::map<std::string, void (*)()> cases = {{"inheritance", testInheritance}, {"edits", testEdits},
                                                     {"instances", testInstances},     {"picking", testPicking},
                                                     {"glass", testGlass}};
    const auto found = argc > 1 ? cases.find(argv[1]) : cases.end();
    if (found == cases.end())
    {
        std::fprintf(stderr, "usage: marks_stage_test <case> [method]\n");
        return 2;
    }
    found->second();
    std::printf("%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
