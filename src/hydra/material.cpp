#include "hydra/material.h"

#include "hydra/renderParam.h"

#include <pxr/base/gf/vec3f.h>
#include <pxr/base/tf/staticTokens.h>
#include <pxr/imaging/hd/materialConnectionSchema.h>
#include <pxr/imaging/hd/materialNetworkSchema.h>
#include <pxr/imaging/hd/materialNodeParameterSchema.h>
#include <pxr/imaging/hd/materialNodeSchema.h>
#include <pxr/imaging/hd/materialSchema.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/sceneDelegate.h>
#include <pxr/imaging/hd/sceneIndex.h>
#include <pxr/imaging/hd/tokens.h>

#include <optional>
#include <string>

PXR_NAMESPACE_OPEN_SCOPE

TF_DEFINE_PRIVATE_TOKENS(_tokens, (mtlx));

namespace {

// A rougher one is too soft for a line to be right in it.
constexpr float kMostRoughness = 0.05f;
// Of the light that falls straight on it. Plain plastic or glass has 0.04.
constexpr float kLeastReflectance = 0.05f;

// The inputs of a surface shader that are plain values.
class Inputs
{
public:
    explicit Inputs(HdMaterialNodeSchema const& node)
        : _parameters(node.GetParameters()), _connections(node.GetInputConnections())
    {
    }

    // Nothing if something is connected, as its value is different from place to place.
    template <class T>
    std::optional<T> get(const char* name, T const& fallback) const
    {
        const TfToken token(name);
        if (_connections)
            if (HdMaterialConnectionVectorSchema const connected = _connections.Get(token);
                connected && connected.GetNumElements() > 0)
                return std::nullopt;
        HdMaterialNodeParameterSchema const parameter =
            _parameters ? _parameters.Get(token) : HdMaterialNodeParameterSchema(nullptr);
        HdSampledDataSourceHandle const source = parameter ? parameter.GetValue() : nullptr;
        if (!source)
            return fallback;
        const VtValue value = VtValue::Cast<T>(source->GetValue(0.0f));
        return value.IsHolding<T>() ? std::optional<T>(value.UncheckedGet<T>()) : std::nullopt;
    }

private:
    HdMaterialNodeParameterContainerSchema _parameters;
    HdMaterialConnectionVectorContainerSchema _connections;
};

using Part = std::optional<float>;  // of the light, or nothing where it is not known

Part times(Part const& a, Part const& b)
{
    // Nothing of something unknown is nothing.
    if ((a && *a == 0.0f) || (b && *b == 0.0f))
        return 0.0f;
    return a && b ? Part(*a * *b) : std::nullopt;
}

Part mix(Part const& a, Part const& b, Part const& amount)
{
    if (!amount)
        return std::nullopt;
    Part const x = times(a, 1.0f - *amount), y = times(b, *amount);
    return x && y ? Part(*x + *y) : std::nullopt;
}

Part brightnessOf(std::optional<GfVec3f> const& color)
{
    return color ? Part(0.2126f * (*color)[0] + 0.7152f * (*color)[1] + 0.0722f * (*color)[2]) : std::nullopt;
}

// What the border of a clear material reflects of the light that falls straight on it.
Part reflectanceOf(Part const& ior)
{
    if (!ior)
        return std::nullopt;
    const float r = (1.0f - *ior) / (1.0f + *ior);
    return r * r;
}

struct Layer
{
    Part roughness, reflectance;

