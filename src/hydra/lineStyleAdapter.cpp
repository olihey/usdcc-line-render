// Brings line styles, the frame styles of objects, and the line settings of RenderSettings prims, from a USD stage to Hydra.
// usdImaging runs this adapter for every prim, as it is registered without a schema, so none has to be
// installed for the attributes to arrive. Where ours are (see schemas/), a prim has every attribute they
// declare. What nobody authored is left out all the same: a default would win over the styles and the settings
// further up.
//
// Scene indices downstream keep a prim's container across edits. So the data sources here read the
// stage each time they are asked, and hold no values.
#include "hydra/lineStyle.h"

#include <pxr/base/tf/stringUtils.h>
#include <pxr/base/tf/type.h>
#include <pxr/base/vt/array.h>
#include <pxr/imaging/hd/dataSourceLocator.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/usd/ar/resolver.h>
#include <pxr/usd/sdf/assetPath.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/path.h>
#include <pxr/usd/sdf/propertySpec.h>
#include <pxr/usd/sdf/types.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/relationship.h>
#include <pxr/usdImaging/usdImaging/apiSchemaAdapter.h>
#include <pxr/usdImaging/usdImaging/dataSourceStageGlobals.h>

#include <string>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

const std::string kPrefix = "npr:";

bool IsLineStyle(UsdPrim const& prim)
{
    static const TfToken typeName("LineStyle");
    return prim.GetTypeName() == typeName;
}

bool IsFrameStyle(UsdPrim const& prim)
{
    static const TfToken typeName("FrameStyle");
    return prim.GetTypeName() == typeName;
}

// Whether a prim says itself how something looks. Any other can ask for a style.
bool HasLook(UsdPrim const& prim)
{
    static const TfToken renderSettings("RenderSettings");
    return IsLineStyle(prim) || IsFrameStyle(prim) || prim.GetTypeName() == renderSettings;
}

// The targets of a relationship. Hydra moves such paths along with the prims of an instance.
class RelationshipDataSource final : public HdTypedSampledDataSource<VtArray<SdfPath>>
{
public:
    HD_DECLARE_DATASOURCE(RelationshipDataSource);

    VtValue GetValue(Time shutterOffset) override { return VtValue(GetTypedValue(shutterOffset)); }
    VtArray<SdfPath> GetTypedValue(Time) override
    {
        SdfPathVector targets;
        _relationship.GetForwardedTargets(&targets);
        return VtArray<SdfPath>(targets.begin(), targets.end());
    }
    bool GetContributingSampleTimesForInterval(Time, Time, std::vector<Time>*) override { return false; }

private:
    explicit RelationshipDataSource(UsdRelationship const& relationship) : _relationship(relationship) {}

    UsdRelationship _relationship;
};

// An attribute's value in the type it was authored in. That may be another one than a schema's, such as a double
// for a width, and usdImaging's own source for attributes has the schema's default then.
class AttributeDataSource final : public HdSampledDataSource
{
public:
    HD_DECLARE_DATASOURCE(AttributeDataSource);

    VtValue GetValue(Time shutterOffset) override
    {
        VtValue value;
        const UsdTimeCode time = _stageGlobals.GetTime();
        _attribute.Get(&value, time.IsNumeric() ? UsdTimeCode(time.GetValue() + shutterOffset) : time);
        return value;
    }
    bool GetContributingSampleTimesForInterval(Time, Time, std::vector<Time>*) override { return false; }

private:
    AttributeDataSource(UsdAttribute const& attribute, UsdImagingDataSourceStageGlobals const& stageGlobals)
        : _attribute(attribute), _stageGlobals(stageGlobals)
    {
    }

    UsdAttribute _attribute;
    UsdImagingDataSourceStageGlobals const& _stageGlobals;
};

// The path of a file that the renderer writes, and which may not be there yet: from the folder of the layer that says
// it.
class NewFileDataSource final : public HdTypedSampledDataSource<SdfAssetPath>
{
public:
    HD_DECLARE_DATASOURCE(NewFileDataSource);

