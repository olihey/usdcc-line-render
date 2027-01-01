#include "hydra/points.h"

#include <pxr/imaging/hd/extComputationUtils.h>
#include <pxr/imaging/hd/tokens.h>

PXR_NAMESPACE_OPEN_SCOPE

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

PXR_NAMESPACE_CLOSE_SCOPE
