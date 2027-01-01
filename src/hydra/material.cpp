#include "hydra/material.h"

#include "hydra/lineStyle.h"
#include "hydra/renderParam.h"
#include "hydra/texture.h"

#include <pxr/base/gf/vec2d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/tf/staticTokens.h>
#include <pxr/base/work/loops.h>
#include <pxr/imaging/hd/materialConnectionSchema.h>
#include <pxr/imaging/hd/materialNetworkSchema.h>
#include <pxr/imaging/hd/materialNodeParameterSchema.h>
#include <pxr/imaging/hd/materialNodeSchema.h>
#include <pxr/imaging/hd/materialSchema.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/sceneDelegate.h>
#include <pxr/imaging/hd/sceneIndex.h>
#include <pxr/imaging/hd/tokens.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <string>

PXR_NAMESPACE_OPEN_SCOPE

TF_DEFINE_PRIVATE_TOKENS(_tokens, (mtlx));

namespace {

// A rougher one is too soft for a line to be right in it.
constexpr float kMostRoughness = 0.05f;
// Of the light that falls straight on it. Plain plastic or glass has 0.04.
constexpr float kLeastReflectance = 0.05f;

float brightness(GfVec3f const& color) { return 0.2126f * color[0] + 0.7152f * color[1] + 0.0722f * color[2]; }

// The inputs of a surface shader.
class Inputs
{
public:
    explicit Inputs(HdMaterialNodeSchema const& node)
        : _parameters(node.GetParameters()), _connections(node.GetInputConnections())
    {
    }

    // For the ones with a texture, the same number everywhere.
    void setTextured(const char* name, float value) { _textured[name] = value; }
    bool isConnected(const char* name) const
    {
        HdMaterialConnectionVectorSchema const connected =
            _connections ? _connections.Get(TfToken(name)) : HdMaterialConnectionVectorSchema(nullptr);
        return connected && connected.GetNumElements() > 0;
    }

