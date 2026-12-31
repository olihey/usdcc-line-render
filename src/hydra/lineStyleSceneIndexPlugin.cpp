// Hands the line styles a prim asks for down to the prims below it, and lets their meshes and
// instancers know when that changes.
#include "hydra/lineStyle.h"

#include <pxr/imaging/hd/filteringSceneIndex.h>
#include <pxr/imaging/hd/flattenedDataSourceProviders.h>
#include <pxr/imaging/hd/flattenedOverlayDataSourceProvider.h>
#include <pxr/imaging/hd/flatteningSceneIndex.h>
#include <pxr/imaging/hd/instanceSchema.h>
#include <pxr/imaging/hd/instancerTopologySchema.h>
#include <pxr/imaging/hd/material.h>
#include <pxr/imaging/hd/materialBindingSchema.h>
#include <pxr/imaging/hd/materialBindingsSchema.h>
#include <pxr/imaging/hd/materialSchema.h>
#include <pxr/imaging/hd/primvarsSchema.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/imaging/hd/sceneIndexPlugin.h>
#include <pxr/imaging/hd/sceneIndexPluginRegistry.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hd/volumeFieldBindingSchema.h>
#include <pxr/imaging/hd/volumeFieldSchema.h>
#include <pxr/imaging/hd/xformSchema.h>

#include <algorithm>
#include <optional>
#include <set>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

// Must match the renderer's displayName in plugInfo.json.
constexpr const char* kRendererDisplayName = "usdcc NPR";

TF_DECLARE_REF_PTRS(DirtyBindingSceneIndex);

// Hydra drops a change of something a mesh is not known to have. This makes it one of a primvar,
// which is narrow enough not to touch the points. A native instance has no mesh of its own: there it is
// the instancer that needs to know. Nor does Hydra tell a volume that one of its fields has changed, as it does with
// every frame of a sequence of files, or that its material has.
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

    // Says of every prim that it is somewhere else now, which makes a mesh read again where it is and was.
    void DirtyPlacements()
    {
        HdSceneIndexObserver::DirtiedPrimEntries entries;
        SdfPathVector open{SdfPath::AbsoluteRootPath()};
        while (!open.empty())
        {
            const SdfPath path = open.back();
            open.pop_back();
            // Of any type: what becomes a mesh further down may be a sphere here.
            if (!GetPrim(path).primType.IsEmpty())
                entries.push_back({path, HdXformSchema::GetDefaultLocator()});
            for (SdfPath const& child : GetChildPrimPaths(path))
                open.push_back(child);
        }
        if (!entries.empty())
            _SendPrimsDirtied(entries);
    }

    void DirtyMaterials(SdfPathVector const& materials)
    {
        HdSceneIndexObserver::DirtiedPrimEntries entries;
        for (SdfPath const& path : materials)
            entries.push_back({path, HdMaterialSchema::GetDefaultLocator()});
        if (!entries.empty())
            _SendPrimsDirtied(entries);
    }

protected:
    void _PrimsAdded(HdSceneIndexBase const&, HdSceneIndexObserver::AddedPrimEntries const& entries) override
    {
        if (_volumes)
            for (HdSceneIndexObserver::AddedPrimEntry const& entry : entries)
            {
                if (entry.primType == HdPrimTypeTokens->volume)
                    _volumes->insert(entry.primPath);
                else
                    _volumes->erase(entry.primPath);
            }
        _SendPrimsAdded(entries);
    }
    void _PrimsRemoved(HdSceneIndexBase const&, HdSceneIndexObserver::RemovedPrimEntries const& entries) override
    {
        if (_volumes)
            for (HdSceneIndexObserver::RemovedPrimEntry const& entry : entries)
            {
                auto first = _volumes->lower_bound(entry.primPath);
                while (first != _volumes->end() && first->HasPrefix(entry.primPath))
                    first = _volumes->erase(first);
            }
        _SendPrimsRemoved(entries);
    }
    void _PrimsDirtied(HdSceneIndexBase const&, HdSceneIndexObserver::DirtiedPrimEntries const& entries) override
    {
        static const HdDataSourceLocator binding(HdUsdccNprLineTokens->lineBinding);
        static const HdDataSourceLocator primvar =
            HdPrimvarsSchema::GetDefaultLocator().Append(HdUsdccNprLineTokens->lineBinding);
        const auto changes = [](HdSceneIndexObserver::DirtiedPrimEntry const& entry) {
            return entry.dirtyLocators.Intersects(binding);
        };
        const HdSceneIndexObserver::DirtiedPrimEntries volumes = _FindVolumes(entries);
        if (volumes.empty() && std::none_of(entries.begin(), entries.end(), changes))
        {
            _SendPrimsDirtied(entries);
            return;
        }
        HdSceneIndexObserver::DirtiedPrimEntries mapped = entries;
        mapped.insert(mapped.end(), volumes.begin(), volumes.end());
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

    // The volumes with a field or a material that has changed.
    HdSceneIndexObserver::DirtiedPrimEntries _FindVolumes(HdSceneIndexObserver::DirtiedPrimEntries const& entries)
    {
        SdfPathSet fields, materials;
        for (HdSceneIndexObserver::DirtiedPrimEntry const& entry : entries)
        {
            if (entry.dirtyLocators.Intersects(HdVolumeFieldSchema::GetDefaultLocator()))
                fields.insert(entry.primPath);
            if (entry.dirtyLocators.Intersects(HdMaterialSchema::GetDefaultLocator()))
                materials.insert(entry.primPath);
        }
        HdSceneIndexObserver::DirtiedPrimEntries found;
        if (fields.empty() && materials.empty())
            return found;
        // All prims are looked at once, and only in a scene where this happens.
        if (!_volumes)
        {
            _volumes.emplace();
            SdfPathVector open{SdfPath::AbsoluteRootPath()};
            while (!open.empty())
            {
                const SdfPath path = open.back();
                open.pop_back();
                if (GetPrim(path).primType == HdPrimTypeTokens->volume)
                    _volumes->insert(path);
                for (SdfPath const& child : GetChildPrimPaths(path))
                    open.push_back(child);
            }
        }
        for (SdfPath const& path : *_volumes)
        {
            HdContainerDataSourceHandle const prim = GetPrim(path).dataSource;
            if (!materials.empty())
            {
                const HdMaterialBindingsSchema bound = HdMaterialBindingsSchema::GetFromParent(prim);
                HdPathDataSourceHandle const material =
                    bound ? bound.GetMaterialBinding().GetPath() : HdPathDataSourceHandle();
                if (material && materials.count(material->GetTypedValue(0.0f)))
                    found.push_back({path, HdMaterialBindingsSchema::GetDefaultLocator()});
            }
            const HdVolumeFieldBindingSchema bindings = HdVolumeFieldBindingSchema::GetFromParent(prim);
            if (!bindings)
                continue;
            for (TfToken const& name : bindings.GetContainer()->GetNames())
                if (HdPathDataSourceHandle const field = bindings.GetVolumeFieldBinding(name);
                    field && fields.count(field->GetTypedValue(0.0f)))
                {
                    found.push_back({path, HdVolumeFieldBindingSchema::GetDefaultLocator()});
                    break;
                }
        }
        return found;
    }

    std::optional<SdfPathSet> _volumes;  // none until a field has changed
};

