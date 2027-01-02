#include "hydra/baseRenderer.h"

#include "hydra/frameStyle.h"

#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec3i.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/tf/staticTokens.h>
#include <pxr/base/work/loops.h>
#include <pxr/imaging/cameraUtil/framing.h>
#include <pxr/imaging/hd/filteringSceneIndex.h>
#include <pxr/imaging/hd/instancedBySchema.h>
#include <pxr/imaging/hd/instancerTopologySchema.h>
#include <pxr/imaging/hd/renderSettingsSchema.h>
#include <pxr/imaging/hd/rendererPluginRegistry.h>
#include <pxr/imaging/hd/sceneIndexPluginRegistry.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hd/volume.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <iterator>
#include <map>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

TF_DEFINE_PRIVATE_TOKENS(_tokens,
    ((ucrPluginId, "HdUcrRendererPlugin"))
    ((ucrBackend, "ucr:backend"))
    ((ucrMaxSamples, "ucr:maxSamples"))
    ((ucrMinSamples, "ucr:minSamples"))
    ((ucrMaxBounces, "ucr:maxBounces"))
    ((ucrNoiseThreshold, "ucr:noiseThreshold"))
    ((ucrDenoise, "ucr:denoise"))
    ((ucrViewportDenoise, "ucr:viewportDenoise"))
    ((ucrInteractiveDenoise, "ucr:interactiveDenoise"))
    ((ucrInteractivePixelSize, "ucr:interactivePixelSize"))
    ((ucrFrameBudgetMs, "ucr:frameBudgetMs"))
    ((ucrSeed, "ucr:seed"))
    ((ucrReadScene, "ucr:readScene"))
    ((albedo, "albedo"))
    ((Neye, "Neye"))
    ((lpeDirectDiffuse, "lpe:C<RD>L"))
    ((lpeIndirectDiffuse, "lpe:C<RD>.+L"))
    ((lpeSpecular, "lpe:C<RS>.*L"))
);

// Reads an HdRenderBuffer of Float32 components into a float vector without redundant zero-fill.
void CopyFloatBuffer(HdRenderBuffer* buffer, int components, std::vector<float>* dst)
{
    if (!buffer || !dst)
        return;
    buffer->Resolve();
    const size_t pixels = size_t(buffer->GetWidth()) * size_t(buffer->GetHeight());
    dst->resize(pixels * size_t(components));
    void* raw = buffer->Map();
    if (!raw)
    {
        std::fill(dst->begin(), dst->end(), 0.0f);
        return;
    }
    const HdFormat fmt = buffer->GetFormat();
    const size_t srcComps = HdGetComponentCount(fmt);
    const HdFormat compFmt = HdGetComponentFormat(fmt);
    const int copyComps = std::min(components, int(srcComps));
    if (compFmt == HdFormatFloat32)
    {
        const float* src = static_cast<const float*>(raw);
        if (int(srcComps) == components)
            std::memcpy(dst->data(), src, pixels * size_t(components) * sizeof(float));
        else
            for (size_t p = 0; p < pixels; ++p)
            {
                for (int c = 0; c < copyComps; ++c)
                    (*dst)[p * size_t(components) + size_t(c)] = src[p * srcComps + size_t(c)];
                for (int c = copyComps; c < components; ++c)
                    (*dst)[p * size_t(components) + size_t(c)] = 0.0f;
            }
    }
    else
    {
        std::fill(dst->begin(), dst->end(), 0.0f);
    }
    buffer->Unmap();
}

void CopyIntBuffer(HdRenderBuffer* buffer, std::vector<int32_t>* dst)
{
    if (!buffer || !dst)
        return;
    buffer->Resolve();
    const size_t pixels = size_t(buffer->GetWidth()) * size_t(buffer->GetHeight());
    dst->resize(pixels);
    void* raw = buffer->Map();
    if (!raw)
    {
        std::fill(dst->begin(), dst->end(), -1);
        return;
    }
    if (buffer->GetFormat() == HdFormatInt32)
        std::memcpy(dst->data(), raw, pixels * sizeof(int32_t));
    else
        std::fill(dst->begin(), dst->end(), -1);
    buffer->Unmap();
}

