#include "hydra/renderSettings.h"

#include <pxr/base/tf/diagnostic.h>

#include <algorithm>

PXR_NAMESPACE_OPEN_SCOPE

TF_DEFINE_PUBLIC_TOKENS(HdUlrSettingsTokens, HDULR_SETTINGS_TOKENS);

HdRenderSettingDescriptorList HdUlrSettingDescriptors()
{
    const ulr::Settings defaults;
    return {
        {"Line Width", HdUlrSettingsTokens->width, VtValue(defaults.width)},
        {"Line Color", HdUlrSettingsTokens->color, VtValue(defaults.color)},
        {"Crease Angle", HdUlrSettingsTokens->creaseAngle, VtValue(defaults.creaseAngle)},
        {"Hide Occluded Lines", HdUlrSettingsTokens->hideOccluded, VtValue(defaults.hideOccluded)},
        {"Visibility (rounding, clip)", HdUlrSettingsTokens->visibility,
         VtValue(HdUlrSettingsTokens->rounding)},
    };
}

ulr::Settings HdUlrReadSettings(HdRenderDelegate const& delegate)
{
    ulr::Settings settings;
    settings.width = std::max(delegate.GetRenderSetting(HdUlrSettingsTokens->width, settings.width), 0.0f);
    settings.color = delegate.GetRenderSetting(HdUlrSettingsTokens->color, settings.color);
    settings.creaseAngle =
        std::clamp(delegate.GetRenderSetting(HdUlrSettingsTokens->creaseAngle, settings.creaseAngle), 0.0f, 180.0f);
    settings.hideOccluded = delegate.GetRenderSetting(HdUlrSettingsTokens->hideOccluded, settings.hideOccluded);
    // A host may hand a string over.
    const VtValue visibility = VtValue::Cast<TfToken>(delegate.GetRenderSetting(HdUlrSettingsTokens->visibility));
    const TfToken method = visibility.GetWithDefault<TfToken>(HdUlrSettingsTokens->rounding);
    if (method == HdUlrSettingsTokens->clip)
        settings.visibility = ulr::Visibility::kClip;
    else if (method != HdUlrSettingsTokens->rounding)
        TF_WARN("usdcc Line: no visibility method '%s'; using 'rounding'", method.GetText());
    return settings;
}

PXR_NAMESPACE_CLOSE_SCOPE
