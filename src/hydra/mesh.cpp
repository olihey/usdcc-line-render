#include "hydra/mesh.h"

#include "hydra/implicitSurfaceSceneIndexPlugin.h"
#include "hydra/instancer.h"
#include "hydra/lineStyle.h"
#include "hydra/renderParam.h"

#include <pxr/base/tf/staticTokens.h>
#include <pxr/imaging/hd/capsuleSchema.h>
#include <pxr/imaging/hd/coneSchema.h>
#include <pxr/imaging/hd/cylinderSchema.h>
#include <pxr/imaging/hd/extComputationUtils.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/sceneDelegate.h>
#include <pxr/imaging/hd/sceneIndex.h>
#include <pxr/imaging/hd/sphereSchema.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/pxOsd/tokens.h>

#include <algorithm>
#include <utility>

PXR_NAMESPACE_OPEN_SCOPE

// Authored edges, each a list of pairs of points.
TF_DEFINE_PRIVATE_TOKENS(_tokens,
                         ((forcedEdges, "line:forcedEdges"))
                         ((conditionalEdges, "line:conditionalEdges"))
                         ((suppressedEdges, "line:suppressedEdges"))
                         // Whether its flat faces are mirrors, whatever its materials are.
                         ((mirror, "line:mirror"))
                         // How much of what is behind it shows through, from 0 to 1, whatever its materials are.
                         ((transmission, "line:transmission")));

namespace {

// The edges of a subdivision surface's creases, as pairs of points.
std::vector<int> CreasePairs(PxOsdSubdivTags const& tags)
{
    std::vector<int> pairs;
    const VtIntArray indices = tags.GetCreaseIndices();
    const VtIntArray lengths = tags.GetCreaseLengths();
    const VtFloatArray weights = tags.GetCreaseWeights();
    // One weight a crease, or one for each of its edges.
    const bool perCrease = weights.size() == lengths.size();
    size_t start = 0, edge = 0;
    for (size_t c = 0; c < lengths.size(); ++c)
    {
        const size_t length = size_t(std::max(lengths[c], 0));
        for (size_t i = 0; i + 1 < length && start + i + 1 < indices.size(); ++i, ++edge)
        {
            const size_t weight = perCrease ? c : edge;
            if (weight < weights.size() && weights[weight] > 0.0f)
            {
                pairs.push_back(indices[start + i]);
                pairs.push_back(indices[start + i + 1]);
            }
        }
        start += length;
    }
    return pairs;
}

double Read(HdDoubleDataSourceHandle const& source, double fallback)
{
    return source ? source->GetTypedValue(0.0f) : fallback;
}

// The sphere, cylinder, cone or capsule a prim is, or null.
std::shared_ptr<const ulr::RoundShape> ReadRoundShape(HdRenderIndex const& index, SdfPath const& id)
{
    using Shape = ulr::RoundShape;
    const HdSceneIndexBaseRefPtr scene = index.GetTerminalSceneIndex();
    HdContainerDataSourceHandle const prim = scene ? scene->GetPrim(id).dataSource : nullptr;
    HdContainerDataSourceHandle const parent =
        prim ? HdContainerDataSource::Cast(prim->Get(HdUlrShapeTokens->roundShape)) : nullptr;
    if (!parent)
        return nullptr;
    const auto axis = [](HdTokenDataSourceHandle const& source) {
        const TfToken name = source ? source->GetTypedValue(0.0f) : TfToken();
        return name == HdCylinderSchemaTokens->X ? 0 : name == HdCylinderSchemaTokens->Y ? 1 : 2;
    };
    if (const auto sphere = HdSphereSchema::GetFromParent(parent))
    {
        const double radius = Read(sphere.GetRadius(), 1.0);
        return std::make_shared<Shape>(Shape::Kind::kSphere, 2, 2.0 * radius, radius, radius);
    }
    if (const auto cone = HdConeSchema::GetFromParent(parent))
        return std::make_shared<Shape>(Shape::Kind::kCylinder, axis(cone.GetAxis()), Read(cone.GetHeight(), 2.0),
                                       Read(cone.GetRadius(), 1.0), 0.0);
    // These two have either one radius or two.
    const auto taper = [&](auto const& shape, Shape::Kind kind, double fallback) {
        const double radius = Read(shape.GetRadius(), fallback);
        return std::make_shared<Shape>(kind, axis(shape.GetAxis()), Read(shape.GetHeight(), 2.0 * fallback),
                                       Read(shape.GetRadiusBottom(), radius), Read(shape.GetRadiusTop(), radius));
    };
    if (const auto cylinder = HdCylinderSchema::GetFromParent(parent))
        return taper(cylinder, Shape::Kind::kCylinder, 1.0);
    if (const auto capsule = HdCapsuleSchema::GetFromParent(parent))
        return taper(capsule, Shape::Kind::kCapsule, 0.5);
    return nullptr;
}

// The points of a mesh. A skeleton or blend shapes leave none on the prim, only the computation of them.
VtVec3fArray ReadPoints(HdSceneDelegate* sceneDelegate, SdfPath const& id)
{
    for (HdExtComputationPrimvarDescriptor const& primvar :
         sceneDelegate->GetExtComputationPrimvarDescriptors(id, HdInterpolationVertex))
    {
        if (primvar.name != HdTokens->points)
            continue;
        const HdExtComputationUtils::ValueStore values =
            HdExtComputationUtils::GetComputedPrimvarValues({primvar}, sceneDelegate);
        const auto points = values.find(HdTokens->points);
        if (points != values.end() && points->second.IsHolding<VtVec3fArray>())
            return points->second.UncheckedGet<VtVec3fArray>();
    }
    return sceneDelegate->Get(id, HdTokens->points).GetWithDefault<VtVec3fArray>();
}

}  // namespace