// What the base render is asked for here, by the settings of this renderer (`npr:style:baseSamples` and so on) and by
// how a picture is drawn in steps. hdUcr lets the stage's RenderSettings prim decide over what it is told, so a stage
// that says how many samples its own pictures of usdcc Render get would say it for every base render too.
bool IsOwnSetting(TfToken const& name)
{
    return name == _tokens->ucrMaxSamples || name == _tokens->ucrMinSamples || name == _tokens->ucrNoiseThreshold ||
           name == _tokens->ucrDenoise || name == _tokens->ucrViewportDenoise ||
           name == _tokens->ucrInteractiveDenoise || name == _tokens->ucrInteractivePixelSize ||
           name == _tokens->ucrFrameBudgetMs || name == _tokens->ucrSeed;
}

// A container with one of its members replaced.
class ReplacedMember final : public HdContainerDataSource
{
public:
    HD_DECLARE_DATASOURCE(ReplacedMember);

    TfTokenVector GetNames() override { return _input->GetNames(); }
    HdDataSourceBaseHandle Get(TfToken const& name) override { return name == _name ? _member : _input->Get(name); }

private:
    ReplacedMember(HdContainerDataSourceHandle const& input, TfToken const& name, HdDataSourceBaseHandle const& member)
        : _input(input), _name(name), _member(member)
    {
    }

    HdContainerDataSourceHandle _input;
    TfToken _name;
    HdDataSourceBaseHandle _member;
};

// The namespaced settings of a RenderSettings prim without those of IsOwnSetting().
class StageSettings final : public HdContainerDataSource
{
public:
    HD_DECLARE_DATASOURCE(StageSettings);

    TfTokenVector GetNames() override
    {
        TfTokenVector names = _input->GetNames();
        names.erase(std::remove_if(names.begin(), names.end(), IsOwnSetting), names.end());
        return names;
    }
    HdDataSourceBaseHandle Get(TfToken const& name) override
    {
        return IsOwnSetting(name) ? nullptr : _input->Get(name);
    }

private:
    explicit StageSettings(HdContainerDataSourceHandle const& input) : _input(input) {}

    HdContainerDataSourceHandle _input;
};

TF_DECLARE_REF_PTRS(BaseSettingsSceneIndex);

// The scene as the base render gets it: all of a stage's settings for usdcc Render but those of IsOwnSetting().
class BaseSettingsSceneIndex final : public HdSingleInputFilteringSceneIndexBase
{
public:
    static BaseSettingsSceneIndexRefPtr New(HdSceneIndexBaseRefPtr const& input)
    {
        return TfCreateRefPtr(new BaseSettingsSceneIndex(input));
    }

    HdSceneIndexPrim GetPrim(SdfPath const& path) const override
    {
        HdSceneIndexPrim prim = _GetInputSceneIndex()->GetPrim(path);
        if (prim.primType != HdPrimTypeTokens->renderSettings || !prim.dataSource)
            return prim;
        HdContainerDataSourceHandle const settings =
            HdRenderSettingsSchema::GetFromParent(prim.dataSource).GetContainer();
        HdContainerDataSourceHandle const namespaced =
            settings ? HdContainerDataSource::Cast(settings->Get(HdRenderSettingsSchemaTokens->namespacedSettings))
                     : nullptr;
        if (namespaced)
            prim.dataSource = ReplacedMember::New(
                prim.dataSource, HdRenderSettingsSchemaTokens->renderSettings,
                ReplacedMember::New(settings, HdRenderSettingsSchemaTokens->namespacedSettings,
                                    StageSettings::New(namespaced)));
        return prim;
    }
    SdfPathVector GetChildPrimPaths(SdfPath const& path) const override
    {
        return _GetInputSceneIndex()->GetChildPrimPaths(path);
    }

protected:
    explicit BaseSettingsSceneIndex(HdSceneIndexBaseRefPtr const& input) : HdSingleInputFilteringSceneIndexBase(input)
    {
    }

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
        _SendPrimsDirtied(entries);
    }
};

// Applies hdUcr's renderer-specific scene index plugins without re-running app/all-renderer
// scene indices that already ran upstream of the host's terminal scene index.
HdSceneIndexBaseRefPtr AppendUcrSceneIndices(HdSceneIndexBaseRefPtr scene)
{
    scene = BaseSettingsSceneIndex::New(scene);
    auto& reg = HdSceneIndexPluginRegistry::GetInstance();
    static const TfToken plugins[] = {
        TfToken("HdUcr_ExtComputationSceneIndexPlugin"),
        TfToken("HdUcr_ConvertedGeometrySceneIndexPlugin"),
        TfToken("HdUcr_ImplicitSurfaceSceneIndexPlugin"),
        TfToken("HdUcr_VelocityMotionSceneIndexPlugin"),
        TfToken("HdUcr_LightLinkingSceneIndexPlugin"),
        TfToken("HdUcr_RenderPassSceneIndexPlugin"),
    };
    for (TfToken const& id : plugins)
        scene = reg.AppendSceneIndex(id, scene, nullptr);
    return scene;
}

