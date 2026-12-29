#include "hydra/implicitSurfaceSceneIndexPlugin.h"

#include <pxr/base/tf/staticTokens.h>
#include <pxr/imaging/hd/filteringSceneIndex.h>
#include <pxr/imaging/hd/overlayContainerDataSource.h>
#include <pxr/imaging/hd/primvarsSchema.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/imaging/hd/sceneIndexPluginRegistry.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hdsi/implicitSurfaceSceneIndex.h>

PXR_NAMESPACE_OPEN_SCOPE

TF_DEFINE_PUBLIC_TOKENS(HdUsdccNprShapeTokens, HDUSDCCNPR_SHAPE_TOKENS);

TF_DEFINE_PRIVATE_TOKENS(_tokens,
                         ((sceneIndexPluginName, "HdUsdccNpr_ImplicitSurfaceSceneIndexPlugin")));

// Must match the renderer's displayName in plugInfo.json.
static const char* const kRendererDisplayName = "usdcc NPR";

namespace {

bool IsRound(TfToken const& type)
{
    return type == HdPrimTypeTokens->sphere || type == HdPrimTypeTokens->cylinder ||
           type == HdPrimTypeTokens->cone || type == HdPrimTypeTokens->capsule;
}

TF_DECLARE_REF_PTRS(RoundShapeSceneIndex);

// Puts what describes a round shape in a second place, `roundShape`: turning it into a mesh takes away
// the first one, and a mesh with few sides is all that would be left. Also reports edits of all shapes.
class RoundShapeSceneIndex final : public HdSingleInputFilteringSceneIndexBase
{
public:
    static RoundShapeSceneIndexRefPtr New(HdSceneIndexBaseRefPtr const& input)
    {
        return TfCreateRefPtr(new RoundShapeSceneIndex(input));
    }

    HdSceneIndexPrim GetPrim(SdfPath const& path) const override
    {
        HdSceneIndexPrim prim = _GetInputSceneIndex()->GetPrim(path);
        if (prim.dataSource && IsRound(prim.primType))
            prim.dataSource = HdOverlayContainerDataSource::New(
                HdRetainedContainerDataSource::New(
                    HdUsdccNprShapeTokens->roundShape,
                    HdRetainedContainerDataSource::New(prim.primType, prim.dataSource->Get(prim.primType))),
                prim.dataSource);
        return prim;
    }
    SdfPathVector GetChildPrimPaths(SdfPath const& path) const override
    {
        return _GetInputSceneIndex()->GetChildPrimPaths(path);
    }

protected:
    void _PrimsAdded(HdSceneIndexBase const&, HdSceneIndexObserver::AddedPrimEntries const& entries) override
    {
        _SendPrimsAdded(entries);
    }
    void _PrimsRemoved(HdSceneIndexBase const&, HdSceneIndexObserver::RemovedPrimEntries const& entries) override
    {
        _SendPrimsRemoved(entries);
    }
    // The mesh made of a shape only declares that it depends on it, and nothing here acts on that. So an
    // edit of the shape is passed on as one of the mesh's points too.
    void _PrimsDirtied(HdSceneIndexBase const&, HdSceneIndexObserver::DirtiedPrimEntries const& entries) override
    {
        static const HdDataSourceLocatorSet shapes = {
            HdDataSourceLocator(HdPrimTypeTokens->sphere),  HdDataSourceLocator(HdPrimTypeTokens->cylinder),
            HdDataSourceLocator(HdPrimTypeTokens->cone),    HdDataSourceLocator(HdPrimTypeTokens->capsule),
            HdDataSourceLocator(HdPrimTypeTokens->cube),    HdDataSourceLocator(HdPrimTypeTokens->plane)};
        HdSceneIndexObserver::DirtiedPrimEntries mapped = entries;
        for (HdSceneIndexObserver::DirtiedPrimEntry& entry : mapped)
            if (entry.dirtyLocators.Intersects(shapes))
                entry.dirtyLocators.insert(HdPrimvarsSchema::GetPointsLocator());
        _SendPrimsDirtied(mapped);
    }

private:
    explicit RoundShapeSceneIndex(HdSceneIndexBaseRefPtr const& input) : HdSingleInputFilteringSceneIndexBase(input) {}
};

}  // namespace

TF_REGISTRY_FUNCTION(TfType)
{
    HdSceneIndexPluginRegistry::Define<HdUsdccNpr_ImplicitSurfaceSceneIndexPlugin>();
}

TF_REGISTRY_FUNCTION(HdSceneIndexPlugin)
{
    const HdSceneIndexPluginRegistry::InsertionPhase insertionPhase = 0;
    HdSceneIndexPluginRegistry::GetInstance().RegisterSceneIndexForRenderer(
        kRendererDisplayName, _tokens->sceneIndexPluginName, nullptr, insertionPhase,
        HdSceneIndexPluginRegistry::InsertionOrderAtStart);
}

HdUsdccNpr_ImplicitSurfaceSceneIndexPlugin::HdUsdccNpr_ImplicitSurfaceSceneIndexPlugin() = default;

HdSceneIndexBaseRefPtr HdUsdccNpr_ImplicitSurfaceSceneIndexPlugin::_AppendSceneIndex(
    const HdSceneIndexBaseRefPtr& inputScene, const HdContainerDataSourceHandle&)
{
    HdDataSourceBaseHandle const toMesh =
        HdRetainedTypedSampledDataSource<TfToken>::New(HdsiImplicitSurfaceSceneIndexTokens->toMesh);
    HdContainerDataSourceHandle const args = HdRetainedContainerDataSource::New(
        HdPrimTypeTokens->sphere, toMesh, HdPrimTypeTokens->cube, toMesh, HdPrimTypeTokens->cone,
        toMesh, HdPrimTypeTokens->cylinder, toMesh, HdPrimTypeTokens->capsule, toMesh,
        HdPrimTypeTokens->plane, toMesh);
    return HdsiImplicitSurfaceSceneIndex::New(RoundShapeSceneIndex::New(inputScene), args);
}

PXR_NAMESPACE_CLOSE_SCOPE