    VtValue GetValue(Time shutterOffset) override { return VtValue(GetTypedValue(shutterOffset)); }
    SdfAssetPath GetTypedValue(Time) override
    {
        SdfAssetPath path;
        _attribute.Get(&path);
        if (!path.GetResolvedPath().empty())
            return SdfAssetPath(path.GetResolvedPath());
        if (path.GetAssetPath().empty())
            return SdfAssetPath();
        ArResolver& resolver = ArGetResolver();
        std::string anchor;
        for (SdfPropertySpecHandle const& spec : _attribute.GetPropertyStack())
            if (spec->HasDefaultValue())
            {
                anchor = spec->GetLayer()->GetResolvedPath().GetPathString();
                break;
            }
        const std::string file = resolver.CreateIdentifierForNewAsset(path.GetAssetPath(), ArResolvedPath(anchor));
        const std::string whole = resolver.ResolveForNewAsset(file).GetPathString();
        return SdfAssetPath(whole.empty() ? file : whole);
    }
    bool GetContributingSampleTimesForInterval(Time, Time, std::vector<Time>*) override { return false; }

private:
    explicit NewFileDataSource(UsdAttribute const& attribute) : _attribute(attribute) {}

    UsdAttribute _attribute;
};

// What any prim may say in an attribute for itself and the prims below it: about its motion, about marks on its
// surfaces and fur on them, how smoke is painted and how curves are drawn.
bool IsInherited(TfToken const& name)
{
    if (name == HdUsdccNprStrandsTokens->strands || TfStringStartsWith(name.GetString(), "strands:"))
        return true;
    if (name == HdUsdccNprFurTokens->fur ||
        (name != HdUsdccNprFurTokens->furStyle && TfStringStartsWith(name.GetString(), "fur:")))
        return true;
    if (name == HdUsdccNprMarksTokens->marks ||
        (name != HdUsdccNprMarksTokens->marksStyle && TfStringStartsWith(name.GetString(), "marks:")))
        return true;
    return name == HdUsdccNprLineTokens->motion || name == HdUsdccNprLineTokens->motionJoints ||
           (name != HdUsdccNprLineTokens->volumeFillStyle && name != HdUsdccNprLineTokens->volumeMarksStyle &&
            TfStringStartsWith(name.GetString(), "volume:"));
}

// The attributes of a prim that has a look, or the relationships of any other one, that are in the
// namespace `npr`. Of any other one also what it says about its motion, about marks and fur, about smoke and about curves.
class LineDataSource final : public HdContainerDataSource
{
public:
    HD_DECLARE_DATASOURCE(LineDataSource);

    TfTokenVector GetNames() override
    {
        TfTokenVector names;
        for (UsdProperty const& property :
             _prim.GetAuthoredPropertiesInNamespace(HdUsdccNprLineTokens->npr.GetString()))
        {
            const TfToken name(property.GetName().GetString().substr(kPrefix.size()));
            if (property.Is<UsdAttribute>() == HasLook(_prim))
                names.push_back(name);
            else if (!HasLook(_prim) && IsInherited(name))
            {
                names.push_back(name);
                if (name == HdUsdccNprLineTokens->motion)
                    names.push_back(HdUsdccNprLineTokens->motionFigure);
            }
        }
        return names;
    }

