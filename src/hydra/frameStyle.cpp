#include "hydra/frameStyle.h"

#include "hydra/lineStyle.h"
#include "hydra/renderParam.h"

#include <pxr/base/vt/array.h>
#include <pxr/imaging/hd/dataSource.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/sceneDelegate.h>

PXR_NAMESPACE_OPEN_SCOPE

SdfPath HdUsdccNprReadFrameBinding(HdSceneIndexBase const& scene, SdfPath const& id)
{
    HdContainerDataSourceHandle const prim = scene.GetPrim(id).dataSource;
    auto const binding =
        prim ? HdContainerDataSource::Cast(prim->Get(HdUsdccNprLineTokens->lineBinding)) : nullptr;
    auto const source = binding ? HdTypedSampledDataSource<VtArray<SdfPath>>::Cast(
                                      binding->Get(HdUsdccNprLineTokens->frameStyleBinding))
                                : nullptr;
    if (!source)
        return SdfPath();
    const VtArray<SdfPath> targets = source->GetTypedValue(0.0f);
    return targets.empty() ? SdfPath::AbsoluteRootPath() : targets.cfront();
}

SdfPathSet HdUsdccNprFindFrameBindings(HdSceneIndexBase const& scene)
{
    SdfPathSet found;
    SdfPathVector open{SdfPath::AbsoluteRootPath()};
    while (!open.empty())
    {
        const SdfPath path = open.back();
        open.pop_back();
        const SdfPath style = HdUsdccNprReadFrameBinding(scene, path);
        if (!style.IsEmpty())
            found.insert(style);
        for (SdfPath const& child : scene.GetChildPrimPaths(path))
            open.push_back(child);
    }
    return found;
}

void HdUsdccNprFrameStyle::Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits)
{
    VtDictionary values;
    const HdSceneIndexBaseRefPtr scene = sceneDelegate->GetRenderIndex().GetTerminalSceneIndex();
    HdContainerDataSourceHandle const prim = scene ? scene->GetPrim(GetId()).dataSource : nullptr;
    if (auto const all = prim ? HdContainerDataSource::Cast(prim->Get(HdUsdccNprLineTokens->npr)) : nullptr)
        for (TfToken const& name : all->GetNames())
            if (auto const source = HdSampledDataSource::Cast(all->Get(name)))
                values["npr:" + name.GetString()] = source->GetValue(0.0f);
    static_cast<HdUsdccNprRenderParam*>(renderParam)->SetFrameStyle(GetId(), std::move(values));
    *dirtyBits = HdChangeTracker::Clean;
}

void HdUsdccNprFrameStyle::Finalize(HdRenderParam* renderParam)
{
    static_cast<HdUsdccNprRenderParam*>(renderParam)->RemoveFrameStyle(GetId());
}

PXR_NAMESPACE_CLOSE_SCOPE
