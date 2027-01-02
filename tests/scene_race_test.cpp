// Plays a stage with a full-frame style while the base render reads it for the first time.
//
// The base render draws on the render thread, and a viewport that plays sets the next time on its own. OpenUSD's scene
// indices can't be read while they change (HdFlatteningSceneIndex::GetPrim() and _PrimsDirtied()), least of all for
// prims that nobody has read before, so each round has a new viewport. HdUsdccNprBaseRenderer::Prepare() is what keeps
// the two apart.
//
// It passes if it gets to its end: what it looks for is a crash. Needs hdUcr on PXR_PLUGINPATH_NAME.
//
//   scene_race_test [--seconds 30] [--meshes 500] [--frames 12] [--wait N] [--still]
//
// With --wait the time moves that many milliseconds after the first frame began: at first the base render gets its
// scene indices, later it reads the scene through them. Without, each round waits for another time. With --still the
// time stays the same, and nothing changes while the scene is read.
#include "viewport.h"

#include <pxr/imaging/hd/rendererPluginRegistry.h>
#include <pxr/usd/usdLux/domeLight.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/shader.h>

#include <cstdlib>
#include <cstring>

namespace {

constexpr int kTimes = 24;

UsdShadeMaterial addMaterial(const UsdStageRefPtr& stage, const SdfPath& path, int i)
{
    UsdShadeMaterial material = UsdShadeMaterial::Define(stage, path);
    UsdShadeShader shader = UsdShadeShader::Define(stage, path.AppendChild(TfToken("Surface")));
    shader.CreateIdAttr().Set(TfToken("ND_standard_surface_surfaceshader"));
    shader.CreateInput(TfToken("base_color"), SdfValueTypeNames->Color3f)
        .Set(GfVec3f(float(i % 7) / 7.0f, float(i % 11) / 11.0f, 0.4f));
    material.CreateSurfaceOutput(TfToken("mtlx"))
        .ConnectToSource(shader.CreateOutput(TfToken("out"), SdfValueTypeNames->Token));
    return material;
}

// Panels in a grid that all move, each with a material of its own.
UsdStageRefPtr makePlayingStage(int meshes)
{
    UsdStageRefPtr stage = newStage();
    stage->SetStartTimeCode(0.0);
    stage->SetEndTimeCode(double(kTimes));
    UsdLuxDomeLight::Define(stage, SdfPath("/Dome")).CreateIntensityAttr().Set(0.7f);
    const int columns = std::max(1, int(std::ceil(std::sqrt(double(meshes)))));
    const double step = 9.0 / columns;
    for (int i = 0; i < meshes; ++i)
    {
        const std::string name = std::to_string(i);
        const UsdGeomMesh mesh = addPanel(stage, ("/World/Panel" + name).c_str(), float(0.4 * step), 0.0f);
        const UsdGeomXformOp place = mesh.AddTranslateOp();
        const GfVec3d rest((i % columns + 0.5) * step - 4.5, (i / columns + 0.5) * step - 4.5, 0.0);
        for (int time = 0; time <= kTimes; ++time)
            place.Set(rest + GfVec3d(0.0, 0.0, 0.1 * (time % 5)), double(time));
        UsdShadeMaterialBindingAPI::Apply(mesh.GetPrim())
            .Bind(addMaterial(stage, SdfPath("/Looks/Look" + name), i));
    }
    return stage;
}

}  // namespace

int main(int argc, char** argv)
{
    double seconds = 30.0;
    int meshes = 500, frames = 12, wait = -1;
    bool isStill = false;
    for (int i = 1; i < argc; ++i)
    {
        const bool hasValue = i + 1 < argc;
        if (!std::strcmp(argv[i], "--still"))
            isStill = true;
        else if (!std::strcmp(argv[i], "--seconds") && hasValue)
            seconds = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--meshes") && hasValue)
            meshes = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--frames") && hasValue)
            frames = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--wait") && hasValue)
            wait = std::atoi(argv[++i]);
        else
        {
            std::fprintf(stderr,
                         "usage: scene_race_test [--seconds N] [--meshes N] [--frames N] [--wait N] [--still]\n");
            return 2;
        }
    }
    if (!HdRendererPluginRegistry::GetInstance().GetOrCreateRendererPlugin(TfToken("HdUcrRendererPlugin")))
        return kSkipped;

    // A crash must not take the lines before it along.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const StyleWarnings warnings;
    const UsdStageRefPtr stage = makePlayingStage(meshes);
    const auto open = [&](Viewport& viewport) {
        viewport.set("npr:style:mode", VtValue(TfToken("comic")));
        viewport.set("npr:style:baseSamples", VtValue(4));
        viewport.set("npr:style:baseDenoise", VtValue(false));
        viewport.set("npr:style:lineMix", VtValue(0.0f));
    };
    {
        // The first picture of a process may wait for hdUcr's kernels to be compiled, longer than render() waits.
        Viewport viewport(stage, SdfPath("/Camera"));
        open(viewport);
        viewport.setFrame(0.0);
        const auto begin = std::chrono::steady_clock::now();
        do
        {
            viewport.step();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        } while (!viewport.isDone() && std::chrono::steady_clock::now() - begin < std::chrono::seconds(120));
        check(viewport.isDone(), "the first picture is whole");
    }
    const auto start = std::chrono::steady_clock::now();
    const auto elapsed = [&] {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    };
    int round = 0, pictures = 0;
    for (; elapsed() < seconds; ++round)
    {
        const int pause = std::max(2, wait >= 0 ? wait : round * 7 % 40);
        std::printf("round %d at %.1f s, waits %d ms\n", round, elapsed(), pause);
        Viewport viewport(stage, SdfPath("/Camera"));
        open(viewport);
        for (int frame = 0; frame < frames; ++frame)
        {
            viewport.setFrame(isStill ? 0.0 : double(frame % (kTimes + 1)));
            viewport.step();
            std::this_thread::sleep_for(std::chrono::milliseconds(frame == 0 ? pause : 2));
        }
        // That the base render was at work at all: without it there is nothing to find here.
        viewport.render();
        pictures += viewport.stat("baseSamples") > 0;
    }
    check(pictures == round, "every round has a base render: " + std::to_string(pictures) + " of " +
                                 std::to_string(round));
    check(warnings.count() == 0, "every style is drawn");
    return failures > 0;
}
