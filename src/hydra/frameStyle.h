// Full-frame styles of objects in Hydra: FrameStyle prims, and the prims that ask for them.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/vt/dictionary.h>
#include <pxr/imaging/hd/changeTracker.h>
#include <pxr/imaging/hd/sceneIndex.h>
#include <pxr/imaging/hd/sprim.h>
#include <pxr/usd/sdf/path.h>

PXR_NAMESPACE_OPEN_SCOPE

// The FrameStyle that a prim or one of its parents asks for by `npr:frame:style`. Empty if none does, and the root for
// a relationship without a target, which asks for the style of the frame. A native instance's parents end at the root
// of what is instanced.
SdfPath HdUsdccNprReadFrameBinding(HdSceneIndexBase const& scene, SdfPath const& id);

// All the styles that prims ask for. This looks at every prim.
SdfPathSet HdUsdccNprFindFrameBindings(HdSceneIndexBase const& scene);

class HdUsdccNprFrameStyle final : public HdSprim
{
public:
    explicit HdUsdccNprFrameStyle(SdfPath const& id) : HdSprim(id) {}

    HdDirtyBits GetInitialDirtyBitsMask() const override { return HdChangeTracker::AllDirty; }
    void Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits) override;
    void Finalize(HdRenderParam* renderParam) override;
};

PXR_NAMESPACE_CLOSE_SCOPE