// The view and the camera of a pass, whatever becomes of the one they are from.
class SnapshotPassState final : public HdRenderPassState
{
public:
    SnapshotPassState(GfMatrix4d const& v, GfMatrix4d const& p) : _view(v), _projection(p) {}
    GfMatrix4d GetWorldToViewMatrix() const override { return _view; }
    GfMatrix4d GetProjectionMatrix() const override { return _projection; }

private:
    GfMatrix4d _view;
    GfMatrix4d _projection;
};

}  // namespace

HdUsdccNprBaseRenderer::HdUsdccNprBaseRenderer() = default;

HdUsdccNprBaseRenderer::~HdUsdccNprBaseRenderer()
{
    if (_terminalSceneIndex)
        _terminalSceneIndex->RemoveObserver(HdSceneIndexObserverPtr(&_observer));
    _ReleasePool(&_fullPool);
    _ReleasePool(&_previewPool);
    _ucrRenderPass.reset();
    _ucrRenderIndex.reset();
    _ucrDelegate = HdPluginRenderDelegateUniqueHandle();
}

void HdUsdccNprBaseRenderer::SetTerminalSceneIndex(HdSceneIndexBaseRefPtr const& terminalSceneIndex)
{
    if (_terminalSceneIndex == terminalSceneIndex)
        return;
    if (_terminalSceneIndex)
        _terminalSceneIndex->RemoveObserver(HdSceneIndexObserverPtr(&_observer));
    _terminalSceneIndex = terminalSceneIndex;
    if (_terminalSceneIndex)
        _terminalSceneIndex->AddObserver(HdSceneIndexObserverPtr(&_observer));
    ++_sceneVersion;
}

bool HdUsdccNprBaseRenderer::_EnsureInitialized(HdSceneIndexBaseRefPtr const& terminalSceneIndex)
{
    if (_initAttempted)
    {
        if (_available && terminalSceneIndex && terminalSceneIndex != _attachedSceneIndex && _ucrRenderIndex &&
            _ucrDelegate)
        {
            if (_ucrSceneIndex)
                _ucrRenderIndex->RemoveSceneIndex(_ucrSceneIndex);
            _attachedSceneIndex = terminalSceneIndex;
            _ucrSceneIndex = AppendUcrSceneIndices(_attachedSceneIndex);
            _ucrRenderIndex->InsertSceneIndex(_ucrSceneIndex, SdfPath::AbsoluteRootPath());
            _ucrDelegate->SetTerminalSceneIndex(_ucrRenderIndex->GetTerminalSceneIndex());
            _hasCompletedRender = false;
        }
        return _available;
    }
    _initAttempted = true;

    if (!terminalSceneIndex)
    {
        TF_WARN("usdcc NPR: full-frame stylization requires a Hydra 2.0 scene index.");
        return false;
    }

    _ucrDelegate = HdRendererPluginRegistry::GetInstance().CreateRenderDelegate(_tokens->ucrPluginId);
    if (!_ucrDelegate)
    {
        TF_WARN("usdcc NPR: full-frame stylization requires the 'usdcc Render' (hdUcr) plugin on "
                "PXR_PLUGINPATH_NAME, but HdUcrRendererPlugin was not found.");
        return false;
    }

    // Configure hdUcr for clean, fast Metal base renders without interactive MetalFX downscaling.
    _SetUcrSettingIfChanged(_tokens->ucrBackend, VtValue(std::string("auto")));
    _SetUcrSettingIfChanged(_tokens->ucrViewportDenoise, VtValue(false));
    _SetUcrSettingIfChanged(_tokens->ucrInteractiveDenoise, VtValue(false));
    // Without those frames a change is shown in blocks of pixels first, which takes a call that no picture here is
    // made of.
    _SetUcrSettingIfChanged(_tokens->ucrInteractivePixelSize, VtValue(1));
    _SetUcrSettingIfChanged(_tokens->ucrFrameBudgetMs, VtValue(250));

    _ucrRenderIndex.reset(HdRenderIndex::New(_ucrDelegate.Get(), HdDriverVector{}));
    _attachedSceneIndex = terminalSceneIndex;
    _ucrSceneIndex = AppendUcrSceneIndices(_attachedSceneIndex);
    _ucrRenderIndex->InsertSceneIndex(_ucrSceneIndex, SdfPath::AbsoluteRootPath());
    _ucrDelegate->SetTerminalSceneIndex(_ucrRenderIndex->GetTerminalSceneIndex());

    const HdRprimCollection collection(HdTokens->geometry, HdReprSelector(HdReprTokens->smoothHull));
    _ucrRenderPass = _ucrDelegate->CreateRenderPass(_ucrRenderIndex.get(), collection);
    _available = _ucrRenderPass != nullptr;
    if (_available)
        TF_STATUS("usdcc NPR: attached 'usdcc Render' (hdUcr) for full-frame stylization.");
    return _available;
}

