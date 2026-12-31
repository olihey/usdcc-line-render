// How long pictures take. tools/compare_speed.py runs it with several builds of the renderer and compares them.
//
//   render_benchmark [--steps N] [case ...]
//
// It draws with the renderer that PXR_PLUGINPATH_NAME leads to, which may be of another build. A case is a scene, and
// after a colon the mode of a full-frame style, or `objects` for two styles that half of the objects have. For each
// picture it prints a line "case;step;milliseconds;hash of the colors". Cases with a style need usdcc Render, and are
// left out without it.
#include "viewport.h"

#include <pxr/base/tf/hash.h>
#include <pxr/imaging/hd/rendererPluginRegistry.h>
#include <pxr/usd/usd/relationship.h>
#include <pxr/usd/usdGeom/cube.h>
#include <pxr/usd/usdGeom/pointInstancer.h>
#include <pxr/usd/usdLux/distantLight.h>
#include <pxr/usd/usdLux/domeLight.h>
#ifdef USDCC_NPR_WITH_OPENVDB
#include <pxr/usd/usdVol/openVDBAsset.h>
#include <pxr/usd/usdVol/volume.h>

#include <openvdb/openvdb.h>
#include <openvdb/tools/LevelSetSphere.h>
#include <openvdb/tools/LevelSetUtil.h>
#endif

#include <cstdlib>
#include <cstring>
#include <iostream>

