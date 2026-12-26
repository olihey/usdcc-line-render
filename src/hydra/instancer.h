// Point instancers and native instances, flattened to one transform an instance.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/tf/hashmap.h>
#include <pxr/base/vt/value.h>
#include <pxr/imaging/hd/instancer.h>

#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

class HdUlrInstancer final : public HdInstancer
{
public:
    HdUlrInstancer(HdSceneDelegate* delegate, SdfPath const& id);

    void Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits) override;

    // Where each instance of `prototypeId` is, those of the instancers above included. None when
    // it is hidden.
    std::vector<GfMatrix4d> ComputeTransforms(SdfPath const& prototypeId) const;

private:
    bool _visible = true;
    TfHashMap<TfToken, VtValue, TfToken::HashFunctor> _primvars;
};

PXR_NAMESPACE_CLOSE_SCOPE
