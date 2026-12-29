#include "hydra/rendererPlugin.h"

#include "hydra/renderDelegate.h"

#include <pxr/imaging/hd/rendererPluginRegistry.h>

PXR_NAMESPACE_OPEN_SCOPE

TF_REGISTRY_FUNCTION(TfType)
{
    HdRendererPluginRegistry::Define<HdUsdccNprRendererPlugin>();
}

HdRenderDelegate* HdUsdccNprRendererPlugin::CreateRenderDelegate()
{
    return new HdUsdccNprRenderDelegate();
}

HdRenderDelegate* HdUsdccNprRendererPlugin::CreateRenderDelegate(HdRenderSettingsMap const& settingsMap)
{
    return new HdUsdccNprRenderDelegate(settingsMap);
}

void HdUsdccNprRendererPlugin::DeleteRenderDelegate(HdRenderDelegate* renderDelegate)
{
    delete renderDelegate;
}

bool HdUsdccNprRendererPlugin::IsSupported(HdRendererCreateArgsSchema const&, std::string*) const
{
    return true;
}

PXR_NAMESPACE_CLOSE_SCOPE
