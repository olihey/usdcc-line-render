#include "hydra/volume.h"

#include "hydra/instancer.h"
#include "hydra/lineStyle.h"
#include "hydra/renderParam.h"

#include <pxr/base/tf/diagnostic.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/sceneDelegate.h>
#include <pxr/imaging/hd/sceneIndex.h>
#include <pxr/imaging/hd/volumeFieldSchema.h>
#include <pxr/usd/sdf/assetPath.h>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

// The names under which a volume has its smoke, what is hot in it and how it moves, the first one that it has. They are
// those of its relationships, `field:density` and so on, and not those of the grids.
const char* const kDensity[] = {"density"};
const char* const kHeat[] = {"temperature", "heat", "flame", "flames"};
const char* const kVelocity[] = {"vel", "velocity", "v"};

std::string FileOf(SdfAssetPath const& path)
{
    return path.GetResolvedPath().empty() ? path.GetAssetPath() : path.GetResolvedPath();
}

template <size_t N>
HdVolumeFieldDescriptor const* FindField(HdVolumeFieldDescriptorVector const& fields, const char* const (&names)[N])
{
    for (const char* const name : names)
        for (HdVolumeFieldDescriptor const& field : fields)
            if (field.fieldName == name)
                return &field;
    return nullptr;
}

// What a field says at a time, in frames from this one. Nothing if there is no file, or it is no OpenVDB field.
std::optional<HdUsdccNprVdbGrid> ReadGrid(HdRenderIndex const& index, HdVolumeFieldDescriptor const* field, float time)
{
    if (!field || field->fieldPrimType != HdUsdccNprFieldType())
        return std::nullopt;
    if (time == 0.0f)
    {
        auto const* const own = static_cast<HdUsdccNprField*>(index.GetBprim(field->fieldPrimType, field->fieldId));
        return own && !own->GetGrid().file.empty() ? std::optional<HdUsdccNprVdbGrid>(own->GetGrid()) : std::nullopt;
    }
    // Hydra has this frame only, and the scene itself has any.
    HdSceneIndexBaseRefPtr const scene = index.GetTerminalSceneIndex();
    HdVolumeFieldSchema const said =
        HdVolumeFieldSchema::GetFromParent(scene ? scene->GetPrim(field->fieldId).dataSource : nullptr);
    HdAssetPathDataSourceHandle const path = said ? said.GetFilePath() : nullptr;
    if (!path)
        return std::nullopt;
    HdUsdccNprVdbGrid grid;
    grid.file = FileOf(path->GetTypedValue(time));
    if (HdTokenDataSourceHandle const name = said.GetFieldName())
        grid.name = name->GetTypedValue(time).GetString();
    if (HdIntDataSourceHandle const number = said.GetFieldIndex())
        grid.index = number->GetTypedValue(time);
    return grid.file.empty() ? std::nullopt : std::optional<HdUsdccNprVdbGrid>(grid);
}

}  // namespace

TfToken const& HdUsdccNprFieldType()
{
    static const TfToken type("openvdbAsset");
    return type;
}

void HdUsdccNprField::Sync(HdSceneDelegate* sceneDelegate, HdRenderParam*, HdDirtyBits* dirtyBits)
{
    // Volumes sync after all fields, and hear of a change from a scene index (see lineStyleSceneIndexPlugin.cpp).
    static const TfToken fieldIndex("fieldIndex");
    if (*dirtyBits & DirtyParams)
    {
        _grid.file = FileOf(sceneDelegate->Get(GetId(), HdFieldTokens->filePath).GetWithDefault<SdfAssetPath>());
        _grid.name = sceneDelegate->Get(GetId(), HdFieldTokens->fieldName).GetWithDefault<TfToken>().GetString();
        _grid.index = sceneDelegate->Get(GetId(), fieldIndex).GetWithDefault<int>(0);
    }
    *dirtyBits = Clean;
}