namespace {

constexpr double kPi = 3.14159265358979323846;
const SdfPath kCamera("/Camera");
const char* const kCases[] = {"meshes",    "dense", "prims",         "instances",
#ifdef USDCC_NPR_WITH_OPENVDB
                              "smoke",
#endif
                              "meshes:watercolor", "meshes:pixel", "meshes:objects"};

// A lumpy ball of 2 * `rows` * `rows` faces.
UsdGeomMesh addBall(const UsdStageRefPtr& stage, const SdfPath& path, int rows, double radius)
{
    VtVec3fArray points;
    VtIntArray counts, indices;
    const int columns = 2 * rows;
    for (int i = 0; i <= rows; ++i)
        for (int j = 0; j < columns; ++j)
        {
            const double down = kPi * i / rows, around = kPi * j / rows;
            const double r = radius * (1.0 + 0.12 * std::sin(5.0 * around) * std::sin(4.0 * down));
            points.push_back(GfVec3f(GfVec3d(std::sin(down) * std::cos(around), std::cos(down),
                                             std::sin(down) * std::sin(around)) * r));
        }
    for (int i = 0; i < rows; ++i)
        for (int j = 0; j < columns; ++j)
        {
            const int next = (j + 1) % columns;
            counts.push_back(4);
            const int row = i * columns, below = row + columns;
            for (const int index : {row + j, row + next, below + next, below + j})
                indices.push_back(index);
        }
    const UsdGeomMesh mesh = UsdGeomMesh::Define(stage, path);
    mesh.CreatePointsAttr().Set(points);
    mesh.CreateFaceVertexCountsAttr().Set(counts);
    mesh.CreateFaceVertexIndicesAttr().Set(indices);
    mesh.CreateSubdivisionSchemeAttr().Set(UsdGeomTokens->none);
    mesh.CreateDisplayColorAttr().Set(VtVec3fArray{GfVec3f(0.7f, 0.35f, 0.2f)});
    return mesh;
}

SdfPath objectPath(int i) { return SdfPath("/World/Object" + std::to_string(i)); }

// Where the object of a number is in a square of them on the ground.
GfVec3d placeOf(int i, int side, double space)
{
    return GfVec3d((i % side - side / 2.0) * space, 0.0, (i / side - side / 2.0) * space);
}

UsdStageRefPtr makeScene(const std::string& name)
{
    const UsdStageRefPtr stage = UsdStage::CreateInMemory();
    const UsdGeomCamera camera = UsdGeomCamera::Define(stage, kCamera);
    camera.CreateFocalLengthAttr().Set(35.0f);
    camera.CreateHorizontalApertureAttr().Set(24.0f);
    camera.CreateVerticalApertureAttr().Set(24.0f);
    camera.CreateClippingRangeAttr().Set(GfVec2f(0.1f, 1000.0f));
    UsdGeomXformCommonAPI(camera).SetTranslate(GfVec3d(0.0, 9.0, 22.0));
    UsdGeomXformCommonAPI(camera).SetRotate(GfVec3f(-22.0f, 0.0f, 0.0f));
    UsdLuxDomeLight::Define(stage, SdfPath("/Dome")).CreateIntensityAttr().Set(0.5f);
    const UsdLuxDistantLight sun = UsdLuxDistantLight::Define(stage, SdfPath("/Sun"));
    sun.CreateIntensityAttr().Set(2.0f);
    UsdGeomXformCommonAPI(sun).SetRotate(GfVec3f(-50.0f, 30.0f, 0.0f));

    if (name == "meshes")
    {
        for (int i = 0; i < 400; ++i)
            UsdGeomXformCommonAPI(addBall(stage, objectPath(i), 24, 0.42)).SetTranslate(placeOf(i, 20, 1.0));
    }
    else if (name == "dense")
    {
        addBall(stage, objectPath(0), 350, 5.0);
    }
    else if (name == "prims")
    {
        for (int i = 0; i < 10000; ++i)
        {
            const UsdGeomCube cube = UsdGeomCube::Define(stage, objectPath(i));
            cube.CreateSizeAttr().Set(0.13);
            UsdGeomXformCommonAPI(cube).SetTranslate(placeOf(i, 100, 0.2));
        }
    }
    else if (name == "instances")
    {
        const UsdGeomPointInstancer instancer = UsdGeomPointInstancer::Define(stage, objectPath(0));
        const SdfPath ball = objectPath(0).AppendChild(TfToken("Ball"));
        addBall(stage, ball, 6, 0.08);
        instancer.CreatePrototypesRel().SetTargets({ball});
        VtVec3fArray positions;
        for (int i = 0; i < 10000; ++i)
            positions.push_back(GfVec3f(placeOf(i, 100, 0.2)));
        instancer.CreateProtoIndicesAttr().Set(VtIntArray(positions.size(), 0));
        instancer.CreatePositionsAttr().Set(positions);
    }
#ifdef USDCC_NPR_WITH_OPENVDB
    else if (name == "smoke")
    {
        openvdb::initialize();
        const openvdb::FloatGrid::Ptr grid = openvdb::tools::createLevelSetSphere<openvdb::FloatGrid>(
            4.0f, openvdb::Vec3f(0.0f), 0.1f);
        openvdb::tools::sdfToFogVolume(*grid);
        grid->setName("density");
        const std::string path = "render_benchmark.vdb";
        openvdb::io::File file(path);
        file.write({grid});
        file.close();
        const UsdVolVolume volume = UsdVolVolume::Define(stage, objectPath(0));
        const UsdVolOpenVDBAsset field =
            UsdVolOpenVDBAsset::Define(stage, objectPath(0).AppendChild(TfToken("density")));
        field.CreateFilePathAttr().Set(SdfAssetPath(path));
        field.CreateFieldNameAttr().Set(TfToken("density"));
        volume.CreateFieldRelationship(TfToken("density"), field.GetPath());
    }
#endif
    else
    {
        return {};
    }
    return stage;
}

// Two styles, each for every fourth object.
void addObjectStyles(const UsdStageRefPtr& stage)
{
    const char* const modes[] = {"watercolor", "hatching"};
    for (const char* const mode : modes)
        stage->DefinePrim(SdfPath("/Styles").AppendChild(TfToken(mode)), TfToken("FrameStyle"))
            .CreateAttribute(TfToken("npr:style:mode"), SdfValueTypeNames->Token)
            .Set(TfToken(mode));
    for (int i = 0; i < 400; i += 2)
        stage->GetPrimAtPath(objectPath(i))
            .CreateRelationship(TfToken("npr:frame:style"))
            .SetTargets({SdfPath("/Styles").AppendChild(TfToken(modes[i / 2 % 2]))});
}

bool run(const std::string& name, int steps)
{
    const size_t colon = name.find(':');
    const std::string mode = colon == std::string::npos ? "" : name.substr(colon + 1);
    const UsdStageRefPtr stage = makeScene(name.substr(0, colon));
    if (!stage)
    {
        std::cerr << "There is no case " << name << "\n";
        return false;
    }
    Viewport viewport(stage, kCamera);
    if (!mode.empty())
    {
        if (!HdRendererPluginRegistry::GetInstance().GetOrCreateRendererPlugin(TfToken("HdUcrRendererPlugin")))
        {
            std::cerr << name << " is left out: there is no usdcc Render\n";
            return true;
        }
        if (mode == "objects")
            addObjectStyles(stage);
        else
            viewport.set("npr:style:mode", VtValue(TfToken(mode)));
        // Little of what the base render takes, which is not measured here.
        viewport.set("npr:style:baseSamples", VtValue(4));
        viewport.set("npr:style:baseDenoise", VtValue(false));
    }
    bool isWhole = true;
    const auto draw = [&](const char* step) {
        const auto start = std::chrono::steady_clock::now();
        const auto passed = [&] { return std::chrono::steady_clock::now() - start; };
        viewport.step();
        while (!viewport.isDone() && passed() < std::chrono::seconds(60))
        {
            std::this_thread::sleep_for(std::chrono::microseconds(100));
            viewport.step();
        }
        const double milliseconds = std::chrono::duration<double, std::milli>(passed()).count();
        isWhole = isWhole && viewport.isDone();
        size_t hash = 0;
        for (const float value : viewport.color())
            hash = TfHash::Combine(hash, value);
        std::printf("%s;%s;%.2f;%zx\n", name.c_str(), step, milliseconds, hash);
    };

    draw("first");
    const UsdGeomXformCommonAPI camera(stage->GetPrimAtPath(kCamera)), object(stage->GetPrimAtPath(objectPath(0)));
    const GfVec3d place = name.compare(0, 6, "meshes") == 0   ? placeOf(0, 20, 1.0)
                          : name.compare(0, 5, "prims") == 0 ? placeOf(0, 100, 0.2)
                                                              : GfVec3d(0.0);
    for (int i = 1; i <= steps; ++i)
    {
        camera.SetTranslate(GfVec3d(0.15 * i, 9.0, 22.0));
        draw("camera");
    }
    for (int i = 1; i <= steps; ++i)
    {
        object.SetTranslate(place + GfVec3d(0.0, 0.1 * i, 0.0));
        draw("move an object");
    }
    for (int i = 1; i <= steps; ++i)
    {
        if (mode.empty())
            viewport.set("npr:width", VtValue(1.0f + 0.3f * float(i)));
        else
            viewport.set("npr:style:granulation", VtValue(0.05f * float(i)));
        draw("setting");
    }
    if (!isWhole)
        std::cerr << name << ": a picture was not done after a minute\n";
    return isWhole;
}

}  // namespace

int main(int argc, char** argv)
{
    int steps = 8;
    std::vector<std::string> cases;
    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], "--steps") == 0 && i + 1 < argc)
            steps = std::atoi(argv[++i]);
        else
            cases.push_back(argv[i]);
    if (cases.empty())
        cases.assign(std::begin(kCases), std::end(kCases));
    bool ok = true;
    for (const std::string& name : cases)
        ok = run(name, steps) && ok;
    return ok && failures == 0 ? 0 : 1;
}
