// How hosts find the delegate.
#pragma once

#include <pxr/pxr.h>
#include <pxr/imaging/hd/rendererPlugin.h>

PXR_NAMESPACE_OPEN_SCOPE

class HdUsdccNprRendererPlugin final : public HdRendererPlugin
{
public:
    HdUsdccNprRendererPlugin() = default;
    ~HdUsdccNprRendererPlugin() override = default;

    HdRenderDelegate* CreateRenderDelegate() override;
    HdRenderDelegate* CreateRenderDelegate(HdRenderSettingsMap const& settingsMap) override;
    void DeleteRenderDelegate(HdRenderDelegate* renderDelegate) override;

    // Always true: everything runs on the CPU.
    bool IsSupported(HdRendererCreateArgsSchema const& rendererCreateArgs,
                     std::string* reasonWhyNot = nullptr) const override;
};

PXR_NAMESPACE_CLOSE_SCOPE
