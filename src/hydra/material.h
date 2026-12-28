// Materials. All that counts here is whether something is a mirror where it is flat, and how much of what is behind
// it shows through.
#pragma once

#include <pxr/pxr.h>
#include <pxr/imaging/hd/material.h>

PXR_NAMESPACE_OPEN_SCOPE

class HdUlrMaterial final : public HdMaterial
{
public:
    explicit HdUlrMaterial(SdfPath const& id) : HdMaterial(id) {}

    HdDirtyBits GetInitialDirtyBitsMask() const override { return AllDirty; }
    void Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits) override;
    void Finalize(HdRenderParam* renderParam) override;
};

PXR_NAMESPACE_CLOSE_SCOPE
