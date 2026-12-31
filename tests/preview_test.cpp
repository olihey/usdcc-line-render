// npr:preview: pictures with coarser curves and without depth of field, and files as they always are.
#include "viewport.h"

#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usdGeom/sphere.h>
#include <pxr/usd/usdRender/settings.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>

namespace {

namespace fs = std::filesystem;

const SdfPath kCamera("/Camera");

// A sphere in focus that a panel cuts through, and a panel far behind them. The stage asks for depth of field.
UsdStageRefPtr sphereStage()
{
    UsdStageRefPtr stage = newStage();
    const UsdGeomCamera camera = UsdGeomCamera::Get(stage, kCamera);
    camera.GetProjectionAttr().Set(UsdGeomTokens->perspective);
    camera.GetHorizontalApertureAttr().Set(50.0f);
    camera.GetVerticalApertureAttr().Set(50.0f);
    camera.CreateFocalLengthAttr().Set(50.0f);
    camera.GetClippingRangeAttr().Set(GfVec2f(1, 101));
    camera.CreateFStopAttr().Set(5.0f);
    camera.CreateFocusDistanceAttr().Set(10.0f);
    UsdGeomSphere::Define(stage, SdfPath("/World/Sphere")).CreateRadiusAttr().Set(3.0);
    UsdGeomXformCommonAPI(addPanel(stage, "/World/Panel", 3.5f, 0.0f)).SetRotate(GfVec3f(50, 20, 0));
    addPanel(stage, "/World/Far", 8.0f, -10.0f);
    const UsdPrim settings = UsdRenderSettings::Define(stage, SdfPath("/Render/Settings")).GetPrim();
    settings.CreateAttribute(TfToken("npr:depthOfField"), SdfValueTypeNames->Bool, true).Set(true);
    return stage;
}

UsdAttribute settingOf(const UsdStageRefPtr& stage, const char* name, const SdfValueTypeName& type)
{
    return stage->GetPrimAtPath(SdfPath("/Render/Settings")).CreateAttribute(TfToken(name), type, true);
}

bool isSame(const Result& a, const Result& b)
{
    return a.color == b.color && a.depth == b.depth && a.primId == b.primId && a.elementId == b.elementId;
}

// The picture that a preview has to be, with settings that were there before.
Result coarse(float tolerance, bool intersections = true)
{
    UsdStageRefPtr stage = sphereStage();
    settingOf(stage, "npr:depthOfField", SdfValueTypeNames->Bool).Set(false);
    Viewport viewport(stage, kCamera);
    viewport.activate("/Render/Settings");
    viewport.set("npr:curveTolerance", VtValue(tolerance));
    viewport.set("npr:intersection:show", VtValue(intersections));
    return viewport.render();
}

void testPicture()
{
    UsdStageRefPtr stage = sphereStage();
    Viewport viewport(stage, kCamera);
    viewport.activate("/Render/Settings");
    const Result full = viewport.render();
    viewport.set("npr:preview", VtValue(true));
    const Result preview = viewport.render();
    check(2 * preview.segments < full.segments, "it has fewer pieces: " + std::to_string(preview.segments) + " of " +
                                                    std::to_string(full.segments));
    check(isSame(preview, coarse(3.0f)), "curves may be 3 pixels off, and nothing is blurred though the stage asks for it");
    check(!isSame(preview, coarse(3.0f, false)), "lines where surfaces meet are there");
    check(!isSame(coarse(3.0f), coarse(0.1f)), "the tolerance is to be seen here");

    viewport.set("npr:curveTolerance", VtValue(4.0f));
    check(isSame(viewport.render(), coarse(4.0f)), "a tolerance that is larger stays");
    viewport.set("npr:curveTolerance", VtValue(0.01f));
    check(isSame(viewport.render(), preview), "a smaller one does not");
    viewport.set("npr:curveTolerance", VtValue(0.1f));
    viewport.set("npr:preview", VtValue(false));
    check(isSame(viewport.render(), full), "without it the picture is as before");
}

void testTolerance()
{
    UsdStageRefPtr stage = sphereStage();
    Viewport viewport(stage, kCamera);
    viewport.activate("/Render/Settings");
    const Result full = viewport.render();
    viewport.set("npr:preview:curveTolerance", VtValue(0.3f));
    check(isSame(viewport.render(), full), "how coarse a preview is changes no other picture");
    viewport.set("npr:preview", VtValue(true));
    check(isSame(viewport.render(), coarse(0.3f)), "a preview is as coarse as a host says");
    check(!isSame(coarse(0.3f), coarse(3.0f)), "which is to be seen here");
    viewport.set("npr:curveTolerance", VtValue(3.0f));
    check(isSame(viewport.render(), coarse(3.0f)), "the larger one of the two counts");
    viewport.set("npr:curveTolerance", VtValue(0.1f));
    viewport.set("npr:preview:curveTolerance", VtValue(3.0f));
    settingOf(stage, "npr:preview:curveTolerance", SdfValueTypeNames->Float).Set(0.3f);
    check(isSame(viewport.render(), coarse(0.3f)), "a stage can say it too");
}

void testStage()
{
    UsdStageRefPtr stage = sphereStage();
    Viewport viewport(stage, kCamera);
    viewport.activate("/Render/Settings");
    const Result full = viewport.render();
    const UsdAttribute isOn = settingOf(stage, "npr:preview", SdfValueTypeNames->Bool);
    isOn.Set(true);
    check(isSame(viewport.render(), coarse(3.0f)), "a stage can ask for it");
    isOn.Set(false);
    check(isSame(viewport.render(), full), "and take it back");
    viewport.set("npr:preview", VtValue(true));
    check(isSame(viewport.render(), coarse(3.0f)), "a host turns it on whatever the stage says");
}

std::string svgOf(Viewport& viewport)
{
    const std::string file = (fs::temp_directory_path() / ("usdcc_npr_preview_" + method + ".svg")).string();
    fs::remove(file);
    check(viewport.invoke("writeSvg", {{"file", VtValue(file)}}), "writes a file");
    std::ostringstream text;
    text << std::ifstream(file).rdbuf();
    fs::remove(file);
    return text.str();
}

void testFiles()
{
    UsdStageRefPtr stage = sphereStage();
    Viewport viewport(stage, kCamera);
    viewport.activate("/Render/Settings");
    viewport.render();
    const std::string full = svgOf(viewport);
    viewport.set("npr:preview", VtValue(true));
    const Result preview = viewport.render();
    check(!full.empty() && svgOf(viewport) == full, "a file is the same with it");
    // The file had finer surfaces made.
    viewport.set("npr:width", VtValue(3.0f));
    viewport.render();
    viewport.set("npr:width", VtValue(1.5f));
    check(isSame(viewport.render(), preview), "and the picture after it is still a preview");
    viewport.set("npr:preview", VtValue(false));
    viewport.set("npr:curveTolerance", VtValue(1.0f));
    viewport.render();
    check(svgOf(viewport) != full, "which a coarser file would not be");
}

}  // namespace

int main(int argc, char** argv)
{
    const std::string name = argc > 1 ? argv[1] : "";
    if (argc > 2)
        method = argv[2];
    const std::map<std::string, std::function<void()>> cases = {
        {"picture", testPicture}, {"tolerance", testTolerance}, {"stage", testStage}, {"files", testFiles}};
    const auto found = cases.find(name);
    if (found == cases.end())
    {
        std::printf("no case named '%s'\n", name.c_str());
        return 2;
    }
    found->second();
    std::printf("%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
