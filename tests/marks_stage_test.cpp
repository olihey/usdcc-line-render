// Marks on surfaces, from a stage to a picture: who has them, and what changes them.
#include "viewport.h"

#include <pxr/base/tf/diagnosticMgr.h>
#include <pxr/imaging/hio/image.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usd/relationship.h>
#include <pxr/usd/usdGeom/pointInstancer.h>
#include <pxr/usd/usdGeom/primvarsAPI.h>
#include <pxr/usd/usdGeom/sphere.h>
#include <pxr/usd/usdGeom/subset.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdRender/settings.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/shader.h>

#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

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

// A panel with marks that go by its material alone, and one plain grey to compare with: a material that is as bright
// as a grey has the very picture that this grey has.
class Swatch
{
public:
    Swatch() : stage(newStage()), panel(addPanel(stage, "/Panel", 4.0f, 0.0f)), viewport(stage, kCamera)
    {
        sayMarks(panel.GetPrim(), "engraving");
        say(panel.GetPrim(), "npr:marks:material", SdfValueTypeNames->Float, 1.0f);
        UsdGeomPrimvarsAPI(panel)
            .CreatePrimvar(TfToken("st"), SdfValueTypeNames->TexCoord2fArray, UsdGeomTokens->vertex)
            .Set(VtVec2fArray{{0, 0}, {0.5f, 0}, {1, 0}, {0, 1}, {0.5f, 1}, {1, 1}});
        viewport.set("npr:marks:light", VtValue(std::string("0 0 1")));
        viewport.set("npr:show", VtValue(true));
        _grey = add("Grey", "UsdPreviewSurface", {{"diffuseColor", VtValue(GfVec3f(0.5f))}}).second;
    }

    using Inputs = std::vector<std::pair<const char*, VtValue>>;
    // A material of one shader, and this shader.
    std::pair<UsdShadeMaterial, UsdShadeShader> add(const std::string& name, const char* shader, const Inputs& inputs)
    {
        UsdShadeMaterial material = UsdShadeMaterial::Define(stage, SdfPath("/Looks/" + name));
        UsdShadeShader surface = addShader("/Looks/" + name + "/Surface", shader, inputs);
        const bool isMaterialX = std::string(shader).rfind("ND_", 0) == 0;
        material.CreateSurfaceOutput(isMaterialX ? TfToken("mtlx") : UsdShadeTokens->universalRenderContext)
            .ConnectToSource(surface.ConnectableAPI(), TfToken("out"));
        return {material, surface};
    }
    UsdShadeShader addShader(const std::string& path, const char* id, const Inputs& inputs)
    {
        UsdShadeShader shader = UsdShadeShader::Define(stage, SdfPath(path));
        shader.CreateIdAttr().Set(TfToken(id));
        for (const auto& [input, value] : inputs)
            shader.CreateInput(TfToken(input), SdfSchema::GetInstance().FindType(value)).Set(value);
        return shader;
    }
    // Two plain greys, and the shader that mixes them. There is nothing of the second one yet.
    UsdShadeShader addMix(const std::string& name, float first, float second)
    {
        const std::string path = "/Looks/" + name;
        UsdShadeMaterial material = UsdShadeMaterial::Define(stage, SdfPath(path));
        UsdShadeShader mix = addShader(path + "/Mix", "ND_mix_surfaceshader", {{"mix", VtValue(0.0f)}});
        for (const auto& [input, grey] : {std::pair("bg", first), std::pair("fg", second)})
        {
            const UsdShadeShader part = addShader(path + "/" + input, "ND_open_pbr_surface_surfaceshader",
                                                  {{"base_color", VtValue(GfVec3f(grey))}});
            mix.CreateInput(TfToken(input), SdfValueTypeNames->Token)
                .ConnectToSource(part.ConnectableAPI(), TfToken("out"));
        }
        material.CreateSurfaceOutput(TfToken("mtlx")).ConnectToSource(mix.ConnectableAPI(), TfToken("out"));
        return mix;
    }
    void bind(const char* name)
    {
        UsdShadeMaterialBindingAPI::Apply(panel.GetPrim())
            .Bind(UsdShadeMaterial::Get(stage, SdfPath(std::string("/Looks/") + name)));
    }
    std::vector<float> pictureOf(const char* name)
    {
        bind(name);
        return viewport.render().color;
    }
    // Of a plain material with this brightness.
    std::vector<float> greyOf(float brightness)
    {
        _grey.GetInput(TfToken("diffuseColor")).Set(GfVec3f(brightness));
        return pictureOf("Grey");
    }
    // Whether a material is as bright as that, and not a bit brighter or darker.
    void check(const char* name, float brightness, const std::string& what)
    {
        const std::vector<float> own = pictureOf(name);
        const auto offFrom = [&](float other) {
            const std::vector<float> grey = greyOf(other);
            double sum = 0.0;
            for (size_t i = 0; i < own.size(); ++i)
                sum += std::abs(double(own[i]) - double(grey[i]));
            return sum;
        };
        const double off = offFrom(brightness);
        const double least = std::min(offFrom(brightness * 0.93f), offFrom(brightness * 1.07f));
        ::check(off < 0.2 * least,
                what + ": off by " + std::to_string(off) + ", where 7 % would be " + std::to_string(least));
    }

