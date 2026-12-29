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

struct HdUsdccNprInstances
{
    std::vector<GfMatrix4d> transforms;
    // The styles that the places of the instances ask for, and which of them each instance has.
    std::vector<usdcc_npr::StyleBinding> styles;
    std::vector<int> instanceStyles;
};

class HdUsdccNprInstancer final : public HdInstancer
{
public:
    HdUsdccNprInstancer(HdSceneDelegate* delegate, SdfPath const& id);

    void Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits) override;

    // Each instance of `prototypeId`, those of the instancers above included. None when it is hidden.
    HdUsdccNprInstances ComputeInstances(SdfPath const& prototypeId) const;

    // What `prototypeId` comes after others by, for usdcc_npr::Placement. USD numbers the prototypes of native
    // instances in another order each time it opens a stage, and their numbers are part of the paths.
    SdfPathVector ComputeOrder(SdfPath const& prototypeId) const;

private:
    void _ReadStyles(HdRenderIndex const& index);
    const HdUsdccNprInstancer* _FindParent() const;
    SdfPath _Rename(SdfPath path) const;

    bool _visible = true;
    TfHashMap<TfToken, VtValue, TfToken::HashFunctor> _primvars;
    // By the index of an instance, as in HdUsdccNprInstances. A point instancer has one for all.
    std::vector<usdcc_npr::StyleBinding> _styles = std::vector<usdcc_npr::StyleBinding>(1);
    std::vector<int> _instanceStyles;
    SdfPath _firstLocation;  // where the first of native instances is, empty for a point instancer
};

PXR_NAMESPACE_CLOSE_SCOPE