HdUlrMesh::HdUlrMesh(SdfPath const& id)
    : HdMesh(id)
{
}

HdDirtyBits HdUlrMesh::GetInitialDirtyBitsMask() const
{
    return HdChangeTracker::Clean | HdChangeTracker::InitRepr | HdChangeTracker::DirtyPoints |
           HdChangeTracker::DirtyTopology | HdChangeTracker::DirtyTransform | HdChangeTracker::DirtyVisibility |
           HdChangeTracker::DirtyPrimvar | HdChangeTracker::DirtySubdivTags | HdChangeTracker::DirtyInstancer |
           HdChangeTracker::DirtyInstanceIndex | HdChangeTracker::DirtyPrimID | HdChangeTracker::DirtyRenderTag |
           HdChangeTracker::DirtyMaterialId | HdChangeTracker::DirtyDoubleSided;
}

void HdUlrMesh::_InitRepr(TfToken const&, HdDirtyBits*) {}

HdDirtyBits HdUlrMesh::_PropagateDirtyBits(HdDirtyBits bits) const
{
    return bits;
}

bool HdUlrMesh::_SetTopology(HdSceneDelegate* sceneDelegate)
{
    HdMeshTopology topology = GetMeshTopology(sceneDelegate);
    topology.SetSubdivTags(GetSubdivTags(sceneDelegate));
    if (topology == _topology)
        return false;
    _topology = topology;

    _polygons.counts = topology.GetFaceVertexCounts();
    _polygons.indices = topology.GetFaceVertexIndices();
    _polygons.holes = topology.GetHoleIndices();
    _polygons.leftHanded = topology.GetOrientation() == HdTokens->leftHanded;

    _input.faceParts.clear();
    HdGeomSubsets const& subsets = topology.GetGeomSubsets();
    if (!subsets.empty())
        _input.faceParts.assign(size_t(topology.GetNumFaces()), -1);
    for (size_t s = 0; s < subsets.size(); ++s)
        for (const int face : subsets[s].indices)
            if (face >= 0 && size_t(face) < _input.faceParts.size())
                _input.faceParts[size_t(face)] = int(s);
    // Only some of the subsets may have a material of their own.
    std::vector<int> withMaterial(_input.faceParts.size(), -1);
    _mirror.partMaterials.clear();
    for (HdGeomSubset const& subset : subsets)
    {
        if (subset.materialId.IsEmpty())
            continue;
        for (const int face : subset.indices)
            if (face >= 0 && size_t(face) < withMaterial.size())
                withMaterial[size_t(face)] = int(_mirror.partMaterials.size());
        _mirror.partMaterials.push_back(subset.materialId);
    }
    _mirror.faceParts = _mirror.partMaterials.empty()
                            ? nullptr
                            : std::make_shared<const std::vector<int>>(std::move(withMaterial));

    const TfToken scheme = topology.GetScheme();
    _input.smooth = scheme == PxOsdOpenSubdivTokens->catmullClark || scheme == PxOsdOpenSubdivTokens->loop;
    _input.sharpPairs.clear();
    if (_input.smooth)
        _input.sharpPairs = CreasePairs(topology.GetSubdivTags());
    return true;
}