void HdUsdccNprBaseRenderer::_SetUcrSettingIfChanged(TfToken const& key, VtValue const& value)
{
    if (!_ucrDelegate)
        return;
    const std::string k = key.GetString();
    auto it = _cachedUcrSettings.find(k);
    if (it != _cachedUcrSettings.end() && it->second == value)
        return;
    _cachedUcrSettings[k] = value;
    _ucrDelegate->SetRenderSetting(key, value);
}

void HdUsdccNprBaseRenderer::_ReleasePool(BufferPool* pool)
{
    if (_ucrDelegate && pool)
    {
        for (AovSlot& slot : pool->slots)
            if (slot.buffer)
                _ucrDelegate->DestroyBprim(slot.buffer);
    }
    if (pool)
    {
        pool->slots.clear();
        pool->width = 0;
        pool->height = 0;
        pool->hasLpes = false;
    }
}

bool HdUsdccNprBaseRenderer::_AllocatePool(BufferPool* pool, const char* prefix, int width, int height, bool needLpes)
{
    if (pool->width == width && pool->height == height && pool->hasLpes == needLpes && !pool->slots.empty())
        return true;

    _ReleasePool(pool);

    std::vector<std::pair<TfToken, HdFormat>> wanted = {
        {HdAovTokens->color, HdFormatFloat32Vec4},
        {_tokens->albedo, HdFormatFloat32Vec3},
        {_tokens->Neye, HdFormatFloat32Vec3},
        {HdAovTokens->depth, HdFormatFloat32},
        {HdAovTokens->primId, HdFormatInt32},
        {HdAovTokens->instanceId, HdFormatInt32},
    };
    if (needLpes)
    {
        wanted.push_back({_tokens->lpeDirectDiffuse, HdFormatFloat32Vec3});
        wanted.push_back({_tokens->lpeIndirectDiffuse, HdFormatFloat32Vec3});
        wanted.push_back({_tokens->lpeSpecular, HdFormatFloat32Vec3});
    }

    const GfVec3i dims(width, height, 1);
    for (size_t i = 0; i < wanted.size(); ++i)
    {
        const SdfPath id(std::string(prefix) + std::to_string(i));
        HdBprim* bprim = _ucrDelegate->CreateBprim(HdPrimTypeTokens->renderBuffer, id);
        auto* buffer = dynamic_cast<HdRenderBuffer*>(bprim);
        if (!buffer || !buffer->Allocate(dims, wanted[i].second, false))
        {
            if (bprim)
                _ucrDelegate->DestroyBprim(bprim);
            _ReleasePool(pool);
            return false;
        }
        pool->slots.push_back({wanted[i].first, wanted[i].second, buffer});
    }
    pool->width = width;
    pool->height = height;
    pool->hasLpes = needLpes;
    return true;
}

std::vector<int32_t> HdUsdccNprBaseRenderer::_VolumeIds() const
{
    std::vector<int32_t> ids;
    for (SdfPath const& path : _ucrRenderIndex->GetRprimIds())
        if (auto const* volume = dynamic_cast<HdVolume const*>(_ucrRenderIndex->GetRprim(path)))
            ids.push_back(volume->GetPrimId());
    std::sort(ids.begin(), ids.end());
    return ids;
}

SdfPathSet const& HdUsdccNprBaseRenderer::GetBoundStyles()
{
    if (const int version = _bindingVersion.load(); version != _boundVersion)
    {
        _boundStyles = _terminalSceneIndex ? HdUsdccNprFindFrameBindings(*_terminalSceneIndex) : SdfPathSet();
        _boundVersion = version;
    }
    return _boundStyles;
}

