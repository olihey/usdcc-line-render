// Volume prims with OpenVDB files: from a stage to a picture.
#include "viewport.h"

#include <pxr/base/js/json.h>
#include <pxr/base/js/value.h>

#include <pxr/base/tf/diagnosticMgr.h>

#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usd/relationship.h>
#include <pxr/usd/usdGeom/pointInstancer.h>
#include <pxr/usd/usdGeom/scope.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdShade/connectableAPI.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/shader.h>
#include <pxr/usd/usdVol/openVDBAsset.h>
#include <pxr/usd/usdVol/volume.h>

#include <openvdb/openvdb.h>
#include <openvdb/tools/LevelSetSphere.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>

namespace {

namespace fs = std::filesystem;

const SdfPath kCamera("/Camera");
const SdfPath kSmoke("/World/Smoke");
fs::path folder;

// Pixels for a unit of the scene.
constexpr int kUnit = 20;
constexpr int kMiddle = kSize / 2;

// A ball of smoke around the middle that thins out to `radius`, in voxels of a tenth of a unit.
openvdb::FloatGrid::Ptr ballGrid(const std::string& name, double radius, float most = 1.0f)
{
    const double voxel = 0.1;
    const openvdb::FloatGrid::Ptr grid = openvdb::FloatGrid::create(0.0f);
    grid->setName(name);
    grid->setGridClass(openvdb::GRID_FOG_VOLUME);
    grid->setTransform(openvdb::math::Transform::createLinearTransform(voxel));
    openvdb::FloatGrid::Accessor accessor = grid->getAccessor();
    const int reach = int(radius / voxel) + 1;
    for (int z = -reach; z <= reach; ++z)
        for (int y = -reach; y <= reach; ++y)
            for (int x = -reach; x <= reach; ++x)
            {
                const double inside = (radius - voxel * std::sqrt(double(x * x + y * y + z * z))) / 0.4;
                if (inside > 0.0)
                    accessor.setValue(openvdb::Coord(x, y, z), most * float(std::min(inside, 1.0)));
            }
    return grid;
}

std::string write(const std::string& name, const openvdb::GridPtrVec& grids)
{
    const std::string path = (folder / name).generic_string();
    openvdb::io::File file(path);
    file.write(grids);
    file.close();
    return path;
}

UsdVolOpenVDBAsset addField(const UsdVolVolume& volume, const char* field, const std::string& file, const char* grid)
{
    const UsdVolOpenVDBAsset asset =
        UsdVolOpenVDBAsset::Define(volume.GetPrim().GetStage(), volume.GetPath().AppendChild(TfToken(field)));
    asset.CreateFilePathAttr().Set(SdfAssetPath(file));
    if (*grid)
        asset.CreateFieldNameAttr().Set(TfToken(grid));
    volume.CreateFieldRelationship(TfToken(field), asset.GetPath());
    return asset;
}

UsdVolVolume addSmoke(const UsdStageRefPtr& stage, const std::string& file, const SdfPath& path = kSmoke)
{
    const UsdVolVolume volume = UsdVolVolume::Define(stage, path);
    addField(volume, "density", file, "density");
    return volume;
}

template <class T>
void say(const UsdPrim& prim, const char* name, const SdfValueTypeName& type, const T& value)
{
    prim.CreateAttribute(TfToken(name), type, true).Set(value);
}

void fill(const UsdPrim& prim) { say(prim, "npr:volume:fill", SdfValueTypeNames->Token, TfToken("shapes")); }

// The largest opacity within some pixels of a place that is given in units of the scene.
float around(const Result& result, double x, double y, int reach = 3)
{
    float most = 0.0f;
    const int cx = kMiddle + int(std::lround(x * kUnit)), cy = kMiddle + int(std::lround(y * kUnit));
    for (int py = std::max(cy - reach, 0); py <= std::min(cy + reach, kSize - 1); ++py)
        for (int px = std::max(cx - reach, 0); px <= std::min(cx + reach, kSize - 1); ++px)
            most = std::max(most, result.color[4 * at(px, py) + 3]);
    return most;
}

GfVec3f colorAt(const Result& result, double x, double y)
{
    const size_t i = 4 * at(kMiddle + int(std::lround(x * kUnit)), kMiddle + int(std::lround(y * kUnit)));
    return GfVec3f(result.color[i], result.color[i + 1], result.color[i + 2]);
}

// How far from the middle its outline goes to the right, in units of the scene. 0 without one.
double radiusOf(const Result& result, double y = 0.0)
{
    const int row = kMiddle + int(std::lround(y * kUnit));
    for (int x = kSize - 1; x >= 0; --x)
        if (result.color[4 * at(x, row) + 3] > 0.3f)
            return double(x - kMiddle) / kUnit;
    return 0.0;
}

bool isNear(double a, double b, double tolerance) { return std::abs(a - b) <= tolerance; }

void testOutlines()
{
    const UsdStageRefPtr stage = newStage();
    const UsdVolVolume volume = addSmoke(stage, write("ball.vdb", {ballGrid("density", 3.0)}));
    Viewport viewport(stage, kCamera);
    const Result plain = viewport.render();
    check(viewport.stat("volumes") == 1, "there is a volume");
    const double radius = radiusOf(plain);
    check(radius > 2.4 && radius < 3.1, "its outline is where the smoke ends: " + std::to_string(radius));
    check(around(plain, -radius, 0.0) > 0.3f && around(plain, 0.0, radius) > 0.3f && around(plain, 0.0, -radius) > 0.3f,
          "on all sides");
    check(around(plain, -4.0, 0.0) == 0.0f, "and nothing is beside it");
    size_t open = 0;
    for (size_t i = 3; i < plain.color.size(); i += 4)
        open += plain.color[i] == 0.0f;
    check(open > size_t(kSize) * kSize * 8 / 10, "it is not filled");
    const size_t rim = at(kMiddle + int(std::lround(radius * kUnit)), kMiddle);
    check(plain.primId[rim] >= 0 && plain.instanceId[rim] == 0 && plain.depth[rim] < 1.0f, "it has ids and a depth");

    // Where it lies, and how large it is.
    UsdGeomXformCommonAPI(volume).SetTranslate(GfVec3d(1.0, 0.0, 0.0));
    check(isNear(radiusOf(viewport.render()), radius + 1.0, 0.11), "it moves");
    UsdGeomXformCommonAPI(volume).SetTranslate(GfVec3d(0.0));
    UsdGeomXformCommonAPI(volume).SetScale(GfVec3f(0.5f, 1.0f, 1.0f));
    const Result narrow = viewport.render();
    check(isNear(radiusOf(narrow), 0.5 * radius, 0.15) && around(narrow, 0.0, radius) > 0.3f, "and scales");
}

void testShapes()
{
    const UsdStageRefPtr stage = newStage();
    const UsdVolVolume volume = addSmoke(stage, write("ball.vdb", {ballGrid("density", 3.0)}));
    UsdPrim prim = volume.GetPrim();
    fill(prim);
    Viewport viewport(stage, kCamera);
    const Result plain = viewport.render();
    check(around(plain, 0.0, 0.0, 0) > 0.99f && around(plain, 1.5, 0.0, 0) > 0.99f, "it is filled");
    check(around(plain, 4.0, 0.0) == 0.0f, "up to its border");
    // The light is from the upper left.
    check(colorAt(plain, -1.4, 1.4)[0] > 0.7f && colorAt(plain, 1.4, -1.4)[0] < 0.06f, "from light to dark");

    // One color, two and four, with cuts and without.
    const GfVec3f red(1, 0, 0), green(0, 1, 0), blue(0, 0, 1), white(1, 1, 1);
    say(prim, "npr:volume:colors", SdfValueTypeNames->Color3fArray, VtVec3fArray{red});
    check(GfIsClose(colorAt(viewport.render(), 0.0, 0.0), red, 1e-3), "in one color");
    say(prim, "npr:volume:colors", SdfValueTypeNames->Color3fArray, VtVec3fArray{red, green});
    const Result two = viewport.render();
    check(GfIsClose(colorAt(two, 1.4, -1.4), red, 1e-3) && GfIsClose(colorAt(two, -1.4, 1.4), green, 1e-3), "in two");
    say(prim, "npr:volume:cuts", SdfValueTypeNames->FloatArray, VtFloatArray{0.0001f});
    check(GfIsClose(colorAt(viewport.render(), 0.0, 0.0), green, 1e-3), "all of it lighter than the cut");
    say(prim, "npr:volume:cuts", SdfValueTypeNames->FloatArray, VtFloatArray{1.0f});
    check(GfIsClose(colorAt(viewport.render(), -1.4, 1.4), red, 1e-3), "and darker");
    prim.RemoveProperty(TfToken("npr:volume:cuts"));
    say(prim, "npr:volume:colors", SdfValueTypeNames->Color3fArray, VtVec3fArray{red, green, blue, white});
    const Result four = viewport.render();
    check(GfIsClose(colorAt(four, -1.4, 1.4), white, 1e-3) && GfIsClose(colorAt(four, 1.6, -1.6), red, 1e-3),
          "and in four, with cuts of their own");

    // The paint is that of a style.
    const UsdPrim paint = stage->DefinePrim(SdfPath("/Styles/Paint"), TfToken("LineStyle"));
    say(paint, "npr:opacity", SdfValueTypeNames->Float, 0.5f);
    prim.CreateRelationship(TfToken("npr:volume:fill:style"), true).SetTargets({paint.GetPath()});
    const float thin = around(viewport.render(), 0.0, 0.0, 0);
    check(thin > 0.4f && thin < 0.95f, "in paint that shows what is behind it: " + std::to_string(thin));
    say(paint, "npr:opacity", SdfValueTypeNames->Float, 1.0f);
    check(around(viewport.render(), 0.0, 0.0, 0) > 0.99f, "until its style changes");
}

void testInheritance()
{
    const UsdStageRefPtr stage = newStage();
    const std::string file = write("ball.vdb", {ballGrid("density", 1.5)});
    const UsdPrim world = UsdGeomXform::Define(stage, SdfPath("/World")).GetPrim();
    const UsdPrim a = addSmoke(stage, file, SdfPath("/World/A")).GetPrim();
    const UsdPrim b = addSmoke(stage, file, SdfPath("/World/B")).GetPrim();
    UsdGeomXformCommonAPI(a).SetTranslate(GfVec3d(-2.5, 0, 0));
    UsdGeomXformCommonAPI(b).SetTranslate(GfVec3d(2.5, 0, 0));
    Viewport viewport(stage, kCamera);
    const std::vector<float> plain = viewport.render().color;
    const TfToken api("LineVolumeAPI");
    check(world.ApplyAPI(api) && a.ApplyAPI(api), "the schema can be applied");
    check(viewport.render().color == plain, "which changes nothing");

    fill(world);
    const GfVec3f red(1, 0, 0), green(0, 1, 0);
    say(world, "npr:volume:colors", SdfValueTypeNames->Color3fArray, VtVec3fArray{red});
    Result result = viewport.render();
    check(GfIsClose(colorAt(result, -2.5, 0), red, 1e-3) && GfIsClose(colorAt(result, 2.5, 0), red, 1e-3),
          "what a parent says goes for all below it");
    say(b, "npr:volume:colors", SdfValueTypeNames->Color3fArray, VtVec3fArray{green});
    result = viewport.render();
    check(GfIsClose(colorAt(result, -2.5, 0), red, 1e-3) && GfIsClose(colorAt(result, 2.5, 0), green, 1e-3),
          "unless one says otherwise");

    // Its lines have styles as those of meshes do.
    const UsdPrim thick = stage->DefinePrim(SdfPath("/Styles/Blue"), TfToken("LineStyle"));
    say(thick, "npr:color", SdfValueTypeNames->Color3f, GfVec3f(0, 0, 1));
    say(thick, "npr:width", SdfValueTypeNames->Float, 6.0f);
    world.CreateRelationship(TfToken("npr:outline:style"), true).SetTargets({thick.GetPath()});
    result = viewport.render();
    bool isBlue = false;
    for (double x = 3.4; x < 4.2; x += 1.0 / kUnit)
        isBlue = isBlue || GfIsClose(colorAt(result, x, 0), GfVec3f(0, 0, 1), 1e-3);
    check(isBlue, "and its outline has the style that they are given");
}

void testHeat()
{
    const UsdStageRefPtr stage = newStage();
    const std::string file = write("fire.vdb", {ballGrid("density", 3.0), ballGrid("burn", 2.0, 900.0f)});
    const UsdVolVolume volume = addSmoke(stage, file);
    fill(volume.GetPrim());
    say(volume.GetPrim(), "npr:volume:hotColor", SdfValueTypeNames->Color3f, GfVec3f(1, 0, 1));
    // Thin enough to see into the middle.
    say(volume.GetPrim(), "npr:volume:strength", SdfValueTypeNames->Float, 0.4f);
    Viewport viewport(stage, kCamera);
    const Result cold = viewport.render();
    check(!GfIsClose(colorAt(cold, 0, 0), GfVec3f(1, 0, 1), 1e-3), "nothing is hot without a field for it");
    addField(volume, "temperature", file, "burn");
    const Result hot = viewport.render();
    check(GfIsClose(colorAt(hot, 0, 0), GfVec3f(1, 0, 1), 1e-3), "it is hot in the middle");
    bool isWhole = true;
    for (double y = -1.0; y <= 1.0; y += 1.0 / kUnit)
        for (double x = -1.0; x <= 1.0; x += 1.0 / kUnit)
            isWhole = isWhole && (std::hypot(x, y) > 1.0 || GfIsClose(colorAt(hot, x, y), GfVec3f(1, 0, 1), 1e-3));
    check(isWhole, "without the lines between light and shadow, which it covers");
    check(!GfIsClose(colorAt(hot, 2.4, 0), GfVec3f(1, 0, 1), 1e-3), "and not farther out");
}

// A material in MaterialX: smoke that scatters `on` of the light and swallows the rest, and light of a color for each
// unit of the field `flames`.
struct Burning
{
    explicit Burning(const UsdStageRefPtr& stage)
        : material(UsdShadeMaterial::Define(stage, SdfPath("/Burning"))), volume(node("Volume", "ND_volume")),
          vdf(node("Vdf", "ND_anisotropic_vdf")), edf(node("Edf", "ND_uniform_edf")),
          light(node("Light", "ND_multiply_color3FA")), flames(node("Flames", "ND_geompropvalue_float"))
    {
        const TfToken out("out");
        material.CreateOutput(TfToken("mtlx:volume"), SdfValueTypeNames->Token)
            .ConnectToSource(volume.CreateOutput(out, SdfValueTypeNames->Token));
        volume.CreateInput(TfToken("vdf"), SdfValueTypeNames->Token)
            .ConnectToSource(vdf.CreateOutput(out, SdfValueTypeNames->Token));
        volume.CreateInput(TfToken("edf"), SdfValueTypeNames->Token)
            .ConnectToSource(edf.CreateOutput(out, SdfValueTypeNames->Token));
        edf.CreateInput(TfToken("color"), SdfValueTypeNames->Color3f)
            .ConnectToSource(light.CreateOutput(out, SdfValueTypeNames->Color3f));
        light.CreateInput(TfToken("in2"), SdfValueTypeNames->Float)
            .ConnectToSource(flames.CreateOutput(out, SdfValueTypeNames->Float));
        flames.CreateInput(TfToken("geomprop"), SdfValueTypeNames->String).Set(std::string("flames"));
        setAlbedo(0.5f);
        setLight(GfVec3f(0, 0.01f, 0));
    }
    UsdShadeShader node(const char* name, const char* id) const
    {
        const UsdShadeShader made =
            UsdShadeShader::Define(material.GetPrim().GetStage(), material.GetPath().AppendChild(TfToken(name)));
        made.CreateIdAttr(VtValue(TfToken(id)));
        return made;
    }
    void setAlbedo(float on)
    {
        vdf.CreateInput(TfToken("scattering"), SdfValueTypeNames->Float3).Set(GfVec3f(on));
        vdf.CreateInput(TfToken("absorption"), SdfValueTypeNames->Float3).Set(GfVec3f(1.0f - on));
    }
    void setLight(const GfVec3f& color) { light.CreateInput(TfToken("in1"), SdfValueTypeNames->Color3f).Set(color); }

