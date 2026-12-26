// Dumps what a Hydra render delegate would receive from a USD stage.
//
// The stage goes through the same scene index chain that UsdImagingGLEngine builds
// (UsdImagingCreateSceneIndices), and every prim of the final scene index is printed
// with its type and its data sources. Nothing renders.

#include <pxr/base/plug/registry.h>
#include <pxr/base/tf/diagnostic.h>
#include <pxr/imaging/hd/dataSource.h>
#include <pxr/imaging/hd/sceneIndex.h>
#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usdImaging/usdImaging/sceneIndices.h>
#include <pxr/usdImaging/usdImaging/stageSceneIndex.h>

#include <iostream>
#include <string>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

void dumpPrim(const HdSceneIndexBaseRefPtr& sceneIndex, const SdfPath& path)
{
    const HdSceneIndexPrim prim = sceneIndex->GetPrim(path);
    std::cout << "\n==== " << path.GetString() << "  [type: '" << prim.primType.GetString()
              << "']\n";
    if (prim.dataSource) {
        HdDebugPrintDataSource(std::cout, prim.dataSource, 1);
    } else {
        std::cout << "  (no data source)\n";
    }
    for (const SdfPath& child : sceneIndex->GetChildPrimPaths(path)) {
        dumpPrim(sceneIndex, child);
    }
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::cerr << "usage: dump <stage.usda> [plugin-dir]\n";
        return 2;
    }
    if (argc > 2) {
        // A plugin directory holding a plugInfo.json, registered before any adapter lookup.
        PlugRegistry::GetInstance().RegisterPlugins(std::string(argv[2]));
    }

    const UsdStageRefPtr stage = UsdStage::Open(argv[1]);
    if (!stage) {
        std::cerr << "cannot open " << argv[1] << "\n";
        return 1;
    }

    UsdImagingCreateSceneIndicesInfo info;
    info.stage = stage;
    const UsdImagingSceneIndices sceneIndices = UsdImagingCreateSceneIndices(info);
    sceneIndices.stageSceneIndex->SetTime(UsdTimeCode::Default());

    dumpPrim(sceneIndices.finalSceneIndex, SdfPath::AbsoluteRootPath());
    return 0;
}