HdDirtyBits HdUsdccNprVolume::GetInitialDirtyBitsMask() const
{
    return HdChangeTracker::InitRepr | HdChangeTracker::DirtyPrimID | HdChangeTracker::DirtyRenderTag |
           HdChangeTracker::DirtyTransform | HdChangeTracker::DirtyVisibility | HdChangeTracker::DirtyPrimvar |
           HdChangeTracker::DirtyInstancer | HdChangeTracker::DirtyInstanceIndex | HdChangeTracker::DirtyVolumeField |
           HdChangeTracker::DirtyMaterialId;
}

void HdUsdccNprVolume::Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits,
                            TfToken const&)
{
    SdfPath const& id = GetId();
    HdRenderIndex& index = sceneDelegate->GetRenderIndex();
    // The scene index reports a change of the styles, and of what the smoke looks like, as one of a primvar.
    const bool isStyled = HdChangeTracker::IsPrimvarDirty(*dirtyBits, id, HdUsdccNprLineTokens->lineBinding);
    if (isStyled)
    {
        _styles = HdUsdccNprReadBinding(index, id);
        _look = HdUsdccNprReadVolumeLook(index, id, &_reading);
    }
    // The scene index reports a change of the material itself as one of which material it is.
    const bool isMaterial = *dirtyBits & HdChangeTracker::DirtyMaterialId;
    if (isMaterial)
        _material = HdUsdccNprReadVolumeMaterial(index.GetTerminalSceneIndex(), sceneDelegate->GetMaterialId(id));
    if (isStyled || isMaterial)
        _TakeColors();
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
        if (auto const* const instancer = static_cast<HdUsdccNprInstancer*>(index.GetInstancer(GetInstancerId())))
        {
            HdUsdccNprInstances instances = instancer->ComputeInstances(id);
            for (GfMatrix4d const& instance : instances.transforms)
                _placement.instances.push_back(transform * instance);
            for (usdcc_npr::StyleBinding const& above : instances.styles)
                _placement.styles.push_back(_styles.over(above));
            _placement.instanceStyles = std::move(instances.instanceStyles);
        }
    _placement.primId = GetPrimId();
    _placement.renderTag = GetRenderTag();
    _isSynced = true;
    _Place(renderParam);

    *dirtyBits &= HdChangeTracker::Varying;
}

void HdUsdccNprVolume::_TakeColors()
{
    _placement.look = _look;
    _glows = _reading.wantsHeat && !_material.heat.IsEmpty();
    if (_glows)
    {
        // Of light as a map has it: from a quarter to six times what makes a pixel white.
        if (!_reading.hasHeatCuts)
            _placement.look.heatCuts = {0.2f, 0.42f, 0.66f, 0.86f};
        HdUsdccNprTakeHeatColors(_material, &_placement.look);
    }
    if (_reading.wantsSmoke && (_material.hasSmoke || _glows))
        HdUsdccNprTakeSmokeColors(_material, &_placement.look);
    if (!_reading.isAsked || _material.problem.empty() || _material.problem == _told)
        return;
    _told = _material.problem;
    TF_WARN("usdcc NPR: <%s> can't have all colors of its material: %s", GetId().GetText(), _told.c_str());
}