void HdUlrMesh::_Build(bool sameTopology)
{
    // The one before may be at work in a frame that is still being drawn.
    _mesh = std::make_shared<ulr::Mesh>();
    if (_shape)
    {
        _mesh->setSurface(_shape);
        return;
    }
    // Not by HdMeshUtil: it makes fans, which cover the bays of a face and lose sides on a line.
    ulr::triangulate(_polygons, _input.points, &_input.triangles, &_input.triangleFaces);
    // Which points are at one place may change with the points, but not in a mesh that is only posed.
    if (!sameTopology)
        _subdivision = nullptr;
    if (_input.smooth && !_subdivision && !_input.points.empty())
        _subdivision = ulr::SubdivisionTopology::create(_topology.GetPxOsdMeshTopology(), _input);
    if (_input.smooth && _subdivision && _subdivision->pointCount() <= _input.points.size())
        _mesh->setSurface(std::make_shared<ulr::Subdivision>(_subdivision, _input));
    else
        _mesh->build(_input);
}

// Hydra marks all of a prim as dirty when anything above it is composed again, such as for a reference
// to another line style. Building the geometry takes far longer than comparing it.
void HdUlrMesh::_SyncGeometry(HdSceneDelegate* sceneDelegate, HdDirtyBits dirtyBits)
{
    SdfPath const& id = GetId();
    const bool isTopologyDirty =
        HdChangeTracker::IsTopologyDirty(dirtyBits, id) || HdChangeTracker::IsSubdivTagsDirty(dirtyBits, id);
    const bool arePointsDirty = HdChangeTracker::IsPrimvarDirty(dirtyBits, id, HdTokens->points);
    bool hasChanged = !_isBuilt, sameTopology = !isTopologyDirty;
    if (isTopologyDirty && _SetTopology(sceneDelegate))
        hasChanged = true;
    if (arePointsDirty)
    {
        VtVec3fArray points = ReadPoints(sceneDelegate, id);
        if (points != _input.points)
        {
            _input.points = std::move(points);
            hasChanged = true;
        }
    }
    const auto readPairs = [&](TfToken const& name, VtIntArray* pairs) {
        if (!HdChangeTracker::IsPrimvarDirty(dirtyBits, id, name))
            return;
        VtIntArray value = sceneDelegate->Get(id, name).GetWithDefault<VtIntArray>();
        if (value == *pairs)
            return;
        *pairs = std::move(value);
        hasChanged = true;
        sameTopology = false;
    };
    readPairs(_tokens->forcedEdges, &_input.forcedPairs);
    readPairs(_tokens->conditionalEdges, &_input.conditionalPairs);
    readPairs(_tokens->suppressedEdges, &_input.suppressedPairs);
    if (isTopologyDirty || arePointsDirty)
    {
        // A scene index made a mesh of what was a round shape, with few sides. The shape is still there.
        const std::shared_ptr<const ulr::RoundShape> shape = ReadRoundShape(sceneDelegate->GetRenderIndex(), id);
        if (bool(shape) != bool(_shape) || (shape && !(*shape == *_shape)))
            hasChanged = true;
        _shape = shape;
    }
    if (!hasChanged)
        return;
    _Build(sameTopology);
    _isBuilt = true;
}