bool HdUsdccNprBaseRenderer::UpdateObjectStyles(usdcc_npr::StyleBuffers* buffers)
{
    std::lock_guard<std::mutex> lock(_renderMutex);
    buffers->objectStyles = _prepared.objectStyles;
    if (buffers->objectStyles.ofInstance.empty() || !buffers->instanceId.empty())
        return true;
    // Instances had no styles of their own when the buffers were filled.
    if (buffers->baseGeneration == 0 || buffers->baseGeneration != _fullGeneration)
        return false;
    for (AovSlot const& slot : _fullPool.slots)
        if (slot.name == HdAovTokens->instanceId)
            CopyIntBuffer(slot.buffer, &buffers->instanceId);
    return true;
}

usdcc_npr::ObjectStyles HdUsdccNprBaseRenderer::_FindObjectStyles(SdfPathVector const& styles) const
{
    usdcc_npr::ObjectStyles found;
    if (styles.empty() || !_attachedSceneIndex || !_ucrRenderIndex)
        return found;
    HdSceneIndexBase const& scene = *_attachedSceneIndex;
    // One that is no FrameStyle asks for nothing.
    const auto placeOf = [&](SdfPath const& style) {
        const auto place = std::find(styles.begin(), styles.end(), style);
        return place == styles.end() ? 0 : int(place - styles.begin()) + 1;
    };

    // The styles of the instances that a prim is in, one after the other, or one for all of them. A prim in a native
    // instance can't inherit from where that is, and an instance in another one goes by the outer one if it says
    // nothing itself: the ids don't tell which of those a pixel shows, so that only counts if they all agree.
    std::map<SdfPath, std::vector<int>> known;
    const std::function<std::vector<int>(SdfPath const&)> ofInstances =
        [&](SdfPath const& path) -> std::vector<int> {
        const HdInstancedBySchema instancedBy = HdInstancedBySchema::GetFromParent(scene.GetPrim(path).dataSource);
        HdPathArrayDataSourceHandle const paths = instancedBy ? instancedBy.GetPaths() : nullptr;
        const VtArray<SdfPath> instancers = paths ? paths->GetTypedValue(0.0f) : VtArray<SdfPath>();
        if (instancers.empty())
            return {0};
        const SdfPath instancer = instancers.cfront();
        // Nothing yet for one that is instanced by itself, which no scene should have.
        const auto [entry, isNew] = known.emplace(instancer, std::vector<int>{0});
        if (!isNew)
            return entry->second;
        const SdfPath own = HdUsdccNprReadFrameBinding(scene, instancer);
        std::vector<int> outer = own.IsEmpty() ? ofInstances(instancer) : std::vector<int>{placeOf(own)};
        const bool agrees = std::all_of(outer.begin(), outer.end(), [&](int style) { return style == outer[0]; });
        const int above = agrees && !outer.empty() ? outer[0] : 0;
        std::vector<int> all;
        const HdInstancerTopologySchema topology =
            HdInstancerTopologySchema::GetFromParent(scene.GetPrim(instancer).dataSource);
        if (HdPathArrayDataSourceHandle const source = topology ? topology.GetInstanceLocations() : nullptr)
        {
            const VtArray<SdfPath> locations = source->GetTypedValue(0.0f);
            for (SdfPath const& location : locations.AsConst())
            {
                const SdfPath style = HdUsdccNprReadFrameBinding(scene, location);
                all.push_back(style.IsEmpty() ? above : placeOf(style));
            }
        }
        if (std::all_of(all.begin(), all.end(), [&](int style) { return style == all[0]; }))
            all.assign(1, all.empty() ? above : all[0]);
        known[instancer] = all;
        return all;
    };

    for (SdfPath const& path : _ucrRenderIndex->GetRprimIds())
    {
        const int id = _ucrRenderIndex->GetRprim(path)->GetPrimId();
        if (id < 0)
            continue;
        const SdfPath own = HdUsdccNprReadFrameBinding(scene, path);
        const std::vector<int> all = own.IsEmpty() ? ofInstances(path) : std::vector<int>{placeOf(own)};
        if (all.size() > 1)
            found.ofInstance[id] = all;
        else if (all[0] != 0)
        {
            if (found.ofPrim.size() <= size_t(id))
                found.ofPrim.resize(size_t(id) + 1, 0);
            found.ofPrim[size_t(id)] = all[0];
        }
    }
    return found;
}

