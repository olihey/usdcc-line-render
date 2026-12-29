#include "hydra/instancer.h"

#include "hydra/lineStyle.h"

#include <pxr/base/gf/quatd.h>
#include <pxr/base/gf/quatf.h>
#include <pxr/base/gf/quath.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec3h.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/tf/stringUtils.h>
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

HdUsdccNprInstancer::HdUsdccNprInstancer(HdSceneDelegate* delegate, SdfPath const& id) : HdInstancer(delegate, id) {}

void HdUsdccNprInstancer::Sync(HdSceneDelegate* sceneDelegate, HdRenderParam*, HdDirtyBits* dirtyBits)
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
void HdUsdccNprInstancer::_ReadStyles(HdRenderIndex const& index)
{
    _styles.assign(1, usdcc_npr::StyleBinding());
    _instanceStyles.clear();
    _firstLocation = SdfPath();
    const HdSceneIndexBaseRefPtr scene = index.GetTerminalSceneIndex();
    if (!scene)
        return;
    const HdInstancerTopologySchema topology =
        HdInstancerTopologySchema::GetFromParent(scene->GetPrim(GetId()).dataSource);
    HdPathArrayDataSourceHandle const source = topology ? topology.GetInstanceLocations() : nullptr;
    if (!source)
        return;
    std::map<usdcc_npr::StyleBinding, int> known;
    known.emplace(usdcc_npr::StyleBinding(), 0);
    const VtArray<SdfPath> locations = source->GetTypedValue(0.0f);
    if (!locations.empty())
        _firstLocation = locations.AsConst()[0];
    for (SdfPath const& location : locations.AsConst())
    {
        const usdcc_npr::StyleBinding binding = HdUsdccNprReadBinding(index, location);
        const auto [found, isNew] = known.emplace(binding, int(_styles.size()));
        if (isNew)
            _styles.push_back(binding);
        _instanceStyles.push_back(found->second);
    }
}

HdUsdccNprInstances HdUsdccNprInstancer::ComputeInstances(SdfPath const& prototypeId) const
{
    if (!_visible)
        return {};
    // Not const in Hydra, but they only read.
    HdSceneDelegate* delegate = const_cast<HdUsdccNprInstancer*>(this)->GetDelegate();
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
    HdUsdccNprInstances instances;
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

    const HdUsdccNprInstancer* const parent = _FindParent();
    if (!parent)
        return instances;
    const HdUsdccNprInstances outer = parent->ComputeInstances(GetId());
    HdUsdccNprInstances all;
    // Every style here within every style of the parent.
    for (usdcc_npr::StyleBinding const& above : outer.styles)
        for (usdcc_npr::StyleBinding const& own : instances.styles)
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

const HdUsdccNprInstancer* HdUsdccNprInstancer::_FindParent() const
{
    if (GetParentId().IsEmpty())
        return nullptr;
    HdSceneDelegate* delegate = const_cast<HdUsdccNprInstancer*>(this)->GetDelegate();
    return static_cast<const HdUsdccNprInstancer*>(delegate->GetRenderIndex().GetInstancer(GetParentId()));
}

// The path of the first instance of what `path` is part of, which the author of the scene has chosen.
SdfPath HdUsdccNprInstancer::_Rename(SdfPath path) const
{
    for (const HdUsdccNprInstancer* instancer = this; instancer; instancer = instancer->_FindParent())
        if (!instancer->_firstLocation.IsEmpty())
            path = path.ReplacePrefix(instancer->GetId(), instancer->_firstLocation);
    // Hydra's copy of a prototype for one point instancer has a hash of that instancer's path as its name,
    // with a prototype's number in it where the point instancer is part of an instance.
    SdfPath plain = SdfPath::AbsoluteRootPath();
    for (SdfPath const& prefix : path.GetPrefixes())
        if (!TfStringStartsWith(prefix.GetName(), "ForInstancer"))
            plain = plain.AppendChild(prefix.GetNameToken());
    return plain;
}

SdfPathVector HdUsdccNprInstancer::ComputeOrder(SdfPath const& prototypeId) const
{
    SdfPathVector order{_Rename(prototypeId)};
    // Several point instancers may have the same prototype.
    for (const HdUsdccNprInstancer* instancer = this; instancer; instancer = instancer->_FindParent())
        if (instancer->_firstLocation.IsEmpty())
            order.push_back(instancer->_Rename(instancer->GetId()));
    return order;
}

PXR_NAMESPACE_CLOSE_SCOPE
