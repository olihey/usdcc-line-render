#include "hydra/instancer.h"

#include "hydra/lineStyle.h"

#include <pxr/base/gf/quatd.h>
#include <pxr/base/gf/quatf.h>
#include <pxr/base/gf/quath.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec3h.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/vt/array.h>
#include <pxr/imaging/hd/changeTracker.h>
#include <pxr/imaging/hd/instancerTopologySchema.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/sceneDelegate.h>
#include <pxr/imaging/hd/sceneIndex.h>
#include <pxr/imaging/hd/tokens.h>

#include <map>
#include <utility>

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
    // The scene index reports a change of an instance's styles as one of which instances there are. An
    // instance that only moves changes a primvar, and there may be a great many to read styles for.
    if (HdChangeTracker::IsInstanceIndexDirty(*dirtyBits, GetId()))
        _ReadStyles(sceneDelegate->GetRenderIndex());
}

// Native instances share the prims below them, which so can't inherit from the place of one instance.
// Hydra keeps the paths of those places, where the styles from further up have arrived already.
void HdUlrInstancer::_ReadStyles(HdRenderIndex const& index)
{
    _styles.assign(1, ulr::StyleBinding());
    _instanceStyles.clear();
    const HdSceneIndexBaseRefPtr scene = index.GetTerminalSceneIndex();
    if (!scene)
        return;
    const HdInstancerTopologySchema topology =
        HdInstancerTopologySchema::GetFromParent(scene->GetPrim(GetId()).dataSource);
    HdPathArrayDataSourceHandle const source = topology ? topology.GetInstanceLocations() : nullptr;
    if (!source)
        return;
    std::map<ulr::StyleBinding, int> known;
    known.emplace(ulr::StyleBinding(), 0);
    for (SdfPath const& location : source->GetTypedValue(0.0f))
    {
        const ulr::StyleBinding binding = HdUlrReadBinding(index, location);
        const auto [found, isNew] = known.emplace(binding, int(_styles.size()));
        if (isNew)
            _styles.push_back(binding);
        _instanceStyles.push_back(found->second);
    }
}

HdUlrInstances HdUlrInstancer::ComputeInstances(SdfPath const& prototypeId) const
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
    HdUlrInstances instances;
    instances.styles = _styles;
    instances.transforms.reserve(indices.size());
    instances.instanceStyles.reserve(indices.size());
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
        instances.transforms.push_back(transform);
        const bool hasStyles = index >= 0 && size_t(index) < _instanceStyles.size();
        instances.instanceStyles.push_back(hasStyles ? _instanceStyles[size_t(index)] : 0);
    }

    if (GetParentId().IsEmpty())
        return instances;
    const auto* parent = static_cast<HdUlrInstancer*>(delegate->GetRenderIndex().GetInstancer(GetParentId()));
    if (!parent)
        return instances;
    const HdUlrInstances outer = parent->ComputeInstances(GetId());
    HdUlrInstances all;
    // Every style here within every style of the parent.
    for (ulr::StyleBinding const& above : outer.styles)
        for (ulr::StyleBinding const& own : instances.styles)
            all.styles.push_back(own.over(above));
    for (size_t o = 0; o < outer.transforms.size(); ++o)
        for (size_t i = 0; i < instances.transforms.size(); ++i)
        {
            all.transforms.push_back(instances.transforms[i] * outer.transforms[o]);
            all.instanceStyles.push_back(outer.instanceStyles[o] * int(instances.styles.size()) +
                                         instances.instanceStyles[i]);
        }
    return all;
}

PXR_NAMESPACE_CLOSE_SCOPE