    UsdStageRefPtr stage;
    UsdGeomMesh panel;
    Viewport viewport;

private:
    UsdShadeShader _grey;
};

const char* const kPreview = "UsdPreviewSurface";
const char* const kStandard = "ND_standard_surface_surfaceshader";
const char* const kPbr = "ND_open_pbr_surface_surfaceshader";
const char* const kUnlit = "ND_surface_unlit";

void testMaterials()
{
    Swatch swatch;
    Said said;
    const auto color = [](float r, float g, float b) { return VtValue(GfVec3f(r, g, b)); };
    // The light parts of what is above are 0.2126 red, 0.7152 green and 0.0722 blue.
    swatch.add("Red", kPreview, {{"diffuseColor", color(1, 0, 0)}});
    swatch.check("Red", 0.2126f, "a color counts as bright as it looks");
    swatch.add("Usual", kPreview, {});
    swatch.check("Usual", 0.18f, "a material that says nothing has the shader's own");
    swatch.add("Specular", kPreview, {{"diffuseColor", color(0, 0, 0)},
                                      {"useSpecularWorkflow", VtValue(1)},
                                      {"specularColor", color(0.3f, 0.3f, 0.3f)}});
    swatch.check("Specular", 0.3f, "a metal by its reflection");
    swatch.add("Standard", kStandard, {{"base", VtValue(0.5f)}, {"base_color", color(0, 0.5f, 0)}});
    swatch.check("Standard", 0.1788f, "standard_surface");
    swatch.add("StandardUsual", kStandard, {{"base", VtValue(0.5f)}});
    swatch.check("StandardUsual", 0.4f, "standard_surface without a color");
    swatch.add("Pbr", kPbr, {{"base_weight", VtValue(0.5f)}, {"base_color", color(0, 0, 1)}});
    swatch.check("Pbr", 0.0361f, "OpenPBR");
    swatch.add("Unlit", kUnlit, {{"emission", VtValue(0.5f)}, {"emission_color", color(0.6f, 0.6f, 0.6f)}});
    swatch.check("Unlit", 0.3f, "surface_unlit");

    // Edits, and how much of it counts.
    const UsdShadeShader standard(swatch.stage->GetPrimAtPath(SdfPath("/Looks/Standard/Surface")));
    standard.GetInput(TfToken("base")).Set(1.0f);
    swatch.check("Standard", 0.3576f, "one that is edited");
    const std::vector<float> all = swatch.greyOf(0.05f);
    const UsdAttribute much = swatch.panel.GetPrim().GetAttribute(TfToken("npr:marks:material"));
    swatch.panel.GetPrim().RemoveProperty(much.GetName());
    const std::vector<float> usual = swatch.greyOf(0.05f);
    say(swatch.panel.GetPrim(), "npr:marks:material", SdfValueTypeNames->Float, 0.5f);
    check(usual != all && swatch.greyOf(0.05f) == usual, "it counts by half if nobody says it");
    say(swatch.panel.GetPrim(), "npr:marks:material", SdfValueTypeNames->Float, 0.0f);
    const std::vector<float> plaster = swatch.greyOf(0.05f);
    check(plaster != usual && swatch.greyOf(0.8f) == plaster, "with 0 not at all");
    say(swatch.panel.GetPrim(), "npr:marks:material", SdfValueTypeNames->Float, -3.0f);
    check(swatch.greyOf(0.05f) == plaster, "less than 0 is 0");
    say(swatch.panel.GetPrim(), "npr:marks:material", SdfValueTypeNames->Float, 5.0f);
    check(swatch.greyOf(0.05f) == all, "more than 1 is 1");
    UsdShadeMaterialBindingAPI(swatch.panel).UnbindAllBindings();
    check(swatch.viewport.render().color == swatch.greyOf(0.8f), "without a material it is white");

    // A half of it with a material of its own.
    swatch.greyOf(0.8f);
    const UsdGeomSubset half =
        UsdShadeMaterialBindingAPI(swatch.panel).CreateMaterialBindSubset(TfToken("Half"), VtIntArray{1});
    UsdShadeMaterialBindingAPI::Apply(half.GetPrim()).Bind(UsdShadeMaterial::Get(swatch.stage, SdfPath("/Looks/Red")));
    const Result parted = swatch.viewport.render();
    const int inPart = inkIn(parted, 110, 170), inRest = inkIn(parted, 30, 90);
    check(inPart > inRest + 200,
          "a part of a mesh has its own: " + std::to_string(inPart) + " and " + std::to_string(inRest));
    swatch.stage->RemovePrim(half.GetPath());

    // Two surfaces that are mixed.
    UsdShadeShader mix = swatch.addMix("Mix", 0.5f, 0.1f);
    mix.GetInput(TfToken("mix")).Set(0.25f);
    swatch.check("Mix", 0.4f, "a mix is between its two");
    mix.GetInput(TfToken("mix")).Set(1.0f);
    swatch.check("Mix", 0.1f, "all of the second");
    const std::string text = said.take();
    check(text.empty(), "nothing was said: " + text);

    // One that is not known is white, with one warning.
    swatch.add("Odd", "ND_disney_principled", {{"baseColor", color(0, 0, 0)}});
    check(swatch.pictureOf("Odd") == swatch.greyOf(0.8f), "one that is not known is white");
    const std::string odd = said.take();
    const auto has = [&odd](const char* text) { return odd.find(text) != std::string::npos; };
    check(has("ND_disney_principled") && has("</Looks/Odd>") && odd.find("usdcc") == odd.rfind("usdcc"),
          "with a warning: " + odd);
    swatch.pictureOf("Odd");
    check(said.take().empty(), "that is only given once");
}