void HdUsdccNprBaseRenderer::_CopyPoolToBuffers(const BufferPool& pool, usdcc_npr::StyleBuffers* out) const
{
    static std::atomic<uint64_t> nextGeneration{1};
    out->width = pool.width;
    out->height = pool.height;
    out->baseGeneration = nextGeneration.fetch_add(1, std::memory_order_relaxed);
    if (!pool.hasLpes)
    {
        out->directDiffuse.clear();
        out->indirectDiffuse.clear();
        out->specular.clear();
    }
    // Copy sequentially across slots because HdUcrRenderBuffer::Map() invokes device->film() and
    // parallelizes each channel internally via WorkParallelForN.
    for (AovSlot const& slot : pool.slots)
    {
        if (slot.name == HdAovTokens->color)
            CopyFloatBuffer(slot.buffer, 4, &out->color);
        else if (slot.name == _tokens->albedo)
            CopyFloatBuffer(slot.buffer, 3, &out->albedo);
        else if (slot.name == _tokens->Neye)
            CopyFloatBuffer(slot.buffer, 3, &out->normal);
        else if (slot.name == HdAovTokens->depth)
            CopyFloatBuffer(slot.buffer, 1, &out->depth);
        else if (slot.name == HdAovTokens->primId)
            CopyIntBuffer(slot.buffer, &out->primId);
        else if (slot.name == HdAovTokens->instanceId)
        {
            // Few pictures need it, and a copy takes time.
            if (out->objectStyles.ofInstance.empty())
                out->instanceId.clear();
            else
                CopyIntBuffer(slot.buffer, &out->instanceId);
        }
        else if (slot.name == _tokens->lpeDirectDiffuse)
            CopyFloatBuffer(slot.buffer, 3, &out->directDiffuse);
        else if (slot.name == _tokens->lpeIndirectDiffuse)
            CopyFloatBuffer(slot.buffer, 3, &out->indirectDiffuse);
        else if (slot.name == _tokens->lpeSpecular)
            CopyFloatBuffer(slot.buffer, 3, &out->specular);
    }
}

HdRenderPassStateSharedPtr HdUsdccNprBaseRenderer::_MakePassState(const BufferPool& pool) const
{
    HdRenderPassAovBindingVector bindings;
    bindings.reserve(pool.slots.size());
    for (AovSlot const& slot : pool.slots)
    {
        HdRenderPassAovBinding binding;
        binding.aovName = slot.name;
        binding.renderBufferId = slot.buffer->GetId();
        binding.renderBuffer = slot.buffer;
        if (slot.name == HdAovTokens->color)
            binding.clearValue = VtValue(GfVec4f(0.0f));
        else if (slot.name == HdAovTokens->depth)
            binding.clearValue = VtValue(1.0f);
        else if (slot.name == HdAovTokens->primId || slot.name == HdAovTokens->instanceId)
            binding.clearValue = VtValue(-1);
        else
            binding.clearValue = VtValue(GfVec3f(0.0f));
        bindings.push_back(binding);
    }

    auto state = std::make_shared<SnapshotPassState>(_prepared.view, _prepared.projection);
    state->SetCamera(_prepared.camera ? &*_prepared.camera : nullptr);
    state->SetOverrideWindowPolicy(_prepared.windowPolicy);
    if (_prepared.framing.IsValid())
    {
        CameraUtilFraming f = _prepared.framing;
        if (pool.width != _prepared.width || pool.height != _prepared.height)
        {
            const float sx = float(pool.width) / float(_prepared.width);
            const float sy = float(pool.height) / float(_prepared.height);
            f.displayWindow =
                GfRange2f(GfVec2f(f.displayWindow.GetMin()[0] * sx, f.displayWindow.GetMin()[1] * sy),
                          GfVec2f(f.displayWindow.GetMax()[0] * sx, f.displayWindow.GetMax()[1] * sy));
            f.dataWindow = GfRect2i(GfVec2i(int(std::floor(f.dataWindow.GetMinX() * sx)),
                                            int(std::floor(f.dataWindow.GetMinY() * sy))),
                                    std::max(1, int(std::round(f.dataWindow.GetWidth() * sx))),
                                    std::max(1, int(std::round(f.dataWindow.GetHeight() * sy))));
        }
        state->SetFraming(f);
    }
    else
    {
        state->SetViewport(GfVec4d(0.0, 0.0, double(pool.width), double(pool.height)));
    }
    state->SetAovBindings(bindings);
    return state;
}