    // What it adds to a sharp reflection. What is not known adds nothing.
    float sharp() const
    {
        return roughness && reflectance && *roughness <= kMostRoughness ? std::max(*reflectance, 0.0f) : 0.0f;
    }
};

bool startsWith(std::string const& text, const char* start)
{
    return text.rfind(start, 0) == 0;
}

// Whether a surface shader makes a mirror.
bool isMirror(std::string const& shader, Inputs const& in)
{
    const GfVec3f white(1.0f);
    const auto number = [&](const char* name, float fallback) { return in.get<float>(name, fallback); };
    const auto color = [&](const char* name, GfVec3f const& fallback) {
        return brightnessOf(in.get<GfVec3f>(name, fallback));
    };
    Layer base, coat;
    if (shader == "UsdPreviewSurface" || startsWith(shader, "ND_UsdPreviewSurface_surfaceshader"))
    {
        Part const clear = reflectanceOf(number("ior", 1.5f));
        const std::optional<int> workflow = in.get<int>("useSpecularWorkflow", 0);
        base.roughness = number("roughness", 0.5f);
        if (workflow)
            base.reflectance = *workflow == 1
                                   ? color("specularColor", GfVec3f(0.0f))
                                   : mix(clear, color("diffuseColor", GfVec3f(0.18f)), number("metallic", 0.0f));
        coat = {number("clearcoatRoughness", 0.01f), times(clear, number("clearcoat", 0.0f))};
    }
    else if (startsWith(shader, "ND_standard_surface_surfaceshader"))
    {
        Part const clear = times(reflectanceOf(number("specular_IOR", 1.5f)),
                                 times(number("specular", 1.0f), color("specular_color", white)));
        Part const metal = times(number("base", 1.0f), color("base_color", GfVec3f(0.8f)));
        base = {number("specular_roughness", 0.2f), mix(clear, metal, number("metalness", 0.0f))};
        coat = {number("coat_roughness", 0.1f), times(reflectanceOf(number("coat_IOR", 1.5f)), number("coat", 0.0f))};
    }
    else if (startsWith(shader, "ND_open_pbr_surface_surfaceshader"))
    {
        Part const specular = number("specular_weight", 1.0f);
        Part const clear =
            times(reflectanceOf(number("specular_ior", 1.5f)), times(specular, color("specular_color", white)));
        Part const metal =
            times(specular, times(number("base_weight", 1.0f), color("base_color", GfVec3f(0.8f))));
        base = {number("specular_roughness", 0.3f), mix(clear, metal, number("base_metalness", 0.0f))};
        coat = {number("coat_roughness", 0.0f),
                times(reflectanceOf(number("coat_ior", 1.6f)), number("coat_weight", 0.0f))};
    }
    const float ofCoat = coat.sharp();
    // The coat is over all the rest.
    return ofCoat + (1.0f - ofCoat) * base.sharp() >= kLeastReflectance;
}

// Whether the shader of a network makes one, or nothing if there is none.
std::optional<bool> isMirror(HdMaterialNetworkSchema const& network)
{
    // Each of these is empty if the one before is.
    HdTokenDataSourceHandle const path =
        network.GetTerminals().Get(HdMaterialTerminalTokens->surface).GetUpstreamNodePath();
    HdMaterialNodeSchema const node =
        network.GetNodes().Get(path ? path->GetTypedValue(0.0f) : TfToken());
    HdTokenDataSourceHandle const shader = node.GetNodeIdentifier();
    if (!shader)
        return std::nullopt;
    return isMirror(shader->GetTypedValue(0.0f).GetString(), Inputs(node));
}

}  // namespace

void HdUlrMaterial::Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits)
{
    // From the scene itself: it only makes what is asked for, and not a copy of all nodes.
    const HdSceneIndexBaseRefPtr scene = sceneDelegate->GetRenderIndex().GetTerminalSceneIndex();
    HdContainerDataSourceHandle const prim = scene ? scene->GetPrim(GetId()).dataSource : nullptr;
    HdMaterialSchema const material = prim ? HdMaterialSchema::GetFromParent(prim) : HdMaterialSchema(nullptr);
    // The one in MaterialX, or if there is none the one for all renderers.
    std::optional<bool> isOne = isMirror(material.GetMaterialNetwork(_tokens->mtlx));
    if (!isOne)
        isOne = isMirror(material.GetMaterialNetwork());
    static_cast<HdUlrRenderParam*>(renderParam)->EditScene()->setMirrorMaterial(GetId(), isOne.value_or(false));
    *dirtyBits = Clean;
}

void HdUlrMaterial::Finalize(HdRenderParam* renderParam)
{
    static_cast<HdUlrRenderParam*>(renderParam)->EditScene()->setMirrorMaterial(GetId(), false);
}

PXR_NAMESPACE_CLOSE_SCOPE