void HdUlrMesh::_SyncMirror(HdSceneDelegate* sceneDelegate, HdDirtyBits dirtyBits)
{
    SdfPath const& id = GetId();
    if (dirtyBits & HdChangeTracker::DirtyMaterialId)
        _mirror.material = sceneDelegate->GetMaterialId(id);
    if (HdChangeTracker::IsDoubleSidedDirty(dirtyBits, id))
        _mirror.isDoubleSided = sceneDelegate->GetDoubleSided(id);
    if (HdChangeTracker::IsPrimvarDirty(dirtyBits, id, _tokens->transmission))
    {
        const VtValue value = VtValue::Cast<float>(sceneDelegate->Get(id, _tokens->transmission));
        _transmission = value.IsHolding<float>() ? std::optional<float>(value.UncheckedGet<float>()) : std::nullopt;
    }
    if (!HdChangeTracker::IsPrimvarDirty(dirtyBits, id, _tokens->mirror))
        return;
    const VtValue value = VtValue::Cast<bool>(sceneDelegate->Get(id, _tokens->mirror));
    _mirror.isMirror = value.IsHolding<bool>() ? std::optional<bool>(value.UncheckedGet<bool>()) : std::nullopt;
}

void HdUlrMesh::Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits,
                     TfToken const&)
{
    SdfPath const& id = GetId();
    _SyncGeometry(sceneDelegate, *dirtyBits);
    _SyncMirror(sceneDelegate, *dirtyBits);

    _UpdateVisibility(sceneDelegate, dirtyBits);
    _UpdateInstancer(sceneDelegate, dirtyBits);
    HdInstancer::_SyncInstancerAndParents(sceneDelegate->GetRenderIndex(), GetInstancerId());
    const GfMatrix4d transform = sceneDelegate->GetTransform(id);
    // The scene index reports a change of the styles as one of a primvar.
    if (HdChangeTracker::IsPrimvarDirty(*dirtyBits, id, HdUlrLineTokens->lineBinding))
        _styles = HdUlrReadBinding(sceneDelegate->GetRenderIndex(), id);
    _placement = {};
    if (IsVisible())
    {
        if (GetInstancerId().IsEmpty())
        {
            _placement.instances.push_back(transform);
            _placement.styles.push_back(_styles);
            _placement.instanceStyles.push_back(0);
        }
        else if (const auto* instancer = static_cast<HdUlrInstancer*>(
                     sceneDelegate->GetRenderIndex().GetInstancer(GetInstancerId())))
        {
            HdUlrInstances instances = instancer->ComputeInstances(id);
            for (GfMatrix4d const& instance : instances.transforms)
                _placement.instances.push_back(transform * instance);
            for (ulr::StyleBinding const& above : instances.styles)
                _placement.styles.push_back(_styles.over(above));
            _placement.instanceStyles = std::move(instances.instanceStyles);
            _placement.order = instancer->ComputeOrder(id);
        }
    }
    _placement.primId = GetPrimId();
    _placement.renderTag = GetRenderTag();
    _placement.mirror = _mirror;
    _placement.transmission = _transmission;
    static_cast<HdUlrRenderParam*>(renderParam)->EditScene()->setMesh(id, _mesh, _placement);

    *dirtyBits &= HdChangeTracker::Varying;
}

void HdUlrMesh::UpdateRenderTag(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam)
{
    HdRprim::UpdateRenderTag(sceneDelegate, renderParam);
    // The first Sync() reads it too.
    if (!_isBuilt || GetRenderTag() == _placement.renderTag)
        return;
    _placement.renderTag = GetRenderTag();
    static_cast<HdUlrRenderParam*>(renderParam)->EditScene()->setMesh(GetId(), _mesh, _placement);
}

void HdUlrMesh::Finalize(HdRenderParam* renderParam)
{
    static_cast<HdUlrRenderParam*>(renderParam)->EditScene()->removeMesh(GetId());
}

PXR_NAMESPACE_CLOSE_SCOPE
