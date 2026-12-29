// The renderer's settings: as a host's UI shows them, and as a stage's RenderSettings prim has them.
#pragma once

#include "core/frame.h"

#include <pxr/pxr.h>
#include <pxr/base/tf/staticTokens.h>
#include <pxr/base/vt/dictionary.h>
#include <pxr/imaging/hd/camera.h>
#include <pxr/imaging/hd/renderDelegate.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/renderSettingsSchema.h>

PXR_NAMESPACE_OPEN_SCOPE

#define HDULR_SETTINGS_TOKENS                 \
    ((creaseAngle, "line:creaseAngle"))       \
    ((curveTolerance, "line:curveTolerance")) \
    ((roundMeshes, "line:roundMeshes"))       \
    ((hideOccluded, "line:hideOccluded"))     \
    ((visibility, "line:visibility"))         \
    ((depthOfField, "line:depthOfField"))     \
    ((preview, "line:preview"))               \
    ((pickSurfaces, "line:pickSurfaces"))     \
    ((mirrors, "line:reflection:mirrors"))    \
    ((throughFade, "line:through:fade"))      \
    ((svgFile, "line:svgFile"))               \
    ((grainSize, "line:grain:size"))          \
    ((grainAnchor, "line:grain:anchor"))      \
    ((grainSeed, "line:grain:seed"))          \
    ((paperKind, "line:paper:kind"))          \
    ((paperShow, "line:paper:show"))          \
    ((paperColor, "line:paper:color"))        \
    ((motion, "line:motion"))                 \
    ((motionLength, "line:motion:length"))    \
    ((motionSubframes, "line:motion:subframes")) \
    ((motionCount, "line:motion:count"))      \
    ((motionThreshold, "line:motion:threshold")) \
    ((motionSpacing, "line:motion:spacing"))  \
    ((motionSpacingDisarray, "line:motion:spacingDisarray")) \
    ((motionGroup, "line:motion:group"))      \
    ((motionGroupSpacing, "line:motion:groupSpacing")) \
    ((motionLengthDisarray, "line:motion:lengthDisarray")) \
    ((motionOffset, "line:motion:offset"))    \
    ((motionWidthDisarray, "line:motion:widthDisarray")) \
    ((motionReplace, "line:motion:replace"))  \
    ((motionWhole, "line:motion:whole"))      \
    (plain)                                   \
    (coldPressed)                             \
    (rough)                                   \
    (laid)                                    \
    (canvas)                                  \
    (rounding)                                \
    (clip)                                    \
    (svg)                                     \
    (always)                                  \
    (never)                                   \
    (paper)                                   \
    (line)

TF_DECLARE_PUBLIC_TOKENS(HdUlrSettingsTokens, HDULR_SETTINGS_TOKENS);

// Colors beside Hydra's own: the lines in mirrors alone, and all the others.
#define HDULR_AOV_TOKENS ((reflection, "line:reflection"))((direct, "line:direct"))
TF_DECLARE_PUBLIC_TOKENS(HdUlrAovTokens, HDULR_AOV_TOKENS);

HdRenderSettingDescriptorList HdUlrSettingDescriptors();

// The active RenderSettings prim, straight from the scene. Not defined when there is none.
//
// Not from a Bprim: that one would not hear of an edit of a product, or of a name that changes with the
// frame. The prim only declares that it depends on its products, and nothing here acts on that.
HdRenderSettingsSchema HdUlrFindRenderSettings(HdRenderIndex const& index);

// The `line:*` attributes of the active RenderSettings prim that have a value.
VtDictionary HdUlrReadStageSettings(HdRenderIndex const& index);

// The lens of a camera, or none where there is no camera, it is no perspective one, it has no f-stop or focus distance,
// or the active RenderSettings prim disables depth of field.
ulr::Lens HdUlrReadLens(HdCamera const* camera, HdRenderIndex const& index);

// A setting that the host has changed from its default wins, then the prim's, then the default.
ulr::Settings HdUlrReadSettings(HdRenderDelegate const& delegate, VtDictionary const& stageSettings);

// Of the settings for motion, those that say at which times a mesh is asked where it was: which motion, how
// long and how many times a frame. The rest is as it is without any setting. For a mesh, which needs no more.
ulr::MotionSettings HdUlrReadMotionSampling(HdRenderDelegate const& delegate, HdRenderIndex const& index);

PXR_NAMESPACE_CLOSE_SCOPE