void HdUsdccNprVolume::_ReadSmoke(HdSceneDelegate* sceneDelegate)
{
    HdVolumeFieldDescriptorVector const fields = sceneDelegate->GetVolumeFieldDescriptors(GetId());
    HdVolumeFieldDescriptor const* density = FindField(fields, kDensity);
    // One field is the smoke, whatever its name is.
    if (!density && fields.size() == 1)
        density = &fields.front();
    HdVolumeFieldDescriptor const* heat = FindField(fields, kHeat);
    const char* const lit[] = {_material.heat.GetText()};
    HdVolumeFieldDescriptor const* const light = _glows ? FindField(fields, lit) : nullptr;
    if (_glows)
        heat = light;
    // Fire without smoke is there where it is hot.
    if (!density)
        density = heat;
    // Only strokes, ribbons and tongues go where the smoke goes.
    using Look = usdcc_npr::VolumeLook;
    const bool goesWithIt = _placement.look.fill == Look::Fill::kStrokes ||
                            _placement.look.marks == Look::Marks::kRibbons ||
                            _placement.look.edge == Look::Edge::kTongues;
    HdVolumeFieldDescriptor const* const velocity =
        goesWithIt ? FindField(fields, kVelocity) : nullptr;

    std::vector<HdUsdccNprVdbSmoke> asked;
    for (float const time : {0.0f, -1.0f, 1.0f})
    {
        if (time != 0.0f && !_reading.isOverTime)
            break;
        HdUsdccNprVdbSmoke smoke;
        if (std::optional<HdUsdccNprVdbGrid> const grid = ReadGrid(sceneDelegate->GetRenderIndex(), density, time))
        {
            smoke.density = *grid;
            smoke.heat = ReadGrid(sceneDelegate->GetRenderIndex(), heat, time);
            if (light)
                smoke.light = HdUsdccNprVdbLight{[of = _material.light](float x) {
                                                     const GfVec3f all = of(x);
                                                     return std::max({all[0], all[1], all[2]});
                                                 },
                                                 _material.dims, _material.key};
            smoke.velocity = ReadGrid(sceneDelegate->GetRenderIndex(), velocity, time);
            smoke.resolution = _reading.resolution;
        }
        asked.push_back(std::move(smoke));
    }

    std::vector<Read> read;
    for (HdUsdccNprVdbSmoke const& smoke : asked)
    {
        const auto isSame = [&](Read const& other) { return other.smoke == smoke; };
        // Two frames may have the same file, too.
        auto found = std::find_if(_read.begin(), _read.end(), isSame);
        if (found == _read.end() && (found = std::find_if(read.begin(), read.end(), isSame)) == read.end())
        {
            std::shared_ptr<const usdcc_npr::Volume> volume;
            std::string problem;
            if (!smoke.density.file.empty())
                volume = HdUsdccNprReadVdb(smoke, &problem);
            if (!problem.empty())
                TF_WARN("usdcc NPR: <%s>: %s", GetId().GetText(), problem.c_str());
            read.push_back({smoke, std::move(volume)});
        }
        else
        {
            const Read same = *found;
            read.push_back(same);
        }
    }
    _read = std::move(read);
    _placement.before = _read.size() > 1 ? _read[1].volume : nullptr;
    _placement.after = _read.size() > 2 ? _read[2].volume : nullptr;
}

void HdUsdccNprVolume::_Place(HdRenderParam* renderParam)
{
    auto* const param = static_cast<HdUsdccNprRenderParam*>(renderParam);
    usdcc_npr::Scene* const edits = param->EditScene();
    const bool isThere = !_read.empty() && _read.front().volume && !_placement.instances.empty();
    if (isThere)
        edits->setVolume(GetId(), _read.front().volume, _placement);
    else
        edits->removeVolume(GetId());
    const bool isCarried = isThere && _placement.look.fill == usdcc_npr::VolumeLook::Fill::kStrokes;
    if (isCarried != _isCarried)
        param->AddCarried(isCarried ? 1 : -1);
    _isCarried = isCarried;
}

void HdUsdccNprVolume::UpdateRenderTag(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam)
{
    HdRprim::UpdateRenderTag(sceneDelegate, renderParam);
    // The first Sync() reads it too.
    if (!_isSynced || GetRenderTag() == _placement.renderTag)
        return;
    _placement.renderTag = GetRenderTag();
    _Place(renderParam);
}

void HdUsdccNprVolume::Finalize(HdRenderParam* renderParam)
{
    auto* const param = static_cast<HdUsdccNprRenderParam*>(renderParam);
    param->EditScene()->removeVolume(GetId());
    if (_isCarried)
        param->AddCarried(-1);
    _isCarried = false;
}

PXR_NAMESPACE_CLOSE_SCOPE
