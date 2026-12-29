// The render delegate: lines from the edges of meshes, over nothing.
#pragma once

#include "hydra/baseRenderer.h"
#include "hydra/renderJob.h"
#include "hydra/renderParam.h"

#include <pxr/pxr.h>
#include <pxr/imaging/hd/renderDelegate.h>
#include <pxr/imaging/hd/renderThread.h>
#include <pxr/imaging/hd/sceneIndex.h>

#include <memory>

PXR_NAMESPACE_OPEN_SCOPE

class HdUsdccNprRenderDelegate final : public HdRenderDelegate
{
public:
    HdUsdccNprRenderDelegate();
    explicit HdUsdccNprRenderDelegate(HdRenderSettingsMap const& settingsMap);
    ~HdUsdccNprRenderDelegate() override;

    TfTokenVector const& GetSupportedRprimTypes() const override;
    TfTokenVector const& GetSupportedSprimTypes() const override;
    TfTokenVector const& GetSupportedBprimTypes() const override;

    HdRenderParam* GetRenderParam() const override { return _renderParam.get(); }
    HdRenderSettingDescriptorList GetRenderSettingDescriptors() const override;
    HdResourceRegistrySharedPtr GetResourceRegistry() const override { return _resourceRegistry; }
    HdAovDescriptor GetDefaultAovDescriptor(TfToken const& name) const override;
    VtDictionary GetRenderStats() const override;

    // "writeSvg" writes what the viewport shows, to `file` or else to the setting npr:svgFile. "writeVolumes" writes
    // what the last picture has found for each volume to `file`, for a plugin of a host that can't see the stats:
    // {"volumes": {"/World/Smoke": {"strength": 8.8, "hottest": 1200}}}, the second if anything is hot.
    HdCommandDescriptors GetCommandDescriptors() const override;
    bool InvokeCommand(TfToken const& command, HdCommandArgs const& args = HdCommandArgs()) override;

    // What a final picture has, as only its materials say what is a mirror there.
    TfToken GetMaterialBindingPurpose() const override;
    TfTokenVector GetMaterialRenderContexts() const override;

    HdRenderPassSharedPtr CreateRenderPass(HdRenderIndex* index, HdRprimCollection const& collection) override;
    HdInstancer* CreateInstancer(HdSceneDelegate* delegate, SdfPath const& id) override;
    void DestroyInstancer(HdInstancer* instancer) override;
    HdRprim* CreateRprim(TfToken const& typeId, SdfPath const& rprimId) override;
    void DestroyRprim(HdRprim* rprim) override;
    HdSprim* CreateSprim(TfToken const& typeId, SdfPath const& sprimId) override;
    HdSprim* CreateFallbackSprim(TfToken const& typeId) override;
    void DestroySprim(HdSprim* sprim) override;
    HdBprim* CreateBprim(TfToken const& typeId, SdfPath const& bprimId) override;
    HdBprim* CreateFallbackBprim(TfToken const& typeId) override;
    void DestroyBprim(HdBprim* bprim) override;
    void CommitResources(HdChangeTracker*) override {}
    void SetTerminalSceneIndex(HdSceneIndexBaseRefPtr const& terminalSceneIndex) override;

private:
    void _Initialize();
    bool _WriteVolumes(std::string const& file) const;

    HdResourceRegistrySharedPtr _resourceRegistry;
    usdcc_npr::Scene _scene;
    HdUsdccNprBaseRenderer _baseRenderer;
    HdUsdccNprRenderJob _job{&_scene, &_baseRenderer};
    HdRenderThread _renderThread;
    std::unique_ptr<HdUsdccNprRenderParam> _renderParam;
};

PXR_NAMESPACE_CLOSE_SCOPE