// The one of the scene indices above that the scene comes through on its way to the delegate.
DirtyBindingSceneIndexRefPtr FindOwn(HdRenderIndex const& index)
{
    std::vector<HdSceneIndexBaseRefPtr> open{index.GetTerminalSceneIndex()};
    std::set<const HdSceneIndexBase*> seen;
    while (!open.empty())
    {
        const HdSceneIndexBaseRefPtr scene = open.back();
        open.pop_back();
        if (!scene || !seen.insert(get_pointer(scene)).second)
            continue;
        if (DirtyBindingSceneIndexRefPtr const own = TfDynamic_cast<DirtyBindingSceneIndexRefPtr>(scene))
            return own;
        if (HdFilteringSceneIndexBaseRefPtr const filter = TfDynamic_cast<HdFilteringSceneIndexBaseRefPtr>(scene))
            for (HdSceneIndexBaseRefPtr const& input : filter->GetInputScenes())
                open.push_back(input);
    }
    return nullptr;
}

}  // namespace

void HdUsdccNprDirtyPlacements(HdRenderIndex const& index)
{
    if (DirtyBindingSceneIndexRefPtr const own = FindOwn(index))
        own->DirtyPlacements();
}

void HdUsdccNprDirtyMaterials(HdRenderIndex& index, SdfPathVector const& materials)
{
    if (DirtyBindingSceneIndexRefPtr const own = FindOwn(index))
        own->DirtyMaterials(materials);
    else
        for (SdfPath const& id : materials)
            index.GetChangeTracker().MarkSprimDirty(id, HdMaterial::AllDirty);
}

class HdUsdccNpr_LineStyleSceneIndexPlugin final : public HdSceneIndexPlugin
{
protected:
    HdSceneIndexBaseRefPtr _AppendSceneIndex(HdSceneIndexBaseRefPtr const& inputScene,
                                             HdContainerDataSourceHandle const&) override
    {
        static HdContainerDataSourceHandle const flattened = HdRetainedContainerDataSource::New(
            HdUsdccNprLineTokens->lineBinding,
            HdMakeDataSourceContainingFlattenedDataSourceProvider::Make<HdFlattenedOverlayDataSourceProvider>());
        return DirtyBindingSceneIndex::New(HdFlatteningSceneIndex::New(inputScene, flattened));
    }
};

TF_REGISTRY_FUNCTION(TfType)
{
    HdSceneIndexPluginRegistry::Define<HdUsdccNpr_LineStyleSceneIndexPlugin>();
}

TF_REGISTRY_FUNCTION(HdSceneIndexPlugin)
{
    const HdSceneIndexPluginRegistry::InsertionPhase insertionPhase = 0;
    HdSceneIndexPluginRegistry::GetInstance().RegisterSceneIndexForRenderer(
        kRendererDisplayName, TfToken("HdUsdccNpr_LineStyleSceneIndexPlugin"), nullptr, insertionPhase,
        HdSceneIndexPluginRegistry::InsertionOrderAtStart);
}

PXR_NAMESPACE_CLOSE_SCOPE
