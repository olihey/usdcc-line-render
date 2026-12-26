// Drives the LineSpike render delegate from a USD stage, then edits the stage and syncs
// again after each edit. The delegate prints what its prims receive, so the output shows
// which prims Hydra creates, what data they can read, and which edits reach them.

#include <pxr/base/gf/vec3f.h>
#include <pxr/base/plug/registry.h>
#include <pxr/base/vt/array.h>
#include <pxr/imaging/hd/engine.h>
#include <pxr/imaging/hd/pluginRenderDelegateUniqueHandle.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/renderPass.h>
#include <pxr/imaging/hd/rendererPluginRegistry.h>
#include <pxr/imaging/hd/rprimCollection.h>
#include <pxr/imaging/hd/task.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/usd/sdf/path.h>
#include <pxr/usd/sdf/types.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/relationship.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usdImaging/usdImaging/sceneIndices.h>
#include <pxr/usdImaging/usdImaging/stageSceneIndex.h>

#include <functional>
#include <iostream>
#include <string>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

// Syncs the render pass, which queues its collection, and so the rprims, for sync.
class SyncTask final : public HdTask
{
public:
    explicit SyncTask(HdRenderPassSharedPtr pass) : HdTask(SdfPath("/syncTask")), _pass(std::move(pass))
    {
    }
    void Sync(HdSceneDelegate* delegate, HdTaskContext* context, HdDirtyBits* dirtyBits) override
    {
        _pass->Sync();
    }
    void Prepare(HdTaskContext* context, HdRenderIndex* renderIndex) override {}
    void Execute(HdTaskContext* context) override {}

private:
    HdRenderPassSharedPtr _pass;
};

} // namespace

int main(int argc, char** argv)
{
    if (argc < 3) {
        std::cerr << "usage: handoff <stage.usda> <plugin-dir>\n";
        return 2;
    }
    PlugRegistry::GetInstance().RegisterPlugins(std::string(argv[2]));

    const UsdStageRefPtr stage = UsdStage::Open(argv[1]);
    if (!stage) {
        std::cerr << "cannot open " << argv[1] << "\n";
        return 1;
    }

    HdPluginRenderDelegateUniqueHandle delegate =
        HdRendererPluginRegistry::GetInstance().CreateRenderDelegate(
            TfToken("LineSpikeRendererPlugin"));
    if (!delegate) {
        std::cerr << "the LineSpike renderer plugin was not found\n";
        return 1;
    }
    HdRenderIndex* renderIndex = HdRenderIndex::New(delegate.Get(), {});

    UsdImagingCreateSceneIndicesInfo info;
    info.stage = stage;
    const UsdImagingSceneIndices sceneIndices = UsdImagingCreateSceneIndices(info);
    sceneIndices.stageSceneIndex->SetTime(UsdTimeCode::Default());
    renderIndex->InsertSceneIndex(sceneIndices.finalSceneIndex, SdfPath::AbsoluteRootPath());

    const HdRprimCollection collection(HdTokens->geometry, HdReprSelector(HdReprTokens->refined));
    HdTaskSharedPtrVector tasks = {
        std::make_shared<SyncTask>(delegate->CreateRenderPass(renderIndex, collection))};
    HdEngine engine;

    const auto step = [&](const std::string& title, const std::function<void()>& edit) {
        std::cout << "\n######## " << title << "\n";
        edit();
        sceneIndices.stageSceneIndex->ApplyPendingUpdates();
        engine.Execute(renderIndex, &tasks);
    };
    const auto prim = [&](const char* path) { return stage->GetPrimAtPath(SdfPath(path)); };

    step("initial sync", [] {});

    step("edit 1: LineSet line:priority 10 -> 20",
        [&] { prim("/Lines/Outline").GetAttribute(TfToken("line:priority")).Set(20); });

    step("edit 2: LineStyle line:width 1.3 -> 2",
        [&] { prim("/Lines/Ink").GetAttribute(TfToken("line:width")).Set(2.0f); });

    step("edit 3: mesh line:creaseAngle 60 -> 45 (plain attribute)",
        [&] { prim("/World/Brick").GetAttribute(TfToken("line:creaseAngle")).Set(45.0f); });

    step("edit 4: edge subset indices, four edges -> one", [&] {
        prim("/World/Brick/forcedEdges").GetAttribute(TfToken("indices")).Set(VtIntArray{0, 1});
    });

    step("edit 5: mesh primvars:line:forcedEdges, four edges -> one", [&] {
        prim("/World/Brick")
            .GetAttribute(TfToken("primvars:line:forcedEdges"))
            .Set(VtIntArray{0, 1});
    });

    step("edit 6: material line:color", [&] {
        prim("/World/Looks/Plastic")
            .GetAttribute(TfToken("line:color"))
            .Set(GfVec3f(0.5f, 0.5f, 0.5f));
    });

    step("edit 7: render settings line:defaultWidth 1 -> 2 and line set order", [&] {
        const UsdPrim settings = prim("/Render/Settings");
        settings.GetAttribute(TfToken("line:defaultWidth")).Set(2.0f);
        settings.GetRelationship(TfToken("line:lineSets"))
            .SetTargets({SdfPath("/Lines/OutlineAsScope"), SdfPath("/Lines/Outline")});
    });

    step("edit 8: define a new LineSet prim", [&] {
        const UsdPrim added = stage->DefinePrim(SdfPath("/Lines/Inner"), TfToken("LineSet"));
        added.CreateAttribute(TfToken("line:priority"), SdfValueTypeNames->Int).Set(5);
    });

    step("edit 9: remove that LineSet prim",
        [&] { stage->RemovePrim(SdfPath("/Lines/Inner")); });

    std::cout << "\n######## teardown\n";
    tasks.clear();
    renderIndex->RemoveSceneIndex(sceneIndices.finalSceneIndex);
    delete renderIndex;
    return 0;
}
