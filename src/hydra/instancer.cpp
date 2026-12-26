#include "hydra/instancer.h"

#include <pxr/base/gf/quatd.h>
#include <pxr/base/gf/quatf.h>
#include <pxr/base/gf/quath.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec3h.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/vt/array.h>
#include <pxr/imaging/hd/changeTracker.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/sceneDelegate.h>
#include <pxr/imaging/hd/tokens.h>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

// Calls `use` with element `index` of `value`, if it holds an array of `T` that long.
template <class T, class Use>
bool UseElement(VtValue const& value, int index, Use const& use)
{
    if (!value.IsHolding<VtArray<T>>())
        return false;
    VtArray<T> const& array = value.UncheckedGet<VtArray<T>>();
    if (index >= 0 && size_t(index) < array.size())
        use(array.cdata()[index]);
    return true;
}

GfMatrix4d Rotation(GfQuatd const& quaternion)
{
    return GfMatrix4d(1.0).SetRotate(quaternion);
}

}  // namespace

HdUlrInstancer::HdUlrInstancer(HdSceneDelegate* delegate, SdfPath const& id)
    : HdInstancer(delegate, id)
{
}

void HdUlrInstancer::Sync(HdSceneDelegate* sceneDelegate, HdRenderParam*, HdDirtyBits* dirtyBits)
{
    if (*dirtyBits & HdChangeTracker::DirtyVisibility)
        _visible = sceneDelegate->GetVisible(GetId());
    _UpdateInstancer(sceneDelegate, dirtyBits);
    if (HdChangeTracker::IsAnyPrimvarDirty(*dirtyBits, GetId()))
    {
        _primvars.clear();
        for (HdPrimvarDescriptor const& primvar :
             sceneDelegate->GetPrimvarDescriptors(GetId(), HdInterpolationInstance))
            _primvars[primvar.name] = sceneDelegate->Get(GetId(), primvar.name);
    }
}

std::vector<GfMatrix4d> HdUlrInstancer::ComputeTransforms(SdfPath const& prototypeId) const
{
    if (!_visible)
        return {};
    // Not const in Hydra, but they only read.
    HdSceneDelegate* delegate = const_cast<HdUlrInstancer*>(this)->GetDelegate();
    const VtIntArray indices = delegate->GetInstanceIndices(GetId(), prototypeId);
    const GfMatrix4d instancerTransform = delegate->GetInstancerTransform(GetId());
    const auto primvar = [&](TfToken const& name) {
        const auto found = _primvars.find(name);
        return found != _primvars.end() ? found->second : VtValue();
    };
    const VtValue translations = primvar(HdInstancerTokens->instanceTranslations);
    const VtValue rotations = primvar(HdInstancerTokens->instanceRotations);
    const VtValue scales = primvar(HdInstancerTokens->instanceScales);
    const VtValue matrices = primvar(HdInstancerTokens->instanceTransforms);

    // Of one instance, from the inside out: its matrix, scale, rotation, then translation.
    std::vector<GfMatrix4d> transforms;
    transforms.reserve(indices.size());
    for (const int index : indices)
    {
        GfMatrix4d transform = instancerTransform;
        const auto translate = [&](auto const& v) {
            transform = GfMatrix4d(1.0).SetTranslate(GfVec3d(v)) * transform;
        };
        UseElement<GfVec3f>(translations, index, translate) || UseElement<GfVec3d>(translations, index, translate) ||
            UseElement<GfVec3h>(translations, index, translate);
        const auto rotate = [&](auto const& q) { transform = Rotation(GfQuatd(q)) * transform; };
        // Four floats are a quaternion too, the real part first.
        UseElement<GfQuath>(rotations, index, rotate) || UseElement<GfQuatf>(rotations, index, rotate) ||
            UseElement<GfVec4f>(rotations, index, [&](GfVec4f const& q) {
                transform = Rotation(GfQuatd(q[0], q[1], q[2], q[3])) * transform;
            });
        const auto scale = [&](auto const& v) { transform = GfMatrix4d(1.0).SetScale(GfVec3d(v)) * transform; };
        UseElement<GfVec3f>(scales, index, scale) || UseElement<GfVec3d>(scales, index, scale) ||
            UseElement<GfVec3h>(scales, index, scale);
        UseElement<GfMatrix4d>(matrices, index, [&](GfMatrix4d const& m) { transform = m * transform; });
        transforms.push_back(transform);
    }

    if (GetParentId().IsEmpty())
        return transforms;
    const auto* parent = static_cast<HdUlrInstancer*>(delegate->GetRenderIndex().GetInstancer(GetParentId()));
    if (!parent)
        return transforms;
    std::vector<GfMatrix4d> all;
    for (GfMatrix4d const& outer : parent->ComputeTransforms(GetId()))
        for (GfMatrix4d const& inner : transforms)
            all.push_back(inner * outer);
    return all;
}

PXR_NAMESPACE_CLOSE_SCOPE
