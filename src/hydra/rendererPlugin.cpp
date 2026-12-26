#include "hydra/rendererPlugin.h"

#include "hydra/renderDelegate.h"

#include <pxr/imaging/hd/rendererPluginRegistry.h>

PXR_NAMESPACE_OPEN_SCOPE

TF_REGISTRY_FUNCTION(TfType)
{
    HdRendererPluginRegistry::Define<HdUlrRendererPlugin>();
}

HdRenderDelegate* HdUlrRendererPlugin::CreateRenderDelegate()
{
    return new HdUlrRenderDelegate();
}

HdRenderDelegate* HdUlrRendererPlugin::CreateRenderDelegate(HdRenderSettingsMap const& settingsMap)
{
    return new HdUlrRenderDelegate(settingsMap);
}

void HdUlrRendererPlugin::DeleteRenderDelegate(HdRenderDelegate* renderDelegate)
{
    delete renderDelegate;
}

bool HdUlrRendererPlugin::IsSupported(HdRendererCreateArgsSchema const&, std::string*) const
{
    return true;
}

PXR_NAMESPACE_CLOSE_SCOPE
