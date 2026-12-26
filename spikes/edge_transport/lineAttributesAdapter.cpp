// A keyless usdImaging API schema adapter: usdImaging runs it for every prim, whatever its
// type and whichever schemas it has applied.
//
// It exposes every authored property in the line: namespace as a "line" container on the
// Hydra prim. Attributes keep their value type and relationships become path arrays. An
// edge or line: family GeomSubset also gets its element type and family name, which
// Hydra's own geomSubset schema leaves out.
//
// No USD schema has to be registered for any of this to work.

#include <pxr/base/tf/registryManager.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/base/tf/token.h>
#include <pxr/base/tf/type.h>
#include <pxr/base/vt/array.h>
#include <pxr/imaging/hd/dataSourceLocator.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/relationship.h>
#include <pxr/usd/usdGeom/subset.h>
#include <pxr/usdImaging/usdImaging/apiSchemaAdapter.h>
#include <pxr/usdImaging/usdImaging/dataSourceAttribute.h>

#include <string>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

const TfToken lineToken("line");
const TfToken subsetToken("subset");
const TfToken elementTypeToken("elementType");
const TfToken familyNameToken("familyName");
const std::string linePrefix("line:");
const TfToken usdLineSetToken("LineSet");
const TfToken usdLineStyleToken("LineStyle");
const TfToken hydraLineSetToken("lineSet");
const TfToken hydraLineStyleToken("lineStyle");

// The targets of a relationship, read when asked for.
class RelationshipDataSource final : public HdTypedSampledDataSource<VtArray<SdfPath>>
{
public:
    HD_DECLARE_DATASOURCE(RelationshipDataSource);

    VtValue GetValue(Time shutterOffset) override { return VtValue(GetTypedValue(shutterOffset)); }
    VtArray<SdfPath> GetTypedValue(Time shutterOffset) override
    {
        SdfPathVector targets;
        _relationship.GetForwardedTargets(&targets);
        return VtArray<SdfPath>(targets.begin(), targets.end());
    }
    bool GetContributingSampleTimesForInterval(
        Time startTime, Time endTime, std::vector<Time>* outSampleTimes) override
    {
        return false;
    }

private:
    explicit RelationshipDataSource(const UsdRelationship& relationship)
        : _relationship(relationship)
    {
    }
    UsdRelationship _relationship;
};

// Whether the prim is a subset this renderer cares about: an edge subset, or one in a
// line: family.
bool isLineSubset(const UsdPrim& prim, TfToken* elementType, TfToken* familyName)
{
    const UsdGeomSubset subset(prim);
    if (!subset) {
        return false;
    }
    subset.GetElementTypeAttr().Get(elementType);
    subset.GetFamilyNameAttr().Get(familyName);
    return *elementType == UsdGeomTokens->edge
        || TfStringStartsWith(familyName->GetString(), linePrefix);
}

// The "line" container of one prim. It reads the stage on every call and keeps no values:
// scene indices downstream hold on to a prim's container across edits, so a container that
// copied values when it was made would go stale.
class LineDataSource final : public HdContainerDataSource
{
public:
    HD_DECLARE_DATASOURCE(LineDataSource);

    TfTokenVector GetNames() override
    {
        TfTokenVector names;
        for (const UsdProperty& property : _prim.GetAuthoredPropertiesInNamespace(lineToken)) {
            names.emplace_back(property.GetName().GetString().substr(linePrefix.size()));
        }
        TfToken elementType;
        TfToken familyName;
        if (isLineSubset(_prim, &elementType, &familyName)) {
            names.push_back(subsetToken);
        }
        return names;
    }

    HdDataSourceBaseHandle Get(const TfToken& name) override
    {
        if (name == subsetToken) {
            TfToken elementType;
            TfToken familyName;
            if (!isLineSubset(_prim, &elementType, &familyName)) {
                return nullptr;
            }
            return HdRetainedContainerDataSource::New(
                elementTypeToken, HdRetainedTypedSampledDataSource<TfToken>::New(elementType),
                familyNameToken, HdRetainedTypedSampledDataSource<TfToken>::New(familyName));
        }
        const UsdProperty property = _prim.GetProperty(TfToken(linePrefix + name.GetString()));
        if (const UsdAttribute attribute = property.As<UsdAttribute>()) {
            return UsdImagingDataSourceAttributeNew(
                attribute, _stageGlobals, _prim.GetPath(), HdDataSourceLocator(lineToken, name));
        }
        if (const UsdRelationship relationship = property.As<UsdRelationship>()) {
            return RelationshipDataSource::New(relationship);
        }
        return nullptr;
    }

private:
    LineDataSource(const UsdPrim& prim, const UsdImagingDataSourceStageGlobals& stageGlobals)
        : _prim(prim), _stageGlobals(stageGlobals)
    {
    }
    UsdPrim _prim;
    const UsdImagingDataSourceStageGlobals& _stageGlobals;
};

} // namespace

class LineAttributesAdapter : public UsdImagingAPISchemaAdapter
{
public:
    using BaseAdapter = UsdImagingAPISchemaAdapter;

    // Gives the two line prim types a Hydra type, so that a render delegate can ask for them
    // as sprims. Every other prim keeps the type its own adapter gives it.
    TfToken GetImagingSubprimType(
        UsdPrim const& prim, TfToken const& subprim, TfToken const& appliedInstanceName) override
    {
        if (!subprim.IsEmpty()) {
            return TfToken();
        }
        const TfToken typeName = prim.GetTypeName();
        if (typeName == usdLineSetToken) {
            return hydraLineSetToken;
        }
        if (typeName == usdLineStyleToken) {
            return hydraLineStyleToken;
        }
        return TfToken();
    }

    HdContainerDataSourceHandle GetImagingSubprimData(
        UsdPrim const& prim,
        TfToken const& subprim,
        TfToken const& appliedInstanceName,
        const UsdImagingDataSourceStageGlobals& stageGlobals) override
    {
        if (!subprim.IsEmpty()) {
            return nullptr;
        }

        TfToken elementType;
        TfToken familyName;
        if (prim.GetAuthoredPropertiesInNamespace(lineToken).empty()
            && !isLineSubset(prim, &elementType, &familyName)) {
            return nullptr;
        }
        return HdRetainedContainerDataSource::New(
            lineToken, LineDataSource::New(prim, stageGlobals));
    }

    HdDataSourceLocatorSet InvalidateImagingSubprim(
        UsdPrim const& prim,
        TfToken const& subprim,
        TfToken const& appliedInstanceName,
        TfTokenVector const& properties,
        UsdImagingPropertyInvalidationType invalidationType) override
    {
        HdDataSourceLocatorSet locators;
        if (!subprim.IsEmpty()) {
            return locators;
        }
        for (const TfToken& property : properties) {
            if (TfStringStartsWith(property.GetString(), linePrefix)
                || property == UsdGeomTokens->elementType
                || property == UsdGeomTokens->familyName) {
                // The container is rebuilt as a whole: properties come and go.
                locators.insert(HdDataSourceLocator(lineToken));
                break;
            }
        }
        return locators;
    }
};

TF_REGISTRY_FUNCTION(TfType)
{
    using Adapter = LineAttributesAdapter;
    TfType type = TfType::Define<Adapter, TfType::Bases<Adapter::BaseAdapter>>();
    type.SetFactory<UsdImagingAPISchemaAdapterFactory<Adapter>>();
}

PXR_NAMESPACE_CLOSE_SCOPE
