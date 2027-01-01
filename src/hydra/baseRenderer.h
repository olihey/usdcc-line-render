// Runtime bridge to usdcc-render (hdUcr) via OpenUSD's Hydra plugin registry.
// Loaded lazily only when full-frame stylization is enabled. Zero compile-time link to hdUcr.
#pragma once

#include "core/styleFrame.h"
#include "hydra/lineStyle.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/vt/dictionary.h>
#include <pxr/imaging/cameraUtil/conformWindow.h>
#include <pxr/imaging/cameraUtil/framing.h>
#include <pxr/imaging/hd/camera.h>
#include <pxr/imaging/hd/dataSourceLocator.h>
#include <pxr/imaging/hd/pluginRenderDelegateUniqueHandle.h>
#include <pxr/imaging/hd/primvarsSchema.h>
#include <pxr/imaging/hd/renderBuffer.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/renderPass.h>
#include <pxr/imaging/hd/renderPassState.h>
#include <pxr/imaging/hd/sceneIndex.h>
#include <pxr/imaging/hd/sceneIndexObserver.h>
#include <pxr/imaging/hd/tokens.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

class HdUsdccNprBaseRenderer
{
public:
    HdUsdccNprBaseRenderer();
    ~HdUsdccNprBaseRenderer();

    HdUsdccNprBaseRenderer(const HdUsdccNprBaseRenderer&) = delete;
    HdUsdccNprBaseRenderer& operator=(const HdUsdccNprBaseRenderer&) = delete;

    // Must be called when hdUsdccNpr receives its terminal scene index.
    void SetTerminalSceneIndex(HdSceneIndexBaseRefPtr const& terminalSceneIndex);

    // Increments whenever any prim (including lights/materials) changes in the terminal scene index. Not for what only
    // the lines and the styles go by.
    int GetSceneVersion() const { return _sceneVersion.load(); }

    // Increments whenever other prims may ask for other FrameStyles.
    int GetBindingVersion() const { return _bindingVersion.load(); }
    // The FrameStyles that prims ask for.
    SdfPathSet const& GetBoundStyles();
    // Says again which of the styles given to Prepare() each object has, in buffers that Render() has filled. False if
    // they need another Render() for that.
    bool UpdateObjectStyles(usdcc_npr::StyleBuffers* buffers);

    // How many samples a pixel of the last picture from Render() has, whether whole or not. 0 before the first one.
    int GetSamples() const { return _samples.load(); }

    // Callback invoked on progressive milestones in viewport mode (buffers may be half-res on the initial preview).
    using ProgressCallback = std::function<void(const usdcc_npr::StyleBuffers& buffers, int samples, bool isFinal)>;

    enum class Result
    {
        kFailed,   // cancelled, or hdUcr is unavailable (logs a warning once)
        kWhole,    // the buffers have the picture that was asked for
        kPartial,  // the buffers have it with fewer samples, as another frame is wanted already
        kPreview,  // the same, and all there is of it went to `onProgress`: the buffers are as they were
    };

    // Reads all that Render() needs of the scene, the camera and the pass state, for a picture of this size. It is
    // called where the scene changes, while the render thread is stopped: scene indices can't be read while they
    // change, and the scene may change again before Render() is done.
    void Prepare(HdRenderPassState const& passState, TfTokenVector const& renderTags, int width, int height,
                 const usdcc_npr::Settings& settings);

    // Renders the shaded base frame + G-buffer + LPEs of what Prepare() has read, using hdUcr. Touches no scene index.
    // The buffers say which of the settings' `objectStyles` each object has.
    // `isOutdated` says whether another frame is wanted already. Then this one ends as soon as there is a picture of
    // it, however coarse: a viewport that moves on before a frame is whole would otherwise never show one.
    Result Render(TfTokenVector const& renderTags, const usdcc_npr::Settings& settings, bool isViewport,
                  const std::function<bool()>& cancelled, usdcc_npr::StyleBuffers* outBuffers,
                  const ProgressCallback& onProgress = {}, const std::function<bool()>& isOutdated = {});

private:
    class VersionObserver final : public HdSceneIndexObserver
    {
    public:
        VersionObserver(std::atomic<int>* version, std::atomic<int>* bindingVersion)
            : _version(version), _bindingVersion(bindingVersion)
        {
        }
        static bool _IsSceneContent(const HdSceneIndexBase& sender, SdfPath const& path)
        {
            if (path.IsEmpty() || path == SdfPath::AbsoluteRootPath())
                return false;
            const std::string& s = path.GetString();
            if (s.size() >= 2 && s[0] == '/' && s[1] == '_')
                return false;
            const TfToken type = sender.GetPrim(path).primType;
            return type != HdPrimTypeTokens->renderSettings && type != HdPrimTypeTokens->camera &&
                   type != HdPrimTypeTokens->renderBuffer && type != HdUsdccNprLineTokens->lineStyle &&
                   type != HdUsdccNprLineTokens->frameStyle;
        }
        // Whether nothing has changed but the styles that a prim asks for. The base render has none of them.
        static bool _IsBinding(HdDataSourceLocatorSet const& locators)
        {
            static const HdDataSourceLocator binding(HdUsdccNprLineTokens->lineBinding);
            static const HdDataSourceLocator primvar =
                HdPrimvarsSchema::GetDefaultLocator().Append(HdUsdccNprLineTokens->lineBinding);
            for (HdDataSourceLocator const& locator : locators)
                if (!locator.HasPrefix(binding) && !locator.HasPrefix(primvar))
                    return false;
            return true;
        }
        void PrimsAdded(const HdSceneIndexBase& sender, const AddedPrimEntries& entries) override
        {
            ++(*_bindingVersion);
            for (const auto& e : entries)
                if (_IsSceneContent(sender, e.primPath))
                {
                    ++(*_version);
                    return;
                }
        }
        void PrimsRemoved(const HdSceneIndexBase&, const RemovedPrimEntries& entries) override
        {
            ++(*_bindingVersion);
            for (const auto& e : entries)
            {
                const std::string& s = e.primPath.GetString();
                if (!(s.size() >= 2 && s[0] == '/' && s[1] == '_'))
                {
                    ++(*_version);
                    return;
                }
            }
        }
        void PrimsDirtied(const HdSceneIndexBase& sender, const DirtiedPrimEntries& entries) override
        {
            static const HdDataSourceLocator binding(HdUsdccNprLineTokens->lineBinding);
            for (const auto& e : entries)
                if (e.dirtyLocators.Intersects(binding))
                {
                    ++(*_bindingVersion);
                    break;
                }
            for (const auto& e : entries)
                if (!_IsBinding(e.dirtyLocators) && _IsSceneContent(sender, e.primPath))
                {
                    ++(*_version);
                    return;
                }
        }
        void PrimsRenamed(const HdSceneIndexBase&, const RenamedPrimEntries&) override
        {
            ++(*_version);
            ++(*_bindingVersion);
        }