const std::filesystem::path kFolder = std::filesystem::temp_directory_path() / "usdcc_npr_marks";

void writeImage(const std::string& name, HioFormat format, const std::function<std::vector<int>(int x, int y)>& pixel,
                int width = 64, int height = 64)
{
    std::vector<unsigned char> data;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            for (const int value : pixel(x, y))
                data.push_back(static_cast<unsigned char>(value));
    HioImage::StorageSpec storage;
    storage.width = width;
    storage.height = height;
    storage.depth = 1;
    storage.format = format;
    storage.flipped = false;
    storage.data = data.data();
    std::filesystem::create_directories(kFolder);
    const HioImageSharedPtr image = HioImage::OpenForWriting((kFolder / name).string());
    check(image && image->Write(storage), "wrote " + name);
}

void testTextures()
{
    // In sRGB 188 is a half of the light, and 0 none.
    writeImage("half.png", HioFormatUNorm8Vec3srgb, [](int x, int) { return std::vector<int>(3, x < 16 ? 188 : 0); });
    // A thin strip that is longer than what is looked at of a texture, and a quarter of it a half.
    const auto strip = [](int x, int) { return std::vector<int>(3, x < 512 ? 188 : 0); };
    writeImage("strip.png", HioFormatUNorm8Vec3srgb, strip, 2048, 1);
    const auto large = [](int x, int y) { return std::vector<int>(3, x < 700 && y < 550 ? 188 : 0); };
    writeImage("large.png", HioFormatUNorm8Vec3srgb, large, 1400, 1100);
    // Bright where it is there, and white where it is not.
    writeImage("leaf.png", HioFormatUNorm8Vec4srgb, [](int x, int) {
        return x < 32 ? std::vector<int>{137, 137, 137, 255} : std::vector<int>{255, 255, 255, 0};
    });
    Swatch swatch;
    Said said;
    // Connects an input of a shader below a material to one output of a texture.
    const auto connect = [&](UsdShadeShader shader, const char* input, const char* file, const char* output) {
        const std::string path = shader.GetPath().GetParentPath().GetString();
        const UsdShadeShader reader = swatch.addShader(path + "/Reader", "UsdPrimvarReader_float2",
                                                       {{"varname", VtValue(std::string("st"))}});
        UsdShadeShader texture = swatch.addShader(path + "/Texture", "UsdUVTexture",
                                                  {{"file", VtValue(SdfAssetPath((kFolder / file).string()))}});
        texture.CreateInput(TfToken("st"), SdfValueTypeNames->Float2)
            .ConnectToSource(reader.ConnectableAPI(), TfToken("result"));
        const bool isColor = std::string(output) == "rgb";
        shader.CreateInput(TfToken(input), isColor ? SdfValueTypeNames->Color3f : SdfValueTypeNames->Float)
            .ConnectToSource(texture.ConnectableAPI(), TfToken(output));
        return texture;
    };
    const auto addTextured = [&](const char* name, const char* file) {
        return connect(swatch.add(name, kPreview, {}).second, "diffuseColor", file, "rgb");
    };
    UsdShadeShader half = addTextured("Half", "half.png");
    // A quarter of it is a half, in light and not in numbers of the file.
    swatch.check("Half", 0.125f, "a texture counts with the mean of its light");
    half.CreateInput(TfToken("scale"), SdfValueTypeNames->Float4).Set(GfVec4f(2, 2, 2, 1));
    swatch.check("Half", 0.25f, "times what the material says");
    addTextured("Strip", "strip.png");
    swatch.check("Strip", 0.125f, "a long one");
    addTextured("Large", "large.png");
    swatch.check("Large", 0.125f, "and a large one");
    addTextured("Leaf", "leaf.png");
    connect(UsdShadeShader(swatch.stage->GetPrimAtPath(SdfPath("/Looks/Leaf/Surface"))), "opacity", "leaf.png", "a");
    swatch.bind("Leaf");
    // 137 in sRGB is a quarter of the light.
    swatch.check("Leaf", 0.25f, "holes do not count");
    connect(swatch.add("Times", kStandard, {{"base", VtValue(0.4f)}}).second, "base_color", "half.png", "rgb");
    swatch.check("Times", 0.05f, "a texture times a number");
    swatch.addMix("Mix", 0.4f, 0.08f);
    connect(UsdShadeShader(swatch.stage->GetPrimAtPath(SdfPath("/Looks/Mix/Mix"))), "mix", "half.png", "r");
    swatch.check("Mix", 0.36f, "a texture that mixes two surfaces");
    const std::string text = said.take();
    check(text.empty(), "nothing was said: " + text);

    addTextured("Lost", "lost.png");
    check(swatch.pictureOf("Lost") == swatch.greyOf(0.8f), "one without its file is white");
    const std::string lost = said.take();
    check(lost.find("lost.png") != std::string::npos && lost.find("counts as white") != std::string::npos,
          "with a warning: " + lost);
}

}  // namespace

int main(int argc, char** argv)
{
    method = argc > 2 ? argv[2] : "rounding";
    const std::map<std::string, void (*)()> cases = {{"inheritance", testInheritance}, {"edits", testEdits},
                                                     {"instances", testInstances},     {"picking", testPicking},
                                                     {"glass", testGlass},             {"materials", testMaterials},
                                                     {"textures", testTextures}};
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
