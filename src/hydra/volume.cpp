#include "hydra/volume.h"

#include "hydra/instancer.h"
#include "hydra/lineStyle.h"
#include "hydra/renderParam.h"

#include <pxr/base/tf/diagnostic.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/sceneDelegate.h>
#include <pxr/usd/sdf/assetPath.h>

#include <algorithm>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

// The names under which a volume has its smoke, and what is hot in it, the first one that it has. They are those of
// its relationships, `field:density` and so on, and not those of the grids.
const char* const kDensity[] = {"density"};
const char* const kHeat[] = {"temperature", "heat", "flame", "flames"};

template <size_t N>
HdVolumeFieldDescriptor const* FindField(HdVolumeFieldDescriptorVector const& fields, const char* const (&names)[N])
{
    for (const char* const name : names)
        for (HdVolumeFieldDescriptor const& field : fields)
            if (field.fieldName == name)
                return &field;
    return nullptr;
}

}  // namespace

TfToken const& HdUlrFieldType()
{
    static const TfToken type("openvdbAsset");
    return type;
}

void HdUlrField::Sync(HdSceneDelegate* sceneDelegate, HdRenderParam*, HdDirtyBits* dirtyBits)
{
    // Volumes sync after all fields, and hear of a change from a scene index (see lineStyleSceneIndexPlugin.cpp).
    static const TfToken fieldIndex("fieldIndex");
    if (*dirtyBits & DirtyParams)
    {
        const SdfAssetPath file = sceneDelegate->Get(GetId(), HdFieldTokens->filePath).GetWithDefault<SdfAssetPath>();
        _grid.file = file.GetResolvedPath().empty() ? file.GetAssetPath() : file.GetResolvedPath();
        _grid.name = sceneDelegate->Get(GetId(), HdFieldTokens->fieldName).GetWithDefault<TfToken>().GetString();
        _grid.index = sceneDelegate->Get(GetId(), fieldIndex).GetWithDefault<int>(0);
    }
    *dirtyBits = Clean;
}

HdDirtyBits HdUlrVolume::GetInitialDirtyBitsMask() const
{
    return HdChangeTracker::InitRepr | HdChangeTracker::DirtyPrimID | HdChangeTracker::DirtyRenderTag |
           HdChangeTracker::DirtyTransform | HdChangeTracker::DirtyVisibility | HdChangeTracker::DirtyPrimvar |
           HdChangeTracker::DirtyInstancer | HdChangeTracker::DirtyInstanceIndex | HdChangeTracker::DirtyVolumeField;
}

void HdUlrVolume::Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits,
                       TfToken const&)
{
    SdfPath const& id = GetId();
    HdRenderIndex& index = sceneDelegate->GetRenderIndex();
    // The scene index reports a change of the styles, and of what the smoke looks like, as one of a primvar.
    const bool isStyled = HdChangeTracker::IsPrimvarDirty(*dirtyBits, id, HdUlrLineTokens->lineBinding);
    if (isStyled)
    {
        _styles = HdUlrReadBinding(index, id);
        _placement.look = HdUlrReadVolumeLook(index, id, &_resolution);
    }
    _UpdateVisibility(sceneDelegate, dirtyBits);
    _UpdateInstancer(sceneDelegate, dirtyBits);
    HdInstancer::_SyncInstancerAndParents(index, GetInstancerId());
    // A file is not read for smoke that nobody sees.
    if (IsVisible())
        _ReadSmoke(sceneDelegate);

    const GfMatrix4d transform = sceneDelegate->GetTransform(id);
    _placement.instances.clear();
    _placement.styles.clear();
    _placement.instanceStyles.clear();
    if (IsVisible() && GetInstancerId().IsEmpty())
    {
        _placement.instances.push_back(transform);
        _placement.styles.push_back(_styles);
        _placement.instanceStyles.push_back(0);
    }
    else if (IsVisible())
        if (auto const* const instancer = static_cast<HdUlrInstancer*>(index.GetInstancer(GetInstancerId())))
        {
            HdUlrInstances instances = instancer->ComputeInstances(id);
            for (GfMatrix4d const& instance : instances.transforms)
                _placement.instances.push_back(transform * instance);
            for (ulr::StyleBinding const& above : instances.styles)
                _placement.styles.push_back(_styles.over(above));
            _placement.instanceStyles = std::move(instances.instanceStyles);
        }
    _placement.primId = GetPrimId();
    _placement.renderTag = GetRenderTag();
    _isSynced = true;
    _Place(renderParam);

    *dirtyBits &= HdChangeTracker::Varying;
}

void HdUlrVolume::_ReadSmoke(HdSceneDelegate* sceneDelegate)
{
    HdVolumeFieldDescriptorVector const fields = sceneDelegate->GetVolumeFieldDescriptors(GetId());
    const auto gridOf = [&](HdVolumeFieldDescriptor const* field) -> HdUlrVdbGrid const* {
        if (!field || field->fieldPrimType != HdUlrFieldType())
            return nullptr;
        auto const* const own =
            static_cast<HdUlrField*>(sceneDelegate->GetRenderIndex().GetBprim(field->fieldPrimType, field->fieldId));
        return own && !own->GetGrid().file.empty() ? &own->GetGrid() : nullptr;
    };
    HdVolumeFieldDescriptor const* density = FindField(fields, kDensity);
    // One field is the smoke, whatever its name is.
    if (!density && fields.size() == 1)
        density = &fields.front();
    HdUlrVdbSmoke smoke;
    if (HdUlrVdbGrid const* const grid = gridOf(density))
    {
        smoke.density = *grid;
        smoke.resolution = _resolution;
        if (HdUlrVdbGrid const* const heat = gridOf(FindField(fields, kHeat)))
            smoke.heat = *heat;
    }
    if (smoke == _smoke)
        return;
    _smoke = smoke;
    _volume = nullptr;
    if (smoke.density.file.empty())
        return;
    std::string problem;
    _volume = HdUlrReadVdb(smoke, &problem);
    if (!problem.empty())
        TF_WARN("usdcc Line: <%s>: %s", GetId().GetText(), problem.c_str());
}

void HdUlrVolume::_Place(HdRenderParam* renderParam) const
{
    ulr::Scene* const edits = static_cast<HdUlrRenderParam*>(renderParam)->EditScene();
    if (_volume && !_placement.instances.empty())
        edits->setVolume(GetId(), _volume, _placement);
    else
        edits->removeVolume(GetId());
}

void HdUlrVolume::UpdateRenderTag(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam)
{
    HdRprim::UpdateRenderTag(sceneDelegate, renderParam);
    // The first Sync() reads it too.
    if (!_isSynced || GetRenderTag() == _placement.renderTag)
        return;
    _placement.renderTag = GetRenderTag();
    _Place(renderParam);
}

void HdUlrVolume::Finalize(HdRenderParam* renderParam)
{
    static_cast<HdUlrRenderParam*>(renderParam)->EditScene()->removeVolume(GetId());
}

PXR_NAMESPACE_CLOSE_SCOPE