    private:
        std::atomic<int>* _version;
        std::atomic<int>* _bindingVersion;
    };

    struct AovSlot
    {
        TfToken name;
        HdFormat format = HdFormatInvalid;
        HdRenderBuffer* buffer = nullptr;
    };

    struct BufferPool
    {
        int width = 0;
        int height = 0;
        bool hasLpes = false;
        std::vector<AovSlot> slots;
    };

    struct RenderKey
    {
        int width = 0;
        int height = 0;
        int sceneVersion = 0;
        int samples = 0;
        int seed = 0;
        bool denoise = false;
        bool showsDome = true;
        bool needLpes = false;
        GfMatrix4d view{0.0};
        GfMatrix4d projection{0.0};

        bool operator==(const RenderKey& o) const
        {
            return width == o.width && height == o.height && sceneVersion == o.sceneVersion && samples == o.samples &&
                   seed == o.seed && denoise == o.denoise && showsDome == o.showsDome && needLpes == o.needLpes &&
                   view == o.view && projection == o.projection;
        }
    };

    // What Prepare() has read.
    struct Prepared
    {
        bool isReady = false;
        int width = 0;
        int height = 0;
        GfMatrix4d view{1.0};
        GfMatrix4d projection{1.0};
        std::optional<HdCamera> camera;  // the host may change or remove its own
        std::optional<CameraUtilConformWindowPolicy> windowPolicy;
        CameraUtilFraming framing;
        // Of these versions of the scene, and for these styles.
        int sceneVersion = -1;
        int bindingVersion = -1;
        SdfPathVector styles;
        std::vector<int32_t> volumeIds;
        usdcc_npr::ObjectStyles objectStyles;
    };

    bool _EnsureInitialized(HdSceneIndexBaseRefPtr const& terminalSceneIndex);
    // For a picture of what is prepared, in the size of these buffers.
    HdRenderPassStateSharedPtr _MakePassState(const BufferPool& pool) const;
    void _ReleasePool(BufferPool* pool);
    bool _AllocatePool(BufferPool* pool, const char* prefix, int width, int height, bool needLpes);
    // Of the volumes in the render index, sorted.
    std::vector<int32_t> _VolumeIds() const;
    usdcc_npr::ObjectStyles _FindObjectStyles(SdfPathVector const& styles) const;
    void _CopyPoolToBuffers(const BufferPool& pool, usdcc_npr::StyleBuffers* out) const;
    void _SetUcrSettingIfChanged(TfToken const& key, VtValue const& value);

    std::atomic<int> _samples{0};
    HdSceneIndexBaseRefPtr _terminalSceneIndex;
    std::atomic<int> _sceneVersion{1};
    std::atomic<int> _bindingVersion{1};
    VersionObserver _observer{&_sceneVersion, &_bindingVersion};
    // As of the version beside it.
    SdfPathSet _boundStyles;
    int _boundVersion = 0;

    // Protects hdUcr's state and what is prepared. Prepare() never waits for it: the render thread is stopped then.
    std::mutex _renderMutex;
    Prepared _prepared;
    bool _hasWarnedOfReading = false;
    HdSceneIndexBaseRefPtr _attachedSceneIndex;
    bool _initAttempted = false;
    bool _available = false;
    HdPluginRenderDelegateUniqueHandle _ucrDelegate;
    std::unique_ptr<HdRenderIndex> _ucrRenderIndex;
    HdSceneIndexBaseRefPtr _ucrSceneIndex;
    HdRenderPassSharedPtr _ucrRenderPass;

    BufferPool _fullPool;
    BufferPool _previewPool;
    RenderKey _lastKey;
    bool _hasCompletedRender = false;
    // The baseGeneration of the buffers that show what _fullPool has, or 0.
    uint64_t _fullGeneration = 0;
    VtDictionary _cachedUcrSettings;
};

PXR_NAMESPACE_CLOSE_SCOPE
