// The renderer's settings: as a host's UI shows them, and as a stage's RenderSettings prim has them.
#pragma once

#include "core/frame.h"

#include <pxr/pxr.h>
#include <pxr/base/tf/staticTokens.h>
#include <pxr/base/vt/dictionary.h>
#include <pxr/imaging/hd/renderDelegate.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/renderSettingsSchema.h>

PXR_NAMESPACE_OPEN_SCOPE

#define HDULR_SETTINGS_TOKENS                 \
    ((creaseAngle, "line:creaseAngle"))       \
    ((curveTolerance, "line:curveTolerance")) \
    ((hideOccluded, "line:hideOccluded"))     \
    ((visibility, "line:visibility"))         \
    ((svgFile, "line:svgFile"))               \
    ((grainSize, "line:grain:size"))          \
    ((grainAnchor, "line:grain:anchor"))      \
    ((grainSeed, "line:grain:seed"))          \
    ((paperKind, "line:paper:kind"))          \
    ((paperShow, "line:paper:show"))          \
    ((paperColor, "line:paper:color"))        \
    (plain)                                   \
    (coldPressed)                             \
    (rough)                                   \
    (laid)                                    \
    (canvas)                                  \
    (rounding)                                \
    (clip)                                    \
    (paper)                                   \
    (line)

TF_DECLARE_PUBLIC_TOKENS(HdUlrSettingsTokens, HDULR_SETTINGS_TOKENS);

HdRenderSettingDescriptorList HdUlrSettingDescriptors();

// The active RenderSettings prim, straight from the scene. Not defined when there is none.
//
// Not from a Bprim: that one would not hear of an edit of a product, or of a name that changes with the
// frame. The prim only declares that it depends on its products, and nothing here acts on that.
HdRenderSettingsSchema HdUlrFindRenderSettings(HdRenderIndex const& index);

// The `line:*` attributes of the active RenderSettings prim that have a value.
VtDictionary HdUlrReadStageSettings(HdRenderIndex const& index);

// A setting that the host has changed from its default wins, then the prim's, then the default.
ulr::Settings HdUlrReadSettings(HdRenderDelegate const& delegate, VtDictionary const& stageSettings);

PXR_NAMESPACE_CLOSE_SCOPE