    HdDataSourceBaseHandle Get(TfToken const& name) override
    {
        const TfToken property(kPrefix + name.GetString());
        if (!HasLook(_prim) && name == HdUsdccNprLineTokens->motionFigure)
        {
            // The prims below one that says how it moves are one figure.
            UsdAttribute const attribute =
                _prim.GetAttribute(TfToken(kPrefix + HdUsdccNprLineTokens->motion.GetString()));
            return attribute && attribute.HasAuthoredValue()
                       ? HdRetainedTypedSampledDataSource<SdfPath>::New(_prim.GetPath())
                       : nullptr;
        }
        if (HasLook(_prim) || IsInherited(name))
        {
            UsdAttribute const attribute = _prim.GetAttribute(property);
            // Not so if it is blocked, or was never given a value.
            if (!attribute || !attribute.HasAuthoredValue())
                return nullptr;
            if (name == HdUsdccNprLineTokens->volumePlaces && attribute.GetTypeName() == SdfValueTypeNames->Asset)
                return NewFileDataSource::New(attribute);
            // Also if there is no value at this time: there may be one at the next.
            if (attribute.ValueMightBeTimeVarying())
                _stageGlobals.FlagAsTimeVarying(
                    _prim.GetPath(),
                    HdDataSourceLocator(HasLook(_prim) ? HdUsdccNprLineTokens->npr : HdUsdccNprLineTokens->lineBinding,
                                        name));
            VtValue value;
            return attribute.Get(&value, _stageGlobals.GetTime()) ? AttributeDataSource::New(attribute, _stageGlobals)
                                                                  : nullptr;
        }
        // One without a target counts, so ask for the relationship and not for its targets.
        UsdRelationship const relationship = _prim.GetRelationship(property);
        return relationship && relationship.IsAuthored() ? RelationshipDataSource::New(relationship) : nullptr;
    }

private:
    LineDataSource(UsdPrim const& prim, UsdImagingDataSourceStageGlobals const& stageGlobals)
        : _prim(prim), _stageGlobals(stageGlobals)
    {
    }

    UsdPrim _prim;
    UsdImagingDataSourceStageGlobals const& _stageGlobals;
};

}  // namespace

class HdUsdccNpr_LineStyleAdapter final : public UsdImagingAPISchemaAdapter
{
public:
    using BaseAdapter = UsdImagingAPISchemaAdapter;

    TfToken GetImagingSubprimType(UsdPrim const& prim, TfToken const& subprim, TfToken const&) override
    {
        if (!subprim.IsEmpty())
            return TfToken();
        return IsLineStyle(prim)    ? HdUsdccNprLineTokens->lineStyle
               : IsFrameStyle(prim) ? HdUsdccNprLineTokens->frameStyle
                                    : TfToken();
    }

    HdContainerDataSourceHandle GetImagingSubprimData(UsdPrim const& prim, TfToken const& subprim, TfToken const&,
                                                      UsdImagingDataSourceStageGlobals const& stageGlobals) override
    {
        if (!subprim.IsEmpty())
            return nullptr;
        // Also where there is nothing yet: a prim that was read without this container would not get
        // it when its first style is authored.
        return HdRetainedContainerDataSource::New(HasLook(prim) ? HdUsdccNprLineTokens->npr
                                                                : HdUsdccNprLineTokens->lineBinding,
                                                  LineDataSource::New(prim, stageGlobals));
    }

    HdDataSourceLocatorSet InvalidateImagingSubprim(UsdPrim const& prim, TfToken const& subprim, TfToken const&,
                                                    TfTokenVector const& properties,
                                                    UsdImagingPropertyInvalidationType) override
    {
        HdDataSourceLocatorSet locators;
        if (!subprim.IsEmpty())
            return locators;
        for (TfToken const& property : properties)
            if (TfStringStartsWith(property.GetString(), kPrefix))
                // As a whole: properties come and go.
                locators.insert(
                    HdDataSourceLocator(HasLook(prim) ? HdUsdccNprLineTokens->npr : HdUsdccNprLineTokens->lineBinding));
        return locators;
    }
};

TF_REGISTRY_FUNCTION(TfType)
{
    using Adapter = HdUsdccNpr_LineStyleAdapter;
    TfType type = TfType::Define<Adapter, TfType::Bases<Adapter::BaseAdapter>>();
    type.SetFactory<UsdImagingAPISchemaAdapterFactory<Adapter>>();
}

PXR_NAMESPACE_CLOSE_SCOPE
