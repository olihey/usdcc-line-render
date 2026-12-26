// The renderer's settings, as a host's UI shows them.
#pragma once

#include "core/frame.h"

#include <pxr/pxr.h>
#include <pxr/base/tf/staticTokens.h>
#include <pxr/imaging/hd/renderDelegate.h>

PXR_NAMESPACE_OPEN_SCOPE

#define HDULR_SETTINGS_TOKENS                 \
    ((width, "line:width"))                   \
    ((color, "line:color"))                   \
    ((creaseAngle, "line:creaseAngle"))       \
    ((hideOccluded, "line:hideOccluded"))     \
    ((visibility, "line:visibility"))         \
    (rounding)                                \
    (clip)

TF_DECLARE_PUBLIC_TOKENS(HdUlrSettingsTokens, HDULR_SETTINGS_TOKENS);

HdRenderSettingDescriptorList HdUlrSettingDescriptors();
ulr::Settings HdUlrReadSettings(HdRenderDelegate const& delegate);

PXR_NAMESPACE_CLOSE_SCOPE
