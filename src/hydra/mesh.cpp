#include "hydra/mesh.h"

#include "hydra/instancer.h"
#include "hydra/renderParam.h"

#include <pxr/base/tf/staticTokens.h>
#include <pxr/imaging/hd/meshUtil.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/sceneDelegate.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/pxOsd/tokens.h>

PXR_NAMESPACE_OPEN_SCOPE

// Authored edges, each a list of pairs of points.
TF_DEFINE_PRIVATE_TOKENS(_tokens,
                         ((forcedEdges, "line:forcedEdges"))
                         ((conditionalEdges, "line:conditionalEdges"))
                         ((suppressedEdges, "line:suppressedEdges")));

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
           HdChangeTracker::DirtyInstanceIndex | HdChangeTracker::DirtyPrimID | HdChangeTracker::DirtyRenderTag;
}

void HdUlrMesh::_InitRepr(TfToken const&, HdDirtyBits*) {}

HdDirtyBits HdUlrMesh::_PropagateDirtyBits(HdDirtyBits bits) const
{
    return bits;
}

void HdUlrMesh::_SetTopology(HdSceneDelegate* sceneDelegate)
{
    HdMeshTopology topology = GetMeshTopology(sceneDelegate);
    topology.SetSubdivTags(GetSubdivTags(sceneDelegate));

    HdMeshUtil util(&topology, GetId());
    VtIntArray primitiveParams;
    util.ComputeTriangleIndices(&_input.triangles, &primitiveParams);
    _input.triangleFaces.resize(primitiveParams.size());
    for (size_t i = 0; i < primitiveParams.size(); ++i)
        _input.triangleFaces[i] = HdMeshUtil::DecodeFaceIndexFromCoarseFaceParam(primitiveParams.cdata()[i]);

    _input.faceParts.clear();
    HdGeomSubsets const& subsets = topology.GetGeomSubsets();
    if (!subsets.empty())
        _input.faceParts.assign(size_t(topology.GetNumFaces()), -1);
    for (size_t s = 0; s < subsets.size(); ++s)
        for (const int face : subsets[s].indices)
            if (face >= 0 && size_t(face) < _input.faceParts.size())
                _input.faceParts[size_t(face)] = int(s);

    const TfToken scheme = topology.GetScheme();
    _input.smooth = scheme == PxOsdOpenSubdivTokens->catmullClark || scheme == PxOsdOpenSubdivTokens->loop;
    _input.sharpPairs.clear();
    if (_input.smooth)
        _input.sharpPairs = CreasePairs(topology.GetSubdivTags());
}

void HdUlrMesh::Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits,
                     TfToken const&)
{
    SdfPath const& id = GetId();
    ulr::Scene* scene = static_cast<HdUlrRenderParam*>(renderParam)->EditScene();

    bool rebuild = false;
    if (HdChangeTracker::IsTopologyDirty(*dirtyBits, id) || HdChangeTracker::IsSubdivTagsDirty(*dirtyBits, id))
    {
        _SetTopology(sceneDelegate);
        rebuild = true;
    }
    if (HdChangeTracker::IsPrimvarDirty(*dirtyBits, id, HdTokens->points))
    {
        _input.points = sceneDelegate->Get(id, HdTokens->points).GetWithDefault<VtVec3fArray>();
        rebuild = true;
    }
    const auto readPairs = [&](TfToken const& name, VtIntArray* pairs) {
        if (!HdChangeTracker::IsPrimvarDirty(*dirtyBits, id, name))
            return;
        VtIntArray value = sceneDelegate->Get(id, name).GetWithDefault<VtIntArray>();
        if (value == *pairs)
            return;
        *pairs = std::move(value);
        rebuild = true;
    };
    readPairs(_tokens->forcedEdges, &_input.forcedPairs);
    readPairs(_tokens->conditionalEdges, &_input.conditionalPairs);
    readPairs(_tokens->suppressedEdges, &_input.suppressedPairs);
    if (rebuild)
        _mesh->build(_input);

    _UpdateVisibility(sceneDelegate, dirtyBits);
    _UpdateInstancer(sceneDelegate, dirtyBits);
    HdInstancer::_SyncInstancerAndParents(sceneDelegate->GetRenderIndex(), GetInstancerId());
    const GfMatrix4d transform = sceneDelegate->GetTransform(id);
    _mesh->instances.clear();
    if (IsVisible())
    {
        if (GetInstancerId().IsEmpty())
            _mesh->instances.push_back(transform);
        else if (const auto* instancer = static_cast<HdUlrInstancer*>(
                     sceneDelegate->GetRenderIndex().GetInstancer(GetInstancerId())))
            for (GfMatrix4d const& instance : instancer->ComputeTransforms(id))
                _mesh->instances.push_back(transform * instance);
    }
    _mesh->primId = GetPrimId();
    _mesh->renderTag = GetRenderTag();
    scene->setMesh(id, _mesh);

    *dirtyBits &= HdChangeTracker::Varying;
}

void HdUlrMesh::UpdateRenderTag(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam)
{
    HdRprim::UpdateRenderTag(sceneDelegate, renderParam);
    if (GetRenderTag() == _mesh->renderTag)
        return;
    static_cast<HdUlrRenderParam*>(renderParam)->EditScene();
    _mesh->renderTag = GetRenderTag();
}

void HdUlrMesh::Finalize(HdRenderParam* renderParam)
{
    static_cast<HdUlrRenderParam*>(renderParam)->EditScene()->removeMesh(GetId());
}

PXR_NAMESPACE_CLOSE_SCOPE