void HdUsdccNprBaseRenderer::Prepare(HdRenderPassState const& passState, TfTokenVector const& renderTags, int width,
                                     int height, const usdcc_npr::Settings& settings)
{
    std::lock_guard<std::mutex> lock(_renderMutex);
    _prepared.isReady = false;
    if (width <= 0 || height <= 0 || !_EnsureInitialized(_terminalSceneIndex) ||
        !_AllocatePool(&_fullPool, "/HdUsdccNprBaseAov/buf_", width, height, settings.needsLpes()))
        return;

    _prepared.width = width;
    _prepared.height = height;
    _prepared.view = passState.GetWorldToViewMatrix();
    _prepared.projection = passState.GetProjectionMatrix();
    _prepared.camera.reset();
    if (HdCamera const* const camera = passState.GetCamera())
        _prepared.camera.emplace(*camera);
    _prepared.windowPolicy = passState.GetOverrideWindowPolicy();
    _prepared.framing = passState.GetFraming();

    _ucrDelegate->Update();
    if (_ucrDelegate->InvokeCommand(_tokens->ucrReadScene))
        _ucrRenderPass->Execute(_MakePassState(_fullPool), renderTags);
    else if (!_hasWarnedOfReading)
    {
        _hasWarnedOfReading = true;
        TF_WARN("usdcc NPR: this 'usdcc Render' (hdUcr) is too old to read the scene ahead of a frame. With full-frame "
                "styles a scene that changes or plays can crash the application; a newer one does not.");
    }

    SdfPathVector styles;
    for (auto const& style : settings.objectStyles)
        styles.push_back(style.first);
    const int sceneVersion = _sceneVersion.load(), bindingVersion = _bindingVersion.load();
    if (sceneVersion != _prepared.sceneVersion || bindingVersion != _prepared.bindingVersion ||
        styles != _prepared.styles)
    {
        _prepared.volumeIds = _VolumeIds();
        _prepared.objectStyles = _FindObjectStyles(styles);
        _prepared.styles = std::move(styles);
        _prepared.sceneVersion = sceneVersion;
        _prepared.bindingVersion = bindingVersion;
    }
    _prepared.isReady = true;
}

