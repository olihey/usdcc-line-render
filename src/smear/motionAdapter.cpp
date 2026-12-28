// Brings what a prim says about a smear from a USD stage to Hydra. usdImaging runs this adapter for every
// prim, as it is registered without a schema. The line renderer has an adapter for line:motion too, in a
// library that a machine may not have, so this one reads the stage itself and shares only the names.
//
// Scene indices downstream keep a prim's container across edits. So the data sources here read the stage each
// time they are asked, and hold no values.
#include "smear/smear.h"

#include <pxr/base/tf/type.h>
#include <pxr/imaging/hd/dataSourceLocator.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usdImaging/usdImaging/apiSchemaAdapter.h>
#include <pxr/usdImaging/usdImaging/dataSourceStageGlobals.h>

#include <array>
#include <utility>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

TF_DEFINE_PUBLIC_TOKENS(UsdccSmearTokens, USDCC_SMEAR_TOKENS);

namespace {

// The names in Hydra, each with its attribute.
std::array<std::pair<TfToken, TfToken>, 5> const& Attributes()
{
    static const std::array<std::pair<TfToken, TfToken>, 5> attributes = {{
        {UsdccSmearTokens->motion, TfToken("line:motion")},
        {UsdccSmearTokens->joints, TfToken("line:motion:joints")},
        {UsdccSmearTokens->length, TfToken("line:motion:length")},
        {UsdccSmearTokens->lead, TfToken("line:motion:lead")},
        {UsdccSmearTokens->threshold, TfToken("line:motion:smearThreshold")},
    }};
    return attributes;
}

// On a RenderSettings prim these are settings of a picture, which say nothing about a smear.
bool IsSettings(UsdPrim const& prim)
{
    static const TfToken renderSettings("RenderSettings");
    return prim.GetTypeName() == renderSettings;
}

// An attribute's value in the type it was authored in, at the frame or at a time around it.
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

// What a prim says, of the attributes above. One that a schema declares and nobody authored says nothing: the
// prims above would not be heard then.
class SaysDataSource final : public HdContainerDataSource
{
public:
    HD_DECLARE_DATASOURCE(SaysDataSource);

    TfTokenVector GetNames() override
    {
        TfTokenVector names;
        for (auto const& [name, attribute] : Attributes())
            if (UsdAttribute const found = _prim.GetAttribute(attribute); found && found.HasAuthoredValue())
                names.push_back(name);
        return names;
    }

    HdDataSourceBaseHandle Get(TfToken const& name) override
    {
        for (auto const& [own, property] : Attributes())
        {
            if (own != name)
                continue;
            UsdAttribute const attribute = _prim.GetAttribute(property);
            // Not so if it is blocked, or was never given a value.
            if (!attribute || !attribute.HasAuthoredValue())
                return nullptr;
            // Also if there is no value at this time: there may be one at the next.
            if (attribute.ValueMightBeTimeVarying())
                _stageGlobals.FlagAsTimeVarying(_prim.GetPath(),
                                                HdDataSourceLocator(UsdccSmearTokens->lineSmear, name));
            VtValue value;
            return attribute.Get(&value, _stageGlobals.GetTime()) ? AttributeDataSource::New(attribute, _stageGlobals)
                                                                  : nullptr;
        }
        return nullptr;
    }

private:
    SaysDataSource(UsdPrim const& prim, UsdImagingDataSourceStageGlobals const& stageGlobals)
        : _prim(prim), _stageGlobals(stageGlobals)
    {
    }

    UsdPrim _prim;
    UsdImagingDataSourceStageGlobals const& _stageGlobals;
};

}  // namespace

class UsdccSmear_MotionAdapter final : public UsdImagingAPISchemaAdapter
{
public:
    using BaseAdapter = UsdImagingAPISchemaAdapter;

    HdContainerDataSourceHandle GetImagingSubprimData(UsdPrim const& prim, TfToken const& subprim, TfToken const&,
                                                      UsdImagingDataSourceStageGlobals const& stageGlobals) override
    {
        if (!subprim.IsEmpty() || IsSettings(prim))
            return nullptr;
        // Also where there is nothing yet: a prim that was read without this container would not get it when
        // someone authors its first attribute.
        return HdRetainedContainerDataSource::New(UsdccSmearTokens->lineSmear,
                                                  SaysDataSource::New(prim, stageGlobals));
    }

    HdDataSourceLocatorSet InvalidateImagingSubprim(UsdPrim const& prim, TfToken const& subprim, TfToken const&,
                                                    TfTokenVector const& properties,
                                                    UsdImagingPropertyInvalidationType) override
    {
        HdDataSourceLocatorSet locators;
        if (!subprim.IsEmpty() || IsSettings(prim))
            return locators;
        for (TfToken const& property : properties)
            for (auto const& [name, attribute] : Attributes())
                if (property == attribute)
                    // As a whole: attributes come and go.
                    locators.insert(HdDataSourceLocator(UsdccSmearTokens->lineSmear));
        return locators;
    }
};

TF_REGISTRY_FUNCTION(TfType)
{
    using Adapter = UsdccSmear_MotionAdapter;
    TfType type = TfType::Define<Adapter, TfType::Bases<Adapter::BaseAdapter>>();
    type.SetFactory<UsdImagingAPISchemaAdapterFactory<Adapter>>();
}

PXR_NAMESPACE_CLOSE_SCOPE
