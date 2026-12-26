// Hands the line styles a prim asks for down to the prims below it, and lets their meshes and
// instancers know when that changes.
#include "hydra/lineStyle.h"

#include <pxr/imaging/hd/filteringSceneIndex.h>
#include <pxr/imaging/hd/flattenedDataSourceProviders.h>
#include <pxr/imaging/hd/flattenedOverlayDataSourceProvider.h>
#include <pxr/imaging/hd/flatteningSceneIndex.h>
#include <pxr/imaging/hd/instanceSchema.h>
#include <pxr/imaging/hd/instancerTopologySchema.h>
#include <pxr/imaging/hd/primvarsSchema.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/imaging/hd/sceneIndexPlugin.h>
#include <pxr/imaging/hd/sceneIndexPluginRegistry.h>

#include <algorithm>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

// Must match the renderer's displayName in plugInfo.json.
constexpr const char* kRendererDisplayName = "usdcc Line";

TF_DECLARE_REF_PTRS(DirtyBindingSceneIndex);

// Hydra drops a change of something a mesh is not known to have. This makes it one of a primvar,
// which is narrow enough not to touch the points. A native instance has no mesh of its own: there it is
// the instancer that needs to know.
class DirtyBindingSceneIndex final : public HdSingleInputFilteringSceneIndexBase
{
public:
    static DirtyBindingSceneIndexRefPtr New(HdSceneIndexBaseRefPtr const& input)
    {
        return TfCreateRefPtr(new DirtyBindingSceneIndex(input));
    }

    HdSceneIndexPrim GetPrim(SdfPath const& path) const override { return _GetInputSceneIndex()->GetPrim(path); }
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
    void _PrimsDirtied(HdSceneIndexBase const&, HdSceneIndexObserver::DirtiedPrimEntries const& entries) override
    {
        static const HdDataSourceLocator binding(HdUlrLineTokens->lineBinding);
        static const HdDataSourceLocator primvar =
            HdPrimvarsSchema::GetDefaultLocator().Append(HdUlrLineTokens->lineBinding);
        const auto changes = [](HdSceneIndexObserver::DirtiedPrimEntry const& entry) {
            return entry.dirtyLocators.Intersects(binding);
        };
        if (std::none_of(entries.begin(), entries.end(), changes))
        {
            _SendPrimsDirtied(entries);
            return;
        }
        HdSceneIndexObserver::DirtiedPrimEntries mapped = entries;
        SdfPathSet instancers;
        for (HdSceneIndexObserver::DirtiedPrimEntry& entry : mapped)
        {
            if (!changes(entry))
                continue;
            entry.dirtyLocators.insert(primvar);
            const HdInstanceSchema instance = HdInstanceSchema::GetFromParent(GetPrim(entry.primPath).dataSource);
            if (HdPathDataSourceHandle const instancer = instance ? instance.GetInstancer() : nullptr)
                instancers.insert(instancer->GetTypedValue(0.0f));
        }
        for (SdfPath const& instancer : instancers)
            mapped.push_back({instancer, HdInstancerTopologySchema::GetDefaultLocator()});
        _SendPrimsDirtied(mapped);
    }

private:
    explicit DirtyBindingSceneIndex(HdSceneIndexBaseRefPtr const& input) : HdSingleInputFilteringSceneIndexBase(input)
    {
    }
};

}  // namespace

class HdUlr_LineStyleSceneIndexPlugin final : public HdSceneIndexPlugin
{
protected:
    HdSceneIndexBaseRefPtr _AppendSceneIndex(HdSceneIndexBaseRefPtr const& inputScene,
                                             HdContainerDataSourceHandle const&) override
    {
        static HdContainerDataSourceHandle const flattened = HdRetainedContainerDataSource::New(
            HdUlrLineTokens->lineBinding,
            HdMakeDataSourceContainingFlattenedDataSourceProvider::Make<HdFlattenedOverlayDataSourceProvider>());
        return DirtyBindingSceneIndex::New(HdFlatteningSceneIndex::New(inputScene, flattened));
    }
};

TF_REGISTRY_FUNCTION(TfType)
{
    HdSceneIndexPluginRegistry::Define<HdUlr_LineStyleSceneIndexPlugin>();
}

TF_REGISTRY_FUNCTION(HdSceneIndexPlugin)
{
    const HdSceneIndexPluginRegistry::InsertionPhase insertionPhase = 0;
    HdSceneIndexPluginRegistry::GetInstance().RegisterSceneIndexForRenderer(
        kRendererDisplayName, TfToken("HdUlr_LineStyleSceneIndexPlugin"), nullptr, insertionPhase,
        HdSceneIndexPluginRegistry::InsertionOrderAtStart);
}

PXR_NAMESPACE_CLOSE_SCOPE