    // Nothing if something is connected, as its value is different from place to place.
    template <class T>
    std::optional<T> get(const char* name, T const& fallback) const
    {
        const TfToken token(name);
        if (const auto textured = _textured.find(name); textured != _textured.end())
            return T(textured->second);
        if (isConnected(name))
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
    std::map<std::string, float> _textured;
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
    return color ? Part(brightness(*color)) : std::nullopt;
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

// How much of what is behind a surface shows through it, from 0 to 1. Light is not bent on its way, so this is
// right for a thin sheet, and for a solid it is what stands for it in a drawing.
float transmissionOf(std::string const& shader, Inputs const& in)
{
    const auto number = [&](const char* name, float fallback) { return in.get<float>(name, fallback); };
    const auto color = [&](const char* name) { return brightnessOf(in.get<GfVec3f>(name, GfVec3f(1.0f))); };
    const auto rest = [](Part const& part) { return part ? Part(1.0f - *part) : std::nullopt; };
    Part through;
    if (shader == "UsdPreviewSurface" || startsWith(shader, "ND_UsdPreviewSurface_surfaceshader"))
    {
        Part const opacity = number("opacity", 1.0f), threshold = number("opacityThreshold", 0.0f);
        // With a threshold it is cut out: all there, or not at all.
        if (opacity && threshold && *threshold > 0.0f)
            through = *opacity < *threshold ? 1.0f : 0.0f;
        else if (threshold)
            through = rest(opacity);
    }
    else if (startsWith(shader, "ND_standard_surface_surfaceshader"))
    {
        Part const body = times(times(rest(number("metalness", 0.0f)), number("transmission", 0.0f)),
                                color("transmission_color"));
        // Where the surface is not there, all comes through.
        through = mix(Part(1.0f), body, color("opacity"));
    }
    else if (startsWith(shader, "ND_open_pbr_surface_surfaceshader"))
    {
        Part const body = times(times(rest(number("base_metalness", 0.0f)), number("transmission_weight", 0.0f)),
                                color("transmission_color"));
        through = mix(Part(1.0f), body, number("geometry_opacity", 1.0f));
    }
    // What is not known hides.
    const float known = through.value_or(0.0f);
    return known > 0.0f ? std::min(known, 1.0f) : 0.0f;
}

// How much of a surface is there at all, from 0 to 1: where it is not, it is a hole, and no glass. What is not known
// is there.
float presenceOf(std::string const& shader, Inputs const& in)
{
    Part opacity = 1.0f;
    if (shader == "UsdPreviewSurface" || startsWith(shader, "ND_UsdPreviewSurface_surfaceshader"))
    {
        opacity = in.get<float>("opacity", 1.0f);
        Part const threshold = in.get<float>("opacityThreshold", 0.0f);
        if (opacity && threshold && *threshold > 0.0f)
            return *opacity < *threshold ? 0.0f : 1.0f;
    }
    else if (startsWith(shader, "ND_standard_surface_surfaceshader"))
        opacity = brightnessOf(in.get<GfVec3f>("opacity", GfVec3f(1.0f)));
    else if (startsWith(shader, "ND_open_pbr_surface_surfaceshader"))
        opacity = in.get<float>("geometry_opacity", 1.0f);
    return std::clamp(opacity.value_or(1.0f), 0.0f, 1.0f);
}

// What counts of a material.
struct Look
{
    bool isMirror = false;
    // How much shows through. Without channels it is one number, the first of its corners.
    HdUsdccNprClearTexture clear;
    std::vector<float> there{1.0f};  // for each of its corners: see presenceOf()
    std::string problem;  // why what may be clear hides, if it does so for want of something that is not known

    Look() { clear.ofCorners = {0.0f}; }
    bool hasTexture() const { return !clear.channels.empty(); }
    float transmission() const { return hasTexture() ? 0.0f : clear.ofCorners[0]; }
    // One that hides, for this reason.
    static Look hiding(std::string const& problem)
    {
        Look look;
        look.problem = problem;
        return look;
    }
};

// One number of a value, by a texture or as it is.
HdUsdccNprChannel channelOf(HdUsdccNprValue const& value)
{
    HdUsdccNprChannel channel;
    for (size_t i = 0; i < channel.sum.size(); ++i)
        channel.sum[i] = value.parts.size() < 3 ? value.parts[0][i]
                                                : brightness({value.parts[0][i], value.parts[1][i], value.parts[2][i]});
    if (value.texture)
        channel.texture = *value.texture;
    return channel;
}

// How clear a surface is, and from place to place where a texture says it.
//
// All that transmissionOf() does with an input that is no threshold goes evenly from its value at 0 to that at 1. So
// these are enough to have all others.
void readSurface(HdMaterialNetworkSchema const& network, HdMaterialNodeSchema const& node, std::string const& shader,
                 Inputs const& in, Look* look)
{
    HdUsdccNprClearTexture& result = look->clear;
    std::vector<const char*> names;
    Inputs with = in;
    // The one that cuts out most often comes first: others have to lie on the surface as it does.
    for (const char* const name : {"opacity", "geometry_opacity", "transmission", "transmission_weight",
                                   "transmission_color", "metalness", "base_metalness"})
    {
        const bool isPreview = shader.find("UsdPreviewSurface") != std::string::npos;
        if (!in.isConnected(name) || (isPreview && std::string(name) != "opacity"))
            continue;
        std::optional<HdUsdccNprValue> const value = HdUsdccNprFollow(network, node, TfToken(name), &look->problem);
        if (!value || value->parts.empty())
            continue;
        HdUsdccNprChannel const channel = channelOf(*value);
        // Numbers that come through a node are as good as a texture that is the same everywhere.
        if (!value->texture)
            with.setTextured(name, std::clamp(channel.sum[4], 0.0f, 1.0f));
        else if (!result.channels.empty() && !result.channels[0].texture.liesAs(*value->texture))
            look->problem = "textures that lie on it in different ways";
        else
        {
            names.push_back(name);
            result.channels.push_back(channel);
        }
    }
    result.ofCorners.clear();
    look->there.clear();
    for (size_t corner = 0; corner < size_t(1) << names.size(); ++corner)
    {
        for (size_t i = 0; i < names.size(); ++i)
            with.setTextured(names[i], corner >> i & 1 ? 1.0f : 0.0f);
        result.ofCorners.push_back(transmissionOf(shader, with));
        look->there.push_back(presenceOf(shader, with));
    }
    if (std::optional<float> const threshold = in.get<float>("opacityThreshold", 0.0f);
        threshold && *threshold > 0.0f && !names.empty() && std::string(names[0]) == "opacity" &&
        shader.find("UsdPreviewSurface") != std::string::npos)
    {
        // Cut out where the opacity is below it. What is left is all there.
        result.ofCorners = {1.0f, 0.0f};
        look->there = {0.0f, 1.0f};
        result.cut = usdcc_npr::ClearMap::Cut{1.0f - *threshold, 0.0f};
    }
}

// The node that an input is connected to, or none.
HdMaterialNodeSchema aboveOf(HdMaterialNetworkSchema const& network, HdMaterialNodeSchema const& node,
                             const char* input)
{
    HdMaterialConnectionVectorContainerSchema const connections = node.GetInputConnections();
    HdMaterialConnectionVectorSchema const found =
        connections ? connections.Get(TfToken(input)) : HdMaterialConnectionVectorSchema(nullptr);
    HdTokenDataSourceHandle const path =
        found && found.GetNumElements() > 0 ? found.GetElement(0).GetUpstreamNodePath() : nullptr;
    return network.GetNodes().Get(path ? path->GetTypedValue(0.0f) : TfToken());
}

// A mix may be made of others, and a network may lead back to where it began.
constexpr int kMostMixes = 8;

Look lookOf(HdMaterialNetworkSchema const& network, HdMaterialNodeSchema const& node, int depth);

// Two surfaces, and how much of the second one there is: a number, or a texture that says it from place to place.
// What shows through is so much of what each lets through, so it goes evenly with all their textures and this one.
Look mixOf(HdMaterialNetworkSchema const& network, HdMaterialNodeSchema const& node, Inputs const& in, int depth)
{
    if (depth >= kMostMixes)
        return Look::hiding("too many mixes of surfaces in each other");
    // One that is not connected is no surface, and hides.
    Look const first = lookOf(network, aboveOf(network, node, "bg"), depth + 1);
    Look const second = lookOf(network, aboveOf(network, node, "fg"), depth + 1);
    std::string problem = !first.problem.empty() ? first.problem : second.problem;
    Part amount = in.get<float>("mix", 0.0f);
    std::optional<HdUsdccNprChannel> by;
    if (in.isConnected("mix"))
    {
        std::string why;
        std::optional<HdUsdccNprValue> const value = HdUsdccNprFollow(network, node, TfToken("mix"), &why);
        if (!value || value->parts.empty())
            return Look::hiding(!problem.empty() ? problem : !why.empty() ? why : "a mix that is no number");
        if (value->texture)
            by = channelOf(*value);
        else
            amount = channelOf(*value).sum[4];
    }
    if (!by && !amount)
        return Look::hiding(!problem.empty() ? problem : "a mix that is no number");
    const float number = by ? 0.0f : std::clamp(*amount, 0.0f, 1.0f);
    // All of one: the other one's textures need not be read.
    if (!by && (number <= 0.0f || number >= 1.0f))
        return number <= 0.0f ? first : second;
    if (first.clear.cut || second.clear.cut)
        return Look::hiding("a surface with an opacity threshold in a mix");

    Look look;
    look.problem = problem;
    look.isMirror = first.isMirror && second.isMirror;
    std::vector<HdUsdccNprChannel>& channels = look.clear.channels;
    if (by)
        channels.push_back(*by);
    channels.insert(channels.end(), first.clear.channels.begin(), first.clear.channels.end());
    channels.insert(channels.end(), second.clear.channels.begin(), second.clear.channels.end());
    if (channels.size() > HdUsdccNprClearTexture::kMostChannels)
        return Look::hiding("more than eight textures");
    for (HdUsdccNprChannel const& channel : channels)
        if (!channels[0].texture.liesAs(channel.texture))
            return Look::hiding("textures that lie on it in different ways");
    // The texture of the mix in the lowest bit, then those of the first surface, then those of the second.
    const size_t ofFirst = first.clear.ofCorners.size(), ofSecond = second.clear.ofCorners.size();
    look.clear.ofCorners.clear();
    look.there.clear();
    for (size_t corner = 0; corner < (by ? 2 : 1) * ofFirst * ofSecond; ++corner)
    {
        const float part = by ? float(corner & 1) : number;
        const size_t rest = by ? corner >> 1 : corner;
        const size_t a = rest % ofFirst, b = rest / ofFirst;
        look.clear.ofCorners.push_back((1.0f - part) * first.clear.ofCorners[a] + part * second.clear.ofCorners[b]);
        look.there.push_back((1.0f - part) * first.there[a] + part * second.there[b]);
    }
    return look;
}

// That of a surface shader, or of several that are mixed. One that is not known hides.
Look lookOf(HdMaterialNetworkSchema const& network, HdMaterialNodeSchema const& node, int depth)
{
    HdTokenDataSourceHandle const shader = node ? node.GetNodeIdentifier() : nullptr;
    if (!shader)
        return Look();
    const std::string name = shader->GetTypedValue(0.0f).GetString();
    const Inputs inputs(node);
    if (startsWith(name, "ND_mix_surfaceshader"))
        return mixOf(network, node, inputs, depth);
    Look look;
    look.isMirror = isMirror(name, inputs);
    readSurface(network, node, name, inputs, &look);
    return look;
}

// The node of the surface of a network, or none.
HdMaterialNodeSchema surfaceOf(HdMaterialNetworkSchema const& network)
{
    // Each of these is empty if the one before is.
    HdTokenDataSourceHandle const path =
        network.GetTerminals().Get(HdMaterialTerminalTokens->surface).GetUpstreamNodePath();
    HdMaterialNodeSchema const node = network.GetNodes().Get(path ? path->GetTypedValue(0.0f) : TfToken());
    return node && node.GetNodeIdentifier() ? node : HdMaterialNodeSchema(nullptr);
}

// That of the shader of a network, or nothing if there is none.
std::optional<Look> lookOf(HdMaterialNetworkSchema const& network)
{
    HdMaterialNodeSchema const node = surfaceOf(network);
    if (!node)
        return std::nullopt;
    Look look = lookOf(network, node, 0);
    // Where nothing of it is there it is a hole. Glass that holds back nothing is still there.
    look.clear.hasHoles = std::any_of(look.there.begin(), look.there.end(), [](float there) { return !(there > 0.0f); });
    return look;
}

// The color of a surface, as a sum of products of its textures.
using ColorSum = std::vector<HdUsdccNprColorTexture::Term>;

GfVec3f atLeastNothing(GfVec3f const& color)
{
    return GfVec3f(std::max(color[0], 0.0f), std::max(color[1], 0.0f), std::max(color[2], 0.0f));
}

// So much of one: a number, or a texture that says it.
ColorSum partOf(ColorSum color, float number, HdUsdccNprColorTexture::Factor const* factor)
{
    for (HdUsdccNprColorTexture::Term& term : color)
    {
        term.weight *= number;
        if (factor)
            term.factors.push_back(*factor);
    }
    return color;
}

// The one of an input. A number is a grey. Nothing if it can't be told, and `problem` says why.
std::optional<HdUsdccNprColorTexture::Term> termOf(HdMaterialNetworkSchema const& network,
                                                  HdMaterialNodeSchema const& node, Inputs const& in, const char* name,
                                                  float fallback, std::string* problem)
{
    if (!in.isConnected(name))
    {
        std::optional<GfVec3f> color = in.get<GfVec3f>(name, GfVec3f(fallback));
        if (std::optional<float> const number = color ? std::nullopt : in.get<float>(name, fallback))
            color = GfVec3f(*number);
        if (!color || !std::isfinite((*color)[0]) || !std::isfinite((*color)[1]) || !std::isfinite((*color)[2]))
            return std::nullopt;
        return HdUsdccNprColorTexture::Term{atLeastNothing(*color), {}};
    }
    std::optional<HdUsdccNprValue> const value = HdUsdccNprFollow(network, node, TfToken(name), problem);
    if (!value || value->parts.empty())
        return std::nullopt;
    HdUsdccNprColorTexture::Factor factor;
    for (size_t i = 0; i < 3; ++i)
        factor.sums[i] = value->parts[value->parts.size() < 3 ? 0 : i];
    if (!value->texture)
        return HdUsdccNprColorTexture::Term{
            atLeastNothing(GfVec3f(factor.sums[0][4], factor.sums[1][4], factor.sums[2][4])), {}};
    factor.texture = *value->texture;
    // The holes of a leaf are not seen. Most often they are in the same picture.
    for (const char* const opacity : {"opacity", "geometry_opacity"})
    {
        if (!in.isConnected(opacity))
            continue;
        std::string unused;
        std::optional<HdUsdccNprValue> const there = HdUsdccNprFollow(network, node, TfToken(opacity), &unused);
        if (there && there->texture && !there->parts.empty() && there->texture->path == value->texture->path &&
            there->texture->liesAs(*value->texture))
            factor.presence = channelOf(*there);
    }
    return HdUsdccNprColorTexture::Term{GfVec3f(1.0f), {std::move(factor)}};
}

// The color of a surface shader, or of several that are mixed. Nothing if it can't be told.
std::optional<ColorSum> colorOf(HdMaterialNetworkSchema const& network, HdMaterialNodeSchema const& node, int depth,
                                std::string* problem)
{
    HdTokenDataSourceHandle const identifier = node ? node.GetNodeIdentifier() : nullptr;
    const std::string shader = identifier ? identifier->GetTypedValue(0.0f).GetString() : std::string();
    const Inputs in(node ? node : HdMaterialNodeSchema(nullptr));
    const auto term = [&](const char* name, float fallback) {
        return termOf(network, node, in, name, fallback, problem);
    };
    if (startsWith(shader, "ND_mix_surfaceshader"))
    {
        if (depth >= kMostMixes)
            return std::nullopt;
        std::optional<HdUsdccNprColorTexture::Term> const amount = term("mix", 0.0f);
        if (!amount)
            return std::nullopt;
        const float number = std::min(amount->weight[0], 1.0f);
        const bool hasTexture = !amount->factors.empty();
        const auto surface = [&](const char* name) {
            return colorOf(network, aboveOf(network, node, name), depth + 1, problem);
        };
        // All of one: the other one need not be known.
        if (!hasTexture && (number <= 0.0f || number >= 1.0f))
            return surface(number <= 0.0f ? "bg" : "fg");
        std::optional<ColorSum> const first = surface("bg"), second = surface("fg");
        if (!first || !second)
            return std::nullopt;
        HdUsdccNprColorTexture::Factor const* const factor = hasTexture ? &amount->factors[0] : nullptr;
        // All of the first one without so much of it, and as much of the second one.
        ColorSum result = *first;
        for (ColorSum const& part : {partOf(*first, -number, factor), partOf(*second, number, factor)})
            result.insert(result.end(), part.begin(), part.end());
        constexpr size_t kMostTerms = 64;
        return result.size() <= kMostTerms ? std::optional<ColorSum>(std::move(result)) : std::nullopt;
    }
    const auto product = [&](const char* amount, const char* color, float fallback) -> std::optional<ColorSum> {
        std::optional<HdUsdccNprColorTexture::Term> const a = term(amount, 1.0f), b = term(color, fallback);
        // Nothing of something unknown is nothing.
        if ((a && a->weight == GfVec3f(0.0f)) || (b && b->weight == GfVec3f(0.0f)))
            return ColorSum{{GfVec3f(0.0f), {}}};
        if (!a || !b)
            return std::nullopt;
        HdUsdccNprColorTexture::Term both{GfCompMult(a->weight, b->weight), a->factors};
        both.factors.insert(both.factors.end(), b->factors.begin(), b->factors.end());
        return ColorSum{std::move(both)};
    };
    if (shader == "UsdPreviewSurface" || startsWith(shader, "ND_UsdPreviewSurface_surfaceshader"))
    {
        std::optional<HdUsdccNprColorTexture::Term> const diffuse = term("diffuseColor", 0.18f);
        if (!diffuse)
            return std::nullopt;
        ColorSum result = {*diffuse};
        // There a metal has no other color.
        if (in.get<int>("useSpecularWorkflow", 0).value_or(0) == 1)
            if (std::optional<HdUsdccNprColorTexture::Term> const specular = term("specularColor", 0.0f))
                result.push_back(*specular);
        return result;
    }
    if (startsWith(shader, "ND_standard_surface_surfaceshader"))
        return product("base", "base_color", 0.8f);
    if (startsWith(shader, "ND_open_pbr_surface_surfaceshader"))
        return product("base_weight", "base_color", 0.8f);
    // It has one color in light and shadow.
    if (startsWith(shader, "ND_surface_unlit"))
        return product("emission", "emission_color", 1.0f);
    if (problem->empty())
        *problem = shader.empty() ? "a mix with no surface" : shader;
    return std::nullopt;
}

// What a material says of its color. One without a surface is white.
usdcc_npr::ColorMaterial readColor(HdMaterialNetworkSchema const& network, HdMaterialNodeSchema const& node,
                                   SdfPath const& id)
{
    usdcc_npr::ColorMaterial color;
    std::string problem;
    std::optional<ColorSum> const sum = colorOf(network, node, 0, &problem);
    if (!sum)
    {
        const std::string used = problem.empty() ? "a color that is no number" : problem;
        const std::string warning = "usdcc NPR: <" + id.GetString() +
                                    "> counts as white for marks on surfaces: it uses " + used +
                                    ", which is not supported";
        color.key = warning;
        // It is only told when a picture needs it, and once.
        color.load = [warning]() -> std::optional<GfVec3f> {
            TF_WARN("%s", warning.c_str());
            return std::nullopt;
        };
        return color;
    }
    const HdUsdccNprColorTexture texture{*sum};
    if (!texture.hasTexture())
    {
        color.color = texture.Color();
        return color;
    }
    color.key = texture.Key();
    color.load = [texture] { return texture.LoadMean(); };
    color.hasMean = true;
    if (HdUsdccNprTexture const* const place = texture.Place())
    {
        color.loadMap = [texture] { return texture.LoadMap(); };
        color.coordinates = place->coordinates;
        color.fallback = GfVec2d(place->fallback);
    }
    return color;
}

// The color of the strands that a material is on.
struct StrandColor
{
    std::optional<GfVec3f> color;  // of all of them
    TfToken primvar;               // or what has that of each
    bool isAbsorption = false;
};

std::string nameOf(HdMaterialNodeSchema const& node)
{
    HdTokenDataSourceHandle const identifier = node ? node.GetNodeIdentifier() : nullptr;
    return identifier ? identifier->GetTypedValue(0.0f).GetString() : std::string();
}

// The primvar that an input is read from, or nothing.
TfToken primvarOf(HdMaterialNetworkSchema const& network, HdMaterialNodeSchema const& node, const char* input)
{
    HdMaterialNodeSchema const above = aboveOf(network, node, input);
    const std::string name = nameOf(above);
    const bool isUsd = name == "UsdPrimvarReader_float3" || name == "ND_UsdPrimvarReader_vector3";
    if (!isUsd && name != "ND_geompropvalue_color3" && name != "ND_geompropvalue_vector3")
        return {};
    HdMaterialNodeParameterContainerSchema const parameters = above.GetParameters();
    HdMaterialNodeParameterSchema const parameter =
        parameters ? parameters.Get(TfToken(isUsd ? "varname" : "geomprop")) : HdMaterialNodeParameterSchema(nullptr);
    HdSampledDataSourceHandle const source = parameter ? parameter.GetValue() : nullptr;
    const VtValue said = source ? source->GetValue(0.0f) : VtValue();
    return said.IsHolding<std::string>() ? TfToken(said.UncheckedGet<std::string>()) : said.GetWithDefault<TfToken>();
}

// How much light hair takes away, as the nodes of MaterialX say it.
StrandColor absorptionOf(HdMaterialNetworkSchema const& network, HdMaterialNodeSchema const& hair)
{
    const char* const input = "absorption_coefficient";
    const Inputs in(hair);
    if (std::optional<GfVec3f> const absorption = in.get<GfVec3f>(input, GfVec3f(0.0f)))
        return {HdUsdccNprMaterial::ColorOfAbsorption(*absorption), {}};
    if (const TfToken primvar = primvarOf(network, hair, input); !primvar.IsEmpty())
        return {std::nullopt, primvar, true};
    HdMaterialNodeSchema const above = aboveOf(network, hair, input);
    const std::string name = nameOf(above);
    const Inputs from(above ? above : HdMaterialNodeSchema(nullptr));
    if (name == "ND_chiang_hair_absorption_from_color")
        return {from.get<GfVec3f>("color", GfVec3f(1.0f)), primvarOf(network, above, "color")};
    if (name != "ND_deon_hair_absorption_from_melanin")
        return {};
    // See mx_deon_hair_absorption_from_melanin() of MaterialX.
    std::optional<float> const amount = from.get<float>("melanin_concentration", 0.25f),
                               redness = from.get<float>("melanin_redness", 0.5f);
    std::optional<GfVec3f> const dark = from.get<GfVec3f>("eumelanin_color", GfVec3f(0.657704f, 0.498077f, 0.254107f)),
                                 red = from.get<GfVec3f>("pheomelanin_color", GfVec3f(0.829444f, 0.67032f, 0.349938f));
    if (!amount || !redness || !dark || !red)
        return {};
    const float melanin = -std::log(std::max(1.0f - *amount, 0.0001f));
    GfVec3f absorption;
    for (int i = 0; i < 3; ++i)
        absorption[i] = -melanin * ((1.0f - *redness) * std::log(std::max((*dark)[i], 1e-4f)) +
                                    *redness * std::log(std::max((*red)[i], 1e-4f)));
    return {HdUsdccNprMaterial::ColorOfAbsorption(absorption), {}};
}

StrandColor readStrandColor(HdMaterialNetworkSchema const& network, HdMaterialNodeSchema const& surface)
{
    std::string const shader = nameOf(surface);
    if (shader == "ND_surface")
    {
        HdMaterialNodeSchema const hair = aboveOf(network, surface, "bsdf");
        return nameOf(hair) == "ND_chiang_hair_bsdf" ? absorptionOf(network, hair) : StrandColor();
    }
    for (const char* const input : {"diffuseColor", "base_color", "emission_color"})
        if (const TfToken primvar = primvarOf(network, surface, input); !primvar.IsEmpty())
            return {std::nullopt, primvar};
    std::string unused;
    std::optional<ColorSum> const sum = colorOf(network, surface, 0, &unused);
    if (!sum)
        return {};
    const HdUsdccNprColorTexture texture{*sum};
    return texture.hasTexture() ? StrandColor() : StrandColor{texture.Color(), {}};
}

// What a material says. From any thread: it only reads the scene.
HdUsdccNprMaterial::Told ReadMaterial(HdSceneIndexBaseRefPtr const& scene, SdfPath const& id)
{
    // From the scene itself: it only makes what is asked for, and not a copy of all nodes.
    HdContainerDataSourceHandle const prim = scene ? scene->GetPrim(id).dataSource : nullptr;
    HdMaterialSchema const material = prim ? HdMaterialSchema::GetFromParent(prim) : HdMaterialSchema(nullptr);
    // The one in MaterialX, or if there is none the one for all renderers.
    HdMaterialNetworkSchema network = material.GetMaterialNetwork(_tokens->mtlx);
    std::optional<Look> look = lookOf(network);
    if (!look)
    {
        network = material.GetMaterialNetwork();
        look = lookOf(network);
    }
    usdcc_npr::ColorMaterial color;
    StrandColor strands;
    if (look)
    {
        color = readColor(network, surfaceOf(network), id);
        strands = readStrandColor(network, surfaceOf(network));
        color.ofStrands = strands.color;
    }
    else
        look = Look();
    usdcc_npr::ClearMaterial clear;
    clear.through = look->transmission();
    // What is wrong is only told when a picture needs it, and once.
    std::string problem;
    if (!look->problem.empty() && (look->hasTexture() || !(clear.through > 0.0f)))
        problem = "usdcc NPR: <" + id.GetString() + "> hides lines behind it that may show through: it uses " +
                  look->problem + ", which is not supported";
    if (look->hasTexture() || !problem.empty())
    {
        std::optional<HdUsdccNprClearTexture> const texture =
            look->hasTexture() ? std::optional<HdUsdccNprClearTexture>(look->clear) : std::nullopt;
        clear.key = (texture ? texture->Key() : std::string()) + problem;
        clear.coordinates = texture ? texture->channels[0].texture.coordinates : TfToken();
        clear.fallback = texture ? GfVec2d(texture->channels[0].texture.fallback) : GfVec2d(0.0);
        clear.load = [texture, problem]() -> std::shared_ptr<const usdcc_npr::ClearMap> {
            if (!problem.empty())
                TF_WARN("%s", problem.c_str());
            return texture ? texture->Load() : nullptr;
        };
    }
    return {look->isMirror, std::move(clear), std::move(color), strands.primvar, strands.isAbsorption};
}

}  // namespace

GfVec3f HdUsdccNprMaterial::ColorOfAbsorption(GfVec3f const& absorption)
{
    // That of much hair together (Chiang et al. 2016), for hair that is about as rough across as it is by itself.
    constexpr float kLong = 5.9f;
    GfVec3f color;
    for (int i = 0; i < 3; ++i)
        color[i] = std::exp(-kLong * std::sqrt(std::max(absorption[i], 0.0f)));
    return color;
}

void HdUsdccNprMaterial::_ReadAhead(HdRenderIndex& index)
{
    // Those that Hydra is about to ask: the ones before this one have been told and are clean.
    std::vector<HdUsdccNprMaterial*> materials = {this};
    HdChangeTracker& tracker = index.GetChangeTracker();
    for (SdfPath const& id : index.GetSprimSubtree(HdPrimTypeTokens->material, SdfPath::AbsoluteRootPath()))
    {
        auto* const material = dynamic_cast<HdUsdccNprMaterial*>(index.GetSprim(HdPrimTypeTokens->material, id));
        if (material && material != this && !material->_ahead && tracker.GetSprimDirtyBits(id) != Clean)
            materials.push_back(material);
    }
    const HdSceneIndexBaseRefPtr scene = index.GetTerminalSceneIndex();
    WorkParallelForN(
        materials.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                materials[i]->_ahead = ReadMaterial(scene, materials[i]->GetId());
        },
        1);
}

void HdUsdccNprMaterial::_SetUnread(HdRenderParam* renderParam, bool isUnread)
{
    if (isUnread != _isUnread)
        static_cast<HdUsdccNprRenderParam*>(renderParam)->AddUnreadMaterials(isUnread ? 1 : -1);
    _isUnread = isUnread;
}

void HdUsdccNprMaterial::Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits)
{
    HdUsdccNprRenderParam* const param = static_cast<HdUsdccNprRenderParam*>(renderParam);
    *dirtyBits = Clean;
    _SetUnread(renderParam, !param->WantsMaterials());
    // What the scene knows of it from before does no harm: nothing looks at it until a frame asks, and it is read
    // again before that frame.
    if (_isUnread)
    {
        _ahead.reset();
        return;
    }
    if (!_ahead)
        _ReadAhead(sceneDelegate->GetRenderIndex());
    Told told = std::move(*_ahead);
    _ahead.reset();
    param->CountReadMaterial();
    param->SetCoordinates(GetId(), {told.clear.coordinates, told.color.coordinates, told.strands, told.isAbsorption});
    usdcc_npr::Scene* const edits = param->EditScene();
    edits->setMirrorMaterial(GetId(), told.isMirror);
    edits->setClearMaterial(GetId(), std::move(told.clear));
    edits->setColorMaterial(GetId(), std::move(told.color));
}

void HdUsdccNprDirtyUnreadMaterials(HdRenderIndex& index)
{
    SdfPathVector unread;
    for (SdfPath const& id : index.GetSprimSubtree(HdPrimTypeTokens->material, SdfPath::AbsoluteRootPath()))
        if (auto* const material = dynamic_cast<HdUsdccNprMaterial*>(index.GetSprim(HdPrimTypeTokens->material, id));
            material && material->_isUnread)
            unread.push_back(id);
    HdUsdccNprDirtyMaterials(index, unread);
}

void HdUsdccNprMaterial::Finalize(HdRenderParam* renderParam)
{
    _SetUnread(renderParam, false);
    usdcc_npr::Scene* const edits = static_cast<HdUsdccNprRenderParam*>(renderParam)->EditScene();
    edits->setMirrorMaterial(GetId(), false);
    edits->setClearMaterial(GetId(), 0.0f);
    edits->setColorMaterial(GetId(), {});
    static_cast<HdUsdccNprRenderParam*>(renderParam)->SetCoordinates(GetId(), {});
}

PXR_NAMESPACE_CLOSE_SCOPE
