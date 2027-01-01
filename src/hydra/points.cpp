#include "hydra/points.h"

#include <pxr/imaging/hd/basisCurvesSchema.h>
#include <pxr/imaging/hd/basisCurvesTopologySchema.h>
#include <pxr/imaging/hd/extComputationPrimvarsSchema.h>
#include <pxr/imaging/hd/extComputationInputComputationSchema.h>
#include <pxr/imaging/hd/extComputationSchema.h>
#include <pxr/imaging/hd/extComputationUtils.h>
#include <pxr/imaging/hd/meshSchema.h>
#include <pxr/imaging/hd/meshTopologySchema.h>
#include <pxr/imaging/hd/primvarsSchema.h>
#include <pxr/imaging/hd/sceneIndex.h>
#include <pxr/imaging/hd/tokens.h>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

TF_DEFINE_PRIVATE_TOKENS(_tokens, (Pref)(rest)(restPoints));

// Before all samples, where a source has the value of the first one. That is the same one for every frame.
constexpr HdSampledDataSource::Time kFirst = -1e9f;

template <class T>
T ReadAt(HdSampledDataSourceHandle const& source, HdSampledDataSource::Time time)
{
    VtValue value = source ? source->GetValue(time) : VtValue();
    return value.IsHolding<T>() ? value.UncheckedRemove<T>() : VtValue::Cast<T>(value).template GetWithDefault<T>();
}

// The points that a computation starts from, or one that it has its inputs from. A skeleton and blend shapes have two.
VtVec3fArray ReadComputedRest(HdSceneIndexBaseRefPtr const& scene, SdfPath const& computation, int depth = 0)
{
    constexpr int kMostSteps = 4;
    HdExtComputationSchema const schema = HdExtComputationSchema::GetFromParent(scene->GetPrim(computation).dataSource);
    if (!schema || depth >= kMostSteps)
        return {};
    if (HdSampledDataSourceContainerSchema const values = schema.GetInputValues())
        if (VtVec3fArray points = ReadAt<VtVec3fArray>(values.Get(_tokens->restPoints), kFirst); !points.empty())
            return points;
    if (HdExtComputationInputComputationContainerSchema const inputs = schema.GetInputComputations())
        for (TfToken const& name : inputs.GetNames())
            if (HdPathDataSourceHandle const from = inputs.Get(name).GetSourceComputation())
                if (VtVec3fArray points = ReadComputedRest(scene, from->GetTypedValue(0.0f), depth + 1); !points.empty())
                    return points;
    return {};
}

}  // namespace

VtVec3fArray HdUsdccNprReadPoints(HdSceneDelegate* sceneDelegate, SdfPath const& id)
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

VtVec3fArray HdUsdccNprReadRest(HdRenderIndex const& index, SdfPath const& id, VtVec3fArray const& points, bool* isMissed)
{
    *isMissed = false;
    const HdSceneIndexBaseRefPtr scene = index.GetTerminalSceneIndex();
    HdContainerDataSourceHandle const prim = scene ? scene->GetPrim(id).dataSource : nullptr;
    HdPrimvarsSchema const primvars = HdPrimvarsSchema::GetFromParent(prim);
    if (!prim || points.empty())
        return {};
    if (primvars)
        for (TfToken const& name : {_tokens->Pref, _tokens->rest})
            if (HdPrimvarSchema const primvar = primvars.GetPrimvar(name))
                if (VtVec3fArray rest = ReadAt<VtVec3fArray>(primvar.GetPrimvarValue(), 0.0f); rest.size() == points.size())
                    return rest;
    if (HdExtComputationPrimvarsSchema const computed = HdExtComputationPrimvarsSchema::GetFromParent(prim))
        if (HdExtComputationPrimvarSchema const primvar = computed.GetExtComputationPrimvar(HdTokens->points))
            if (HdPathDataSourceHandle const from = primvar.GetSourceComputation())
            {
                VtVec3fArray rest = ReadComputedRest(scene, from->GetTypedValue(0.0f));
                *isMissed = rest.size() != points.size();
                return *isMissed ? VtVec3fArray() : rest;
            }
    HdPrimvarSchema const primvar = primvars ? primvars.GetPrimvar(HdTokens->points) : HdPrimvarSchema(nullptr);
    VtVec3fArray rest = primvar ? ReadAt<VtVec3fArray>(primvar.GetPrimvarValue(), kFirst) : VtVec3fArray();
    if (rest.empty() || rest == points)
        return {};
    // With other faces, or other curves, the points are others, too.
    HdMeshTopologySchema const faces = HdMeshSchema::GetFromParent(prim).GetTopology();
    HdBasisCurvesTopologySchema const curves = HdBasisCurvesSchema::GetFromParent(prim).GetTopology();
    const auto isSame = [](HdSampledDataSourceHandle const& source) {
        return ReadAt<VtIntArray>(source, kFirst) == ReadAt<VtIntArray>(source, 0.0f);
    };
    *isMissed = rest.size() != points.size() ||
                (faces && (!isSame(faces.GetFaceVertexCounts()) || !isSame(faces.GetFaceVertexIndices()))) ||
                (curves && (!isSame(curves.GetCurveVertexCounts()) || !isSame(curves.GetCurveIndices())));
    return *isMissed ? VtVec3fArray() : rest;
}

PXR_NAMESPACE_CLOSE_SCOPE
