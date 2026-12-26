// Point instancers and native instances, flattened to one transform an instance.
#pragma once

#include "core/style.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/tf/hashmap.h>
#include <pxr/base/vt/value.h>
#include <pxr/imaging/hd/instancer.h>

#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

struct HdUlrInstances
{
    std::vector<GfMatrix4d> transforms;
    // The styles that the places of the instances ask for, and which of them each instance has.
    std::vector<ulr::StyleBinding> styles;
    std::vector<int> instanceStyles;
};

class HdUlrInstancer final : public HdInstancer
{
public:
    HdUlrInstancer(HdSceneDelegate* delegate, SdfPath const& id);

    void Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits) override;

    // Each instance of `prototypeId`, those of the instancers above included. None when it is hidden.
    HdUlrInstances ComputeInstances(SdfPath const& prototypeId) const;

private:
    void _ReadStyles(HdRenderIndex const& index);

    bool _visible = true;
    TfHashMap<TfToken, VtValue, TfToken::HashFunctor> _primvars;
    // By the index of an instance, as in HdUlrInstances. A point instancer has one for all.
    std::vector<ulr::StyleBinding> _styles = std::vector<ulr::StyleBinding>(1);
    std::vector<int> _instanceStyles;
};

PXR_NAMESPACE_CLOSE_SCOPE