HdUsdccNprBaseRenderer::Result HdUsdccNprBaseRenderer::Render(
    TfTokenVector const& renderTags, const usdcc_npr::Settings& settings, bool isViewport,
    const std::function<bool()>& cancelled, usdcc_npr::StyleBuffers* outBuffers, const ProgressCallback& onProgress,
    const std::function<bool()>& isOutdated)
{
    std::lock_guard<std::mutex> lock(_renderMutex);
    if (!outBuffers || !_prepared.isReady)
        return Result::kFailed;

    const usdcc_npr::FrameStyleSettings& styleSettings = settings.frameStyle;
    const int width = _prepared.width, height = _prepared.height;
    const bool needLpes = settings.needsLpes();
    const int samples = std::clamp(styleSettings.baseSamples, 1, 4096);

    RenderKey key;
    key.width = width;
    key.height = height;
    key.sceneVersion = _prepared.sceneVersion;
    key.samples = samples;
    key.seed = styleSettings.seed;
    key.denoise = styleSettings.baseDenoise;
    key.showsDome = styleSettings.baseShowsDome;
    key.needLpes = needLpes;
    key.view = _prepared.view;
    key.projection = _prepared.projection;

    _fullGeneration = 0;
    const bool canReuseConverged = _hasCompletedRender && (key == _lastKey) && _ucrRenderPass->IsConverged();

    // For the preview and the picture alike.
    _SetUcrSettingIfChanged(HdRenderSettingsTokens->domeLightCameraVisibility, VtValue(styleSettings.baseShowsDome));

    // Viewport fast 1-spp half-resolution preview for instant camera-orbit feedback.
    const bool doPreview = isViewport && onProgress && !canReuseConverged && samples > 2 && width >= 512 &&
                           height >= 512;
    if (doPreview)
    {
        const int pw = std::max(1, width / 2);
        const int ph = std::max(1, height / 2);
        if (_AllocatePool(&_previewPool, "/HdUsdccNprPreviewAov/buf_", pw, ph, needLpes))
        {
            _SetUcrSettingIfChanged(_tokens->ucrMaxSamples, VtValue(1));
            _SetUcrSettingIfChanged(_tokens->ucrMinSamples, VtValue(1));
            _SetUcrSettingIfChanged(_tokens->ucrMaxBounces, VtValue(4));
            _SetUcrSettingIfChanged(_tokens->ucrNoiseThreshold, VtValue(0.0f));
            _SetUcrSettingIfChanged(_tokens->ucrSeed, VtValue(styleSettings.seed));
            _SetUcrSettingIfChanged(_tokens->ucrDenoise, VtValue(std::string("off")));
            _SetUcrSettingIfChanged(_tokens->ucrFrameBudgetMs, VtValue(33));

            const HdRenderPassStateSharedPtr previewPassState = _MakePassState(_previewPool);
            _hasCompletedRender = false;
            for (int iter = 0; iter < 64; ++iter)
            {
                if (cancelled && cancelled())
                    return Result::kFailed;
                _ucrRenderPass->Execute(previewPassState, renderTags);
                if (_ucrRenderPass->IsConverged())
                    break;
            }
            if (cancelled && cancelled())
                return Result::kFailed;

            usdcc_npr::StyleBuffers previewBuffers;
            previewBuffers.volumeIds = _prepared.volumeIds;
            previewBuffers.objectStyles = _prepared.objectStyles;
            _CopyPoolToBuffers(_previewPool, &previewBuffers);
            onProgress(previewBuffers, 1, false);
            if (isOutdated && isOutdated())
            {
                _samples = 1;
                return Result::kPreview;
            }
        }
    }

    _SetUcrSettingIfChanged(_tokens->ucrMaxSamples, VtValue(samples));
    _SetUcrSettingIfChanged(_tokens->ucrMinSamples, VtValue(std::min(samples, 16)));
    _SetUcrSettingIfChanged(_tokens->ucrMaxBounces, VtValue(8));
    _SetUcrSettingIfChanged(_tokens->ucrNoiseThreshold, VtValue(0.02f));
    _SetUcrSettingIfChanged(_tokens->ucrSeed, VtValue(styleSettings.seed));
    // Only denoise beauty color in OIDN; LPEs are pre-filtered in <1ms on Metal using clean G-buffer guides.
    _SetUcrSettingIfChanged(
        _tokens->ucrDenoise,
        VtValue(std::string(styleSettings.baseDenoise ? "color" : "off")));
    _SetUcrSettingIfChanged(_tokens->ucrFrameBudgetMs, VtValue(isViewport ? 33 : 250));

    const HdRenderPassStateSharedPtr passState = _MakePassState(_fullPool);
    outBuffers->volumeIds = _prepared.volumeIds;
    outBuffers->objectStyles = _prepared.objectStyles;

    // Progressive sample milestones in viewport mode (e.g., 4 -> 12 -> final).
    static const int kMilestones[] = {4, 12, 32, 64, 128};
    size_t nextMilestoneIdx = 0;
    auto lastEmit = std::chrono::steady_clock::now();
    // A style can take seconds on a CPU. Previews have no more than half of the time then.
    double emitMs = 0.0;

    bool isPartial = false;
    for (int iter = 0; iter < 10000; ++iter)
    {
        if (cancelled && cancelled())
            return Result::kFailed;
        _ucrRenderPass->Execute(passState, renderTags);
        if (_ucrRenderPass->IsConverged())
            break;
        // What there is of it is the picture of this frame, once it has a sample of every pixel.
        if (isOutdated && !canReuseConverged &&
            VtDictionaryGet<int>(_ucrDelegate->GetRenderStats(), "samples", VtDefault = 0) > 0 && isOutdated())
        {
            isPartial = true;
            break;
        }

        if (isViewport && onProgress && !canReuseConverged)
        {
            const VtDictionary stats = _ucrDelegate->GetRenderStats();
            const int curSamples = VtDictionaryGet<int>(stats, "samples", VtDefault = 0);
            const auto now = std::chrono::steady_clock::now();
            const double elapsedMs = std::chrono::duration<double, std::milli>(now - lastEmit).count();

            bool hitMilestone = false;
            while (nextMilestoneIdx < std::size(kMilestones) && curSamples >= kMilestones[nextMilestoneIdx])
            {
                hitMilestone = true;
                ++nextMilestoneIdx;
            }
            if ((hitMilestone || (curSamples > 0 && elapsedMs >= 250.0)) && elapsedMs >= emitMs &&
                curSamples < samples)
            {
                _CopyPoolToBuffers(_fullPool, outBuffers);
                onProgress(*outBuffers, curSamples, false);
                lastEmit = std::chrono::steady_clock::now();
                emitMs = std::chrono::duration<double, std::milli>(lastEmit - now).count();
            }
        }
    }
    if (cancelled && cancelled())
        return Result::kFailed;

    _lastKey = key;
    _hasCompletedRender = !isPartial;
    _samples = VtDictionaryGet<int>(_ucrDelegate->GetRenderStats(), "samples", VtDefault = 0);
    _CopyPoolToBuffers(_fullPool, outBuffers);
    _fullGeneration = outBuffers->baseGeneration;
    return isPartial ? Result::kPartial : Result::kWhole;
}

PXR_NAMESPACE_CLOSE_SCOPE