    UsdShadeMaterial material;
    UsdShadeShader volume, vdf, edf, light, flames;
};

void testMaterials()
{
    const UsdStageRefPtr stage = newStage();
    // What is hot elsewhere, and in another unit, is not what the material asks for.
    const std::string file =
        write("fire.vdb", {ballGrid("density", 3.0), ballGrid("flames", 1.6, 900.0f), ballGrid("degrees", 2.9, 5.0f)});
    const UsdVolVolume volume = addSmoke(stage, file);
    addField(volume, "temperature", file, "degrees");
    addField(volume, "flames", file, "flames");
    UsdPrim prim = volume.GetPrim();
    fill(prim);
    Burning burning(stage);
    Viewport viewport(stage, kCamera);
    // A place of the shadow and one of the light, beside the fire, and the fire.
    const auto shadow = [](const Result& result) { return colorAt(result, 1.6, -1.6); };
    const auto light = [](const Result& result) { return colorAt(result, -1.6, 1.6); };
    const auto isGray = [](const GfVec3f& c) { return isNear(c[0], c[1], 1e-3) && isNear(c[1], c[2], 1e-3); };
    const auto isGreen = [](const GfVec3f& c) { return c[1] > 0.7f && c[0] < 0.01f && c[2] < 0.01f; };
    const auto isBlue = [](const GfVec3f& c) { return c[2] > 0.7f && c[0] < 0.01f && c[1] < 0.01f; };
    const Result without = viewport.render();
    check(!isGray(light(without)), "without a material it has colors of its own");

    UsdShadeMaterialBindingAPI::Apply(prim).Bind(burning.material);
    const Result with = viewport.render();
    const float half = light(with)[0];
    check(isGray(light(with)) && isGray(shadow(with)) && isNear(half, 0.425, 1e-3) && shadow(with)[0] < 0.05f,
          "smoke is as light as its material is: " + std::to_string(half));
    check(isGreen(colorAt(with, 0, 0)), "and fire has the color of its light");
    const VtDictionary numbers =
        VtDictionaryGet<VtDictionary>(viewport.stats(), "volumeHottest", VtDefault = VtDictionary());
    check(numbers.empty(), "which needs no number to stay the same in every frame");
    burning.setAlbedo(0.9f);
    check(light(viewport.render())[0] > half + 0.2f, "it changes with the material");
    burning.setLight(GfVec3f(0, 0, 0.01f));
    check(isBlue(colorAt(viewport.render(), 0, 0)), "and so does the fire");
    burning.setLight(GfVec3f(0, 0, 1e-6f));
    check(isGray(colorAt(viewport.render(), 0, 0)), "which is none if there is next to no light");
    burning.setLight(GfVec3f(0, 0, 0.01f));

    // What the prims say wins, each for itself.
    const GfVec3f red(1, 0, 0), yellow(1, 1, 0);
    say(prim, "npr:volume:colors", SdfValueTypeNames->Color3fArray, VtVec3fArray{red});
    Result result = viewport.render();
    check(GfIsClose(light(result), red, 1e-3) && isBlue(colorAt(result, 0, 0)), "a volume can say what its smoke has");
    say(prim, "npr:volume:heatColors", SdfValueTypeNames->Color3fArray, VtVec3fArray{yellow});
    check(GfIsClose(colorAt(viewport.render(), 0, 0), yellow, 1e-3), "and its fire");
    const auto from = [&](const char* source) {
        say(prim, "npr:volume:colorsFrom", SdfValueTypeNames->Token, TfToken(source));
        return viewport.render();
    };
    result = from("material");
    check(isGray(light(result)) && isBlue(colorAt(result, 0, 0)), "unless it wants those of the material");
    result = from("colors");
    check(GfIsClose(light(result), yellow, 1e-3) && GfIsClose(colorAt(result, 0, 0), yellow, 1e-3),
          "or none of them, and what is hot goes by the temperature again");
    prim.RemoveProperty(TfToken("npr:volume:colors"));
    prim.RemoveProperty(TfToken("npr:volume:heatColors"));
    check(viewport.render().color == without.color, "it is as without a material then");

    // What can't be read leaves the colors as they are without it, and the rest is still that of the material.
    from("material");
    burning.light.GetIdAttr().Set(TfToken("ND_noise3d_color3FA"));
    result = viewport.render();
    check(GfIsClose(colorAt(result, 0, 0), GfVec3f(1, 0.75f, 0.35f), 1e-3), "fire that can't be read is the usual one");

    // Colors by degrees.
    UsdShadeShader hot = burning.node("Hot", "ND_blackbody");
    hot.CreateInput(TfToken("temperature"), SdfValueTypeNames->Float)
        .ConnectToSource(burning.flames.CreateOutput(TfToken("out"), SdfValueTypeNames->Float));
    burning.edf.GetInput(TfToken("color"))
        .ConnectToSource(hot.CreateOutput(TfToken("out"), SdfValueTypeNames->Color3f));
    const GfVec3f ember = colorAt(viewport.render(), 0, 0);
    check(ember[0] > 0.7f && ember[0] > 1.2f * ember[1] && ember[1] > 1.2f * ember[2], "a black body has those of fire");
}

void testHiding()
{
    const UsdStageRefPtr stage = newStage();
    const UsdVolVolume volume = addSmoke(stage, write("ball.vdb", {ballGrid("density", 3.0)}));
    // Its middle edge is a line that runs through the picture.
    const UsdGeomMesh panel = addPanel(stage, "/World/Panel", 4.5f, 0.0f);
    setPairs(panel, "npr:forcedEdges", VtIntArray{1, 4});
    UsdGeomXformCommonAPI(panel).SetTranslate(GfVec3d(0, 0, -5));
    Viewport viewport(stage, kCamera);
    const Result behind = viewport.render();
    check(around(behind, 0.0, 0.0) < 0.05f && around(behind, 0.0, 4.0) > 0.7f, "smoke hides the line behind it");
    UsdGeomXformCommonAPI(panel).SetTranslate(GfVec3d(0, 0, 5));
    const Result before = viewport.render();
    check(around(before, 0.0, 0.0) > 0.7f && around(before, 2.8, 0.0, 6) < 0.05f, "and a surface hides smoke");

    UsdGeomXformCommonAPI(panel).SetTranslate(GfVec3d(0, 0, -5));
    say(volume.GetPrim(), "npr:volume:strength", SdfValueTypeNames->Float, 1e-4f);
    check(around(viewport.render(), 0.0, 0.0) > 0.7f, "thin smoke hides nothing");
    volume.GetPrim().RemoveProperty(TfToken("npr:volume:strength"));

    // Marks on a surface as well.
    say(panel.GetPrim(), "npr:marks", SdfValueTypeNames->Token, TfToken("engraving"));
    const auto inkWithin = [](const Result& result, int from, int to) {
        int count = 0;
        for (int y = 95; y < 105; ++y)
            for (int x = from; x < to; ++x)
                count += result.color[4 * at(x, y) + 3] > 0.5f;
        return count;
    };
    const Result marked = viewport.render();
    check(viewport.stat("surfaceMarks") > 5 && inkWithin(marked, 80, 98) == 0 && inkWithin(marked, 12, 35) > 20,
          "smoke hides marks behind it: " + std::to_string(inkWithin(marked, 80, 98)) + ", " +
              std::to_string(inkWithin(marked, 12, 35)));
    panel.GetPrim().RemoveProperty(TfToken("npr:marks"));

    // The number that a picture found for itself makes the same one.
    const Result found = viewport.render();
    const VtDictionary stats = viewport.stats();
    const VtDictionary strengths = VtDictionaryGet<VtDictionary>(stats, "volumeStrengths", VtDefault = VtDictionary());
    const double strength = VtDictionaryGet<double>(strengths, kSmoke.GetString(), VtDefault = 0.0);
    check(strength > 0.0, "the renderer says how much its smoke hides: " + std::to_string(strength));
    say(volume.GetPrim(), "npr:volume:strength", SdfValueTypeNames->Float, float(strength));
    const Result held = viewport.render();
    float most = 0.0f;
    for (size_t i = 0; i < held.color.size(); ++i)
        most = std::max(most, std::abs(held.color[i] - found.color[i]));
    check(most < 0.01f, "with that number the picture is the same: " + std::to_string(most));
}

void testFiles()
{
    const UsdStageRefPtr stage = newStage();
    const UsdVolVolume volume = addSmoke(stage, write("small.vdb", {ballGrid("density", 1.5)}));
    const std::string little = (folder / "small.vdb").generic_string();
    const std::string big = write("large.vdb", {ballGrid("density", 3.5)});
    const UsdAttribute path = UsdVolOpenVDBAsset(stage->GetPrimAtPath(kSmoke.AppendChild(TfToken("density"))))
                                  .GetFilePathAttr();
    Viewport viewport(stage, kCamera);
    const double first = radiusOf(viewport.render());
    path.Set(SdfAssetPath(big));
    const double second = radiusOf(viewport.render());
    check(first > 0.9 && second > first + 1.5, "another file is another picture");
    // Another volume, and one that is gone.
    addSmoke(stage, little, SdfPath("/World/Other"));
    viewport.render();
    check(viewport.stat("volumes") == 2, "another volume comes");
    path.Set(SdfAssetPath(little));
    check(isNear(radiusOf(viewport.render()), first, 1e-6), "and the first one changes again");
    stage->RemovePrim(SdfPath("/World/Other"));
    viewport.render();
    check(viewport.stat("volumes") == 1, "one goes");

    path.Set(SdfAssetPath(little), 1.0);
    path.Set(SdfAssetPath(big), 2.0);
    viewport.setFrame(1.0);
    check(isNear(radiusOf(viewport.render()), first, 1e-6), "a sequence of files at one frame");
    viewport.setFrame(2.0);
    check(isNear(radiusOf(viewport.render()), second, 1e-6), "and at another");
    viewport.setFrame(1.0);
    check(isNear(radiusOf(viewport.render()), first, 1e-6), "and back");
}

void testFrames()
{
    // A puff beside the ball that is there in one frame only.
    const UsdStageRefPtr stage = newStage();
    const std::string ball = write("ball.vdb", {ballGrid("density", 2.0), ballGrid("heat", 1.5, 100.0f)});
    const openvdb::FloatGrid::Ptr both = ballGrid("density", 2.0), puff = ballGrid("puff", 1.0);
    for (auto voxel = puff->cbeginValueOn(); voxel; ++voxel)
        both->tree().setValue(voxel.getCoord().offsetBy(35, 0, 0), *voxel);
    const std::string more = write("more.vdb", {both, ballGrid("heat", 1.5, 400.0f)});
    const UsdVolVolume volume = addSmoke(stage, ball);
    const UsdVolOpenVDBAsset density(stage->GetPrimAtPath(kSmoke.AppendChild(TfToken("density"))));
    const UsdVolOpenVDBAsset heat = addField(volume, "heat", ball, "heat");
    for (const UsdVolOpenVDBAsset& field : {density, heat})
        for (int frame = 1; frame <= 5; ++frame)
            field.GetFilePathAttr().Set(SdfAssetPath(frame == 3 ? more : ball), double(frame));
    const UsdPrim prim = volume.GetPrim();
    fill(prim);
    say(prim, "npr:volume:strength", SdfValueTypeNames->Float, 2.0f);
    Viewport viewport(stage, kCamera);
    viewport.setFrame(3.0);
    check(around(viewport.render(), 3.5, 0.0, 0) > 0.9f, "a frame by itself has all of its smoke");
    const auto hottest = [&] {
        const VtDictionary stats = viewport.stats();
        const VtDictionary all = VtDictionaryGet<VtDictionary>(stats, "volumeHottest", VtDefault = VtDictionary());
        return VtDictionaryGet<double>(all, kSmoke.GetString(), VtDefault = 0.0);
    };
    check(isNear(hottest(), 400.0, 1.0), "the renderer says how hot it is: " + std::to_string(hottest()));
    // The same for a plugin of the host, in a file.
    const fs::path numbers = folder / "numbers.json";
    fs::remove(numbers);  // of the last run
    check(viewport.invoke("writeVolumes", {{"file", VtValue(numbers.generic_string())}}), "it writes that to a file");
    std::ifstream written(numbers);
    const JsValue said = JsParseStream(written);
    const auto in = [](const JsValue& all, const std::string& key) {
        const JsObject object = all.IsObject() ? all.GetJsObject() : JsObject();
        const auto found = object.find(key);
        return found == object.end() ? JsValue() : found->second;
    };
    const JsValue own = in(in(said, "volumes"), kSmoke.GetString());
    check(in(own, "strength").IsReal() && in(own, "strength").GetReal() == 2.0, "with the strength");
    check(in(own, "hottest").IsReal() && in(own, "hottest").GetReal() == hottest(), "and the heat");
    check(!viewport.invoke("writeVolumes"), "which it needs the name of");
    check(!viewport.invoke("writeVolumes", {{"file", VtValue((numbers / "x.json").generic_string())}}),
          "and says when it can't");
    say(prim, "npr:volume:hottest", SdfValueTypeNames->Float, 100.0f);
    viewport.render();
    check(hottest() == 100.0, "or takes the number it is given");

    say(prim, "npr:volume:frames", SdfValueTypeNames->Int, 3);
    const Result third = viewport.render();
    check(around(third, 3.5, 0.0, 0) == 0.0f && around(third, 0.0, 0.0, 0) > 0.99f,
          "with those beside it what is there once is gone");
    viewport.setFrame(2.0);
    const Result second = viewport.render();
    check(around(second, 3.5, 0.0, 0) == 0.0f, "and does not come a frame early");
    viewport.setFrame(5.0);
    check(around(viewport.render(), 0.0, 0.0, 0) > 0.99f, "the last frame has none after it");
    viewport.setFrame(3.0);
    check(viewport.render().color == third.color, "a frame is the same whichever one was before it");
}

void testStrokes()
{
    // A ball whose smoke goes up, half a unit a frame.
    const openvdb::FloatGrid::Ptr ball = ballGrid("density", 3.0);
    const openvdb::Vec3fGrid::Ptr up = openvdb::Vec3fGrid::create(openvdb::Vec3f(0.0f));
    up->setName("vel");
    up->setTransform(ball->transform().copy());
    up->fill(openvdb::CoordBBox(openvdb::Coord(-40), openvdb::Coord(40)), openvdb::Vec3f(0.0f, 6.0f, 0.0f));
    openvdb::GridPtrVec grids = {ball, up};
    const std::string file = write("stream.vdb", grids);
    const fs::path places = folder / "kept" / "stream.places";
    fs::remove(places);  // of the last run
    // From a file, as paths go from where that is.
    const auto open = [&](bool flows, bool keeps) {
        const UsdStageRefPtr stage = newStage();
        stage->SetTimeCodesPerSecond(12.0);
        const UsdVolVolume volume = addSmoke(stage, file);
        if (flows)
            addField(volume, "vel", file, "vel");
        const UsdPrim prim = volume.GetPrim();
        say(prim, "npr:volume:fill", SdfValueTypeNames->Token, TfToken("strokes"));
        say(prim, "npr:volume:strength", SdfValueTypeNames->Float, 2.0f);
        if (keeps)
            say(prim, "npr:volume:places", SdfValueTypeNames->Asset, SdfAssetPath("./kept/stream.places"));
        const char* const own = flows ? (keeps ? "both.usda" : "flows.usda") : (keeps ? "keeps.usda" : "none.usda");
        const std::string name = (folder / own).generic_string();
        stage->GetRootLayer()->Export(name);
        return UsdStage::Open(name);
    };
    const auto changed = [](const Result& a, const Result& b) {
        size_t count = 0;
        for (size_t i = 0; i < a.color.size(); ++i)
            count += std::abs(a.color[i] - b.color[i]) > 0.05f;
        return count;
    };
    std::vector<Result> inOrder;
    {
        Viewport looking(open(true, true), kCamera);
        for (const double frame : {1.0, 2.0})
        {
            looking.setFrame(frame);
            looking.render();
        }
        check(looking.stat("volumeStrokes") > 20 && looking.stat("volumesAnew") == 0,
              "a frame goes on from the one before");
        check(!fs::exists(places), "a viewport writes no file");
        looking.setFrame(1.5);
        looking.render();
        check(looking.stat("volumesAnew") == 1, "and one that nobody has drawn begins anew");

        Viewport viewport(open(true, true), kCamera);
        viewport.set("enableInteractive", VtValue(false));
        for (int frame = 1; frame <= 4; ++frame)
        {
            viewport.setFrame(frame);
            inOrder.push_back(viewport.render());
        }
        const int fresh = viewport.stat("volumeStrokesNew");
        check(fresh > 0 && fresh < viewport.stat("volumeStrokes"),
              "some strokes are new and others are not");
        check(fs::exists(places), "a host that renders for good writes it, beside the stage");
        check(changed(inOrder[0], inOrder[1]) > 100, "strokes move");
    }
    {
        Viewport viewport(open(true, true), kCamera);
        for (const int frame : {4, 2, 3})
        {
            viewport.setFrame(frame);
            check(viewport.render().color == inOrder[size_t(frame - 1)].color,
                  "frame " + std::to_string(frame) + " by itself is the same");
        }
    }
    {
        Viewport viewport(open(false, false), kCamera);
        viewport.setFrame(4.0);
        check(changed(viewport.render(), inOrder[3]) > 100, "without the file it is not");
        viewport.setFrame(5.0);
        viewport.render();
        check(viewport.stat("volumeStrokesNew") * 5 < viewport.stat("volumeStrokes"),
              "without a velocity strokes stay: " + std::to_string(viewport.stat("volumeStrokesNew")) + " of " +
                  std::to_string(viewport.stat("volumeStrokes")) + " are new");
    }
    {
        // What a grid with one number for each voxel says is no way to go.
        const UsdStageRefPtr stage = open(false, false);
        addField(UsdVolVolume(stage->GetPrimAtPath(kSmoke)), "vel", file, "density");
        Viewport viewport(stage, kCamera);
        check(around(viewport.render(), 0.0, 0.0, 0) > 0.99f, "smoke is there without a velocity that fits");
    }
}

void testGrids()
{
    const UsdStageRefPtr stage = newStage();
    // The first is no number for each voxel. Two have the same name.
    const openvdb::Vec3fGrid::Ptr flow = openvdb::Vec3fGrid::create();
    flow->setName("vel");
    flow->tree().setValue(openvdb::Coord(0, 0, 0), openvdb::Vec3f(1, 0, 0));
    const std::string file =
        write("many.vdb", {flow, ballGrid("a", 1.5), ballGrid("b", 2.5, 70.0f), ballGrid("a", 3.5)});
    const UsdVolVolume volume = UsdVolVolume::Define(stage, kSmoke);
    const UsdVolOpenVDBAsset field = addField(volume, "smoke", file, "b");
    Viewport viewport(stage, kCamera);
    const double b = radiusOf(viewport.render());
    check(b > 1.9 && b < 2.6, "a field of any name is the smoke if it is the only one: " + std::to_string(b));
    field.GetFieldNameAttr().Set(TfToken("a"));
    const double a = radiusOf(viewport.render());
    check(a > 0.9 && a < 1.6, "the first grid of a name: " + std::to_string(a));
    field.CreateFieldIndexAttr().Set(1);
    const double other = radiusOf(viewport.render());
    check(other > 2.9 && other < 3.6, "and the second one: " + std::to_string(other));

    // In larger steps it is nearly the same.
    say(volume.GetPrim(), "npr:volume:resolution", SdfValueTypeNames->Int, 24);
    const double coarse = radiusOf(viewport.render());
    check(isNear(coarse, other, 0.25), "a coarser one is as large: " + std::to_string(coarse));
    volume.GetPrim().RemoveProperty(TfToken("npr:volume:resolution"));

    // A distance to a surface instead of smoke.
    const openvdb::FloatGrid::Ptr ball =
        openvdb::tools::createLevelSetSphere<openvdb::FloatGrid>(2.0f, openvdb::Vec3f(0.0f), 0.1f);
    ball->setName("surface");
    field.GetFilePathAttr().Set(SdfAssetPath(write("surface.vdb", {ball})));
    field.GetFieldNameAttr().Set(TfToken("surface"));
    field.GetFieldIndexAttr().Set(0);
    const double surface = radiusOf(viewport.render());
    check(isNear(surface, 2.0, 0.2), "a level set is as large as its surface: " + std::to_string(surface));
}

void testBroken()
{
    const UsdStageRefPtr stage = newStage();
    const UsdVolVolume volume = addSmoke(stage, (folder / "missing.vdb").generic_string());
    addPanel(stage, "/World/Panel", 4.0f, 0.0f);
    const UsdVolOpenVDBAsset field(stage->GetPrimAtPath(kSmoke.AppendChild(TfToken("density"))));
    Viewport viewport(stage, kCamera);
    const std::vector<float> plain = viewport.render().color;
    check(viewport.stat("volumes") == 0, "a missing file is no smoke");
    const auto isNothing = [&](const std::string& file, const char* what) {
        field.GetFilePathAttr().Set(SdfAssetPath(file));
        check(viewport.render().color == plain && viewport.stat("volumes") == 0, what);
    };
    const std::string text = (folder / "text.vdb").generic_string();
    std::ofstream(text) << "This is no volume, but a text that is long enough to be read as something.";
    isNothing(text, "nor is a file of something else");
    const std::string whole = write("whole.vdb", {ballGrid("density", 3.0)});
    std::ifstream in(whole, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    // Wherever a copy of it has stopped, also just before its end.
    const size_t all = bytes.size();
    for (const size_t count : {size_t(60), size_t(300), size_t(600), all / 50, all / 10, all / 4, all / 2, all * 3 / 4,
                               all - 1})
    {
        const std::string part = (folder / ("part" + std::to_string(count) + ".vdb")).generic_string();
        std::ofstream(part, std::ios::binary) << bytes.substr(0, count);
        isNothing(part, ("nor are the first " + std::to_string(count) + " bytes of a file").c_str());
    }
    isNothing(write("other.vdb", {ballGrid("other", 3.0)}), "nor one without the grid");
    const openvdb::FloatGrid::Ptr empty = openvdb::FloatGrid::create(0.0f);
    empty->setName("density");
    isNothing(write("empty.vdb", {empty}), "nor an empty grid");
    isNothing("", "nor no file at all");
    field.GetFilePathAttr().Set(SdfAssetPath(whole));
    viewport.render();
    check(viewport.stat("volumes") == 1, "and after all of them a whole one is there");
    volume.GetPrim().GetRelationship(TfToken("field:density")).SetTargets({SdfPath("/World/Panel")});
    check(viewport.render().color == plain, "a field that is none is no smoke");
}

void testInstances()
{
    const UsdStageRefPtr stage = newStage();
    const std::string file = write("ball.vdb", {ballGrid("density", 1.0)});
    const UsdGeomPointInstancer instancer = UsdGeomPointInstancer::Define(stage, SdfPath("/World/Many"));
    const SdfPath prototype("/World/Many/Prototypes/Smoke");
    fill(addSmoke(stage, file, prototype).GetPrim());
    instancer.CreatePrototypesRel().SetTargets({prototype});
    instancer.CreateProtoIndicesAttr().Set(VtIntArray{0, 0, 0});
    instancer.CreatePositionsAttr().Set(VtVec3fArray{GfVec3f(-3, 0, 0), GfVec3f(0, 0, 0), GfVec3f(3, 0, 0)});
    // And two native ones.
    const UsdPrim source = stage->CreateClassPrim(SdfPath("/_Puff"));
    fill(addSmoke(stage, file, SdfPath("/_Puff/Smoke")).GetPrim());
    for (const char* const name : {"/World/Left", "/World/Right"})
    {
        const UsdGeomXform place = UsdGeomXform::Define(stage, SdfPath(name));
        place.GetPrim().GetReferences().AddInternalReference(source.GetPath());
        place.GetPrim().SetInstanceable(true);
        UsdGeomXformCommonAPI(place).SetTranslate(GfVec3d(std::string(name) == "/World/Left" ? -3 : 3, 3, 0));
    }
    Viewport viewport(stage, kCamera);
    const Result result = viewport.render();
    check(viewport.stat("volumes") == 5, "there are five: " + std::to_string(viewport.stat("volumes")));
    for (const GfVec2d& place : {GfVec2d(-3, 0), GfVec2d(0, 0), GfVec2d(3, 0), GfVec2d(-3, 3), GfVec2d(3, 3)})
        check(around(result, place[0], place[1], 0) > 0.99f,
              "one is at " + std::to_string(int(place[0])) + ", " + std::to_string(int(place[1])));
    check(around(result, 0, 3) == 0.0f, "and none elsewhere");
    check(result.instanceId[at(kMiddle, kMiddle)] == 1 && result.instanceId[at(kMiddle + 3 * kUnit, kMiddle)] == 2,
          "each has its number");
}

void testEdits()
{
    const UsdStageRefPtr stage = newStage();
    const UsdVolVolume volume = addSmoke(stage, write("ball.vdb", {ballGrid("density", 3.0)}));
    Viewport viewport(stage, kCamera);
    const std::vector<float> plain = viewport.render().color;
    volume.CreateVisibilityAttr().Set(UsdGeomTokens->invisible);
    check(around(viewport.render(), 0, 0, 90) == 0.0f, "one that is not visible is not drawn");
    volume.GetVisibilityAttr().Set(UsdGeomTokens->inherited);
    check(viewport.render().color == plain, "until it is again");
    volume.CreatePurposeAttr().Set(UsdGeomTokens->guide);
    check(around(viewport.render(), 0, 0, 90) == 0.0f, "nor is a guide");
    volume.GetPurposeAttr().Set(UsdGeomTokens->default_);
    check(viewport.render().color == plain, "but anything else is");
    stage->RemovePrim(volume.GetPath());
    check(around(viewport.render(), 0, 0, 90) == 0.0f, "one that is removed is gone");
}

// The warnings that are given while it exists.
class Warnings : public TfDiagnosticMgr::Delegate
{
public:
    Warnings() { TfDiagnosticMgr::GetInstance().AddDelegate(this); }
    ~Warnings() override { TfDiagnosticMgr::GetInstance().RemoveDelegate(this); }
    void IssueError(const TfError&) override {}
    void IssueFatalError(const TfCallContext&, const std::string&) override {}
    void IssueStatus(const TfStatus&) override {}
    void IssueWarning(const TfWarning& warning) override
    {
        const std::lock_guard<std::mutex> lock(_mutex);
        _all += warning.GetCommentary() + "\n";
    }
    std::string take()
    {
        const std::lock_guard<std::mutex> lock(_mutex);
        return std::exchange(_all, std::string());
    }

private:
    std::mutex _mutex;
    std::string _all;
};

size_t changedIn(const Result& a, const Result& b)
{
    size_t count = 0;
    for (size_t i = 0; i < a.color.size(); ++i)
        count += std::abs(a.color[i] - b.color[i]) > 0.05f;
    return count;
}

// Every look that comes with the renderer, on a ball that is hot inside.
void testPresets()
{
    const std::string file = write("fire.vdb", {ballGrid("density", 3.0), ballGrid("temperature", 2.0)});
    const UsdStageRefPtr presets = UsdStage::Open(std::string(USDCC_NPR_STYLES) + "/volumes.usda");
    check(bool(presets), "there are looks for volumes");
    if (!presets)
        return;
    Warnings warnings;
    size_t count = 0;
    std::vector<std::pair<std::string, Result>> seen;
    for (const UsdPrim& preset : presets->GetPseudoRoot().GetChildren())
    {
        if (!preset.GetChild(TfToken("LineStyles")))
            continue;
        const std::string name = preset.GetName().GetString();
        const UsdStageRefPtr stage = newStage();
        const UsdVolVolume volume = addSmoke(stage, file);
        addField(volume, "temperature", file, "temperature");
        volume.GetPrim().GetReferences().AddReference(presets->GetRootLayer()->GetIdentifier(), preset.GetPath());
        const Result result = Viewport(stage, kCamera).render();
        float most = 0.0f;
        for (size_t i = 3; i < result.color.size(); i += 4)
            most = std::max(most, result.color[i]);
        // Mist by itself is bare paper.
        check(name == "Mist" ? most == 0.0f : most > 0.5f, name + (name == "Mist" ? " shows nothing" : " shows smoke"));
        for (const auto& [other, picture] : seen)
            check(changedIn(result, picture) > 200, "  it is not " + other);
        seen.emplace_back(name, result);
        ++count;
    }
    check(count == 17, std::to_string(count) + " of them");
    const std::string said = warnings.take();
    check(said.empty(), "and the renderer has nothing to say: " + said);
}

void testMarks()
{
    const UsdStageRefPtr stage = newStage();
    const std::string file = write("ball.vdb", {ballGrid("density", 3.0)});
    const UsdPrim world = UsdGeomXform::Define(stage, SdfPath("/World")).GetPrim();
    const UsdPrim prim = addSmoke(stage, file).GetPrim();
    Viewport viewport(stage, kCamera);
    const Result plain = viewport.render();
    check(viewport.stat("volumeMarks") == 0, "no marks without being asked for");
    say(world, "npr:volume:marks", SdfValueTypeNames->Token, TfToken("engraving"));
    const Result engraved = viewport.render();
    check(viewport.stat("volumeMarks") > 5 && changedIn(engraved, plain) > 500, "what a parent says goes for marks");

    // Their pen, from the prim above or its own.
    const auto penOf = [&](const char* path, const GfVec3f& color) {
        const UsdPrim pen = stage->DefinePrim(SdfPath(path), TfToken("LineStyle"));
        say(pen, "npr:color", SdfValueTypeNames->Color3f, color);
        return pen.GetPath();
    };
    const auto hasColor = [&](const Result& result, const GfVec3f& color) {
        for (double x = 0.5; x < 1.8; x += 1.0 / kUnit)
            for (double y = 0.5; y < 1.8; y += 1.0 / kUnit)
                if (around(result, x, -y, 0) > 0.95f && GfIsClose(colorAt(result, x, -y), color, 0.05))
                    return true;
        return false;
    };
    const GfVec3f red(1, 0, 0), blue(0, 0, 1);
    const TfToken marksStyle("npr:volume:marks:style");
    world.CreateRelationship(marksStyle, true).SetTargets({penOf("/Styles/Red", red)});
    check(hasColor(viewport.render(), red), "they have the style that the parent gives them");
    prim.CreateRelationship(marksStyle, true).SetTargets({penOf("/Styles/Blue", blue)});
    check(hasColor(viewport.render(), blue), "or their own");
    say(stage->GetPrimAtPath(SdfPath("/Styles/Blue")), "npr:color", SdfValueTypeNames->Color3f, red);
    check(hasColor(viewport.render(), red), "which can be edited");

    // Each number and word does something.
    const auto changes = [&](const char* name, const SdfValueTypeName& type, const auto& value) {
        const Result before = viewport.render();
        say(prim, name, type, value);
        const Result after = viewport.render();
        check(changedIn(before, after) > 30, std::string(name) + " changes it: " + std::to_string(changedIn(before, after)));
    };
    changes("npr:volume:marks:spacing", SdfValueTypeNames->Float, 14.0f);
    changes("npr:volume:marks:angle", SdfValueTypeNames->Float, 60.0f);
    changes("npr:volume:marks:bend", SdfValueTypeNames->Float, 1.0f);
    changes("npr:volume:marks:pattern", SdfValueTypeNames->Token, TfToken("crossed"));
    changes("npr:volume:marks:tone", SdfValueTypeNames->Token, TfToken("light"));
    changes("npr:volume:marks", SdfValueTypeNames->Token, TfToken("contours"));
    changes("npr:volume:marks:lightColor", SdfValueTypeNames->Color3f, GfVec3f(0, 1, 0));
    changes("npr:volume:calm", SdfValueTypeNames->Float, 30.0f);
    changes("npr:volume:lost", SdfValueTypeNames->Float, 0.6f);
    changes("npr:volume:fill", SdfValueTypeNames->Token, TfToken("shapes"));
    changes("npr:volume:edge", SdfValueTypeNames->Token, TfToken("scalloped"));
    changes("npr:volume:edge:size", SdfValueTypeNames->Float, 12.0f);
    changes("npr:volume:edge:amount", SdfValueTypeNames->Float, 1.0f);
    changes("npr:volume:fill", SdfValueTypeNames->Token, TfToken("facets"));
    changes("npr:volume:facetSize", SdfValueTypeNames->Float, 15.0f);
    changes("npr:volume:fill", SdfValueTypeNames->Token, TfToken("layers"));
    // Without the blur, which makes one layer of so small a ball, and on colors that are not dark by themselves.
    say(prim, "npr:volume:calm", SdfValueTypeNames->Float, 0.0f);
    say(prim, "npr:volume:colors", SdfValueTypeNames->Color3fArray,
        VtVec3fArray{GfVec3f(0.5f), GfVec3f(0.6f), GfVec3f(0.7f), GfVec3f(0.8f)});
    changes("npr:volume:shadow", SdfValueTypeNames->Float, 10.0f);

    // Words that mean nothing are as if they were not there, and what is out of bounds breaks nothing.
    Warnings warnings;
    const Result before = viewport.render();
    say(prim, "npr:volume:edge", SdfValueTypeNames->Token, TfToken("zigzag"));
    viewport.render();
    check(warnings.take().find("zigzag") != std::string::npos, "an unknown word is told");
    for (const float wrong : {-5.0f, 0.0f, 1e9f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()})
        for (const char* const marks : {"engraving", "hatching", "dots", "ribbons", "contours"})
        {
            say(prim, "npr:volume:marks", SdfValueTypeNames->Token, TfToken(marks));
            for (const char* const name : {"npr:volume:marks:spacing", "npr:volume:marks:angle", "npr:volume:marks:bend",
                                           "npr:volume:edge:size", "npr:volume:edge:amount", "npr:volume:facetSize",
                                           "npr:volume:calm", "npr:volume:shadow", "npr:volume:lost"})
                say(prim, name, SdfValueTypeNames->Float, wrong);
            const Result result = viewport.render();
            bool isFinite = true;
            for (const float value : result.color)
                isFinite = isFinite && std::isfinite(value);
            check(isFinite, std::string(marks) + " with " + std::to_string(wrong) + ", " + std::to_string(result.seconds) + " s");
        }
}

// Ribbons and flames go with the smoke, if it says where it goes.
void testFlows()
{
    const openvdb::FloatGrid::Ptr ball = ballGrid("density", 3.0);
    const auto stream = [&](const openvdb::Vec3f& way) {
        const openvdb::Vec3fGrid::Ptr grid = openvdb::Vec3fGrid::create(openvdb::Vec3f(0.0f));
        grid->setName("vel");
        grid->setTransform(ball->transform().copy());
        grid->fill(openvdb::CoordBBox(openvdb::Coord(-40), openvdb::Coord(40)), way);
        return grid;
    };
    const std::string up = write("up.vdb", {ball, stream(openvdb::Vec3f(0.0f, 6.0f, 0.0f))});
    const std::string right = write("right.vdb", {ball, stream(openvdb::Vec3f(6.0f, 0.0f, 0.0f))});
    for (const char* const kind : {"ribbons", "tongues", "engraving"})
    {
        const auto pictureOf = [&](const std::string& file) {
            const UsdStageRefPtr stage = newStage();
            const UsdVolVolume volume = addSmoke(stage, file);
            addField(volume, "vel", file, "vel");
            fill(volume.GetPrim());
            say(volume.GetPrim(), "npr:volume:strength", SdfValueTypeNames->Float, 2.0f);
            const bool isEdge = kind == std::string("tongues");
            say(volume.GetPrim(), isEdge ? "npr:volume:edge" : "npr:volume:marks", SdfValueTypeNames->Token, TfToken(kind));
            return Viewport(stage, kCamera).render();
        };
        const size_t changed = changedIn(pictureOf(up), pictureOf(right));
        if (kind == std::string("engraving"))
            check(changed == 0, "engraved lines do not care where smoke goes");
        else
            check(changed > 300, std::string(kind) + " go with the smoke: " + std::to_string(changed));
    }
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc < 4)
        return 2;
    const std::string name = argv[1];
    method = argv[2];
    folder = argv[3];
    fs::create_directories(folder);
    openvdb::initialize();
    const std::map<std::string, std::function<void()>> cases = {
        {"outlines", testOutlines}, {"shapes", testShapes},       {"inheritance", testInheritance},
        {"heat", testHeat},         {"materials", testMaterials}, {"hiding", testHiding},       {"files", testFiles},
        {"grids", testGrids},       {"broken", testBroken},       {"instances", testInstances},
        {"edits", testEdits},       {"frames", testFrames}, {"strokes", testStrokes},
        {"presets", testPresets},   {"marks", testMarks},   {"flows", testFlows}};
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
