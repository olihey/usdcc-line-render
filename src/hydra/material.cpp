#include "hydra/material.h"

#include "hydra/lineStyle.h"
#include "hydra/renderParam.h"
#include "hydra/texture.h"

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

// What counts of a material.
struct Look
{
    bool isMirror = false;
    float transmission = 0.0f;
    std::optional<HdUsdccNprClearTexture> texture;  // if it is not the same everywhere
    std::string problem;  // why what may be clear hides, if it does so for want of something that is not known
};

// How clear a surface is from place to place, where a texture says it. Nothing if none does.
//
// All that transmissionOf() does with an input that is no threshold goes evenly from its value at 0 to that at 1. So
// these are enough to have all others.
std::optional<HdUsdccNprClearTexture> clearTextureOf(HdMaterialNetworkSchema const& network,
                                                     HdMaterialNodeSchema const& node, std::string const& shader,
                                                     Inputs const& in, std::string* problem)
{
    HdUsdccNprClearTexture result;
    std::vector<const char*> names;
    // The one that cuts out most often comes first: others have to lie on the surface as it does.
    for (const char* const name : {"opacity", "geometry_opacity", "transmission", "transmission_weight",
                                   "transmission_color", "metalness", "base_metalness"})
    {
        const bool isPreview = shader.find("UsdPreviewSurface") != std::string::npos;
        if (!in.isConnected(name) || (isPreview && std::string(name) != "opacity"))
            continue;
        std::optional<HdUsdccNprValue> const value = HdUsdccNprFollow(network, node, TfToken(name), problem);
        if (!value || value->parts.empty())
            continue;
        HdUsdccNprChannel channel;
        for (size_t i = 0; i < channel.sum.size(); ++i)
            channel.sum[i] = value->parts.size() < 3 ? value->parts[0][i]
                                                     : brightness({value->parts[0][i], value->parts[1][i],
                                                                   value->parts[2][i]});
        // Numbers that come through a node are as good as a texture that is the same everywhere.
        if (!value->texture)
            channel.texture.path.clear();
        else if (!result.channels.empty() && !result.channels[0].texture.liesAs(*value->texture))
        {
            *problem = "textures that lie on it in different ways";
            continue;
        }
        else
            channel.texture = *value->texture;
        names.push_back(name);
        result.channels.push_back(channel);
    }
    if (names.empty())
        return std::nullopt;
    // Numbers first go into what the corners are.
    Inputs with = in;
    for (size_t i = names.size(); i-- > 0;)
        if (result.channels[i].texture.path.empty())
        {
            with.setTextured(names[i], std::clamp(result.channels[i].sum[4], 0.0f, 1.0f));
            names.erase(names.begin() + std::ptrdiff_t(i));
            result.channels.erase(result.channels.begin() + std::ptrdiff_t(i));
        }
    for (size_t corner = 0; corner < size_t(1) << names.size(); ++corner)
    {
        for (size_t i = 0; i < names.size(); ++i)
            with.setTextured(names[i], corner >> i & 1 ? 1.0f : 0.0f);
        result.ofCorners.push_back(transmissionOf(shader, with));
    }
    if (std::optional<float> const threshold = in.get<float>("opacityThreshold", 0.0f);
        threshold && *threshold > 0.0f && !names.empty() && std::string(names[0]) == "opacity" &&
        shader.find("UsdPreviewSurface") != std::string::npos)
    {
        // Cut out where the opacity is below it. What is left is all there.
        result.ofCorners = {1.0f, 0.0f};
        result.cut = usdcc_npr::ClearMap::Cut{1.0f - *threshold, 0.0f};
    }
    return result;
}

// That of the shader of a network, or nothing if there is none.
std::optional<Look> lookOf(HdMaterialNetworkSchema const& network)
{
    // Each of these is empty if the one before is.
    HdTokenDataSourceHandle const path =
        network.GetTerminals().Get(HdMaterialTerminalTokens->surface).GetUpstreamNodePath();
    HdMaterialNodeSchema const node =
        network.GetNodes().Get(path ? path->GetTypedValue(0.0f) : TfToken());
    HdTokenDataSourceHandle const shader = node.GetNodeIdentifier();
    if (!shader)
        return std::nullopt;
    const std::string name = shader->GetTypedValue(0.0f).GetString();
    const Inputs inputs(node);
    Look look{isMirror(name, inputs), transmissionOf(name, inputs), std::nullopt, {}};
    look.texture = clearTextureOf(network, node, name, inputs, &look.problem);
    // Only numbers after all.
    if (look.texture && look.texture->channels.empty())
    {
        look.transmission = look.texture->ofCorners[0];
        look.texture.reset();
    }
    return look;
}

// What a material says. From any thread: it only reads the scene.
HdUsdccNprMaterial::Told ReadMaterial(HdSceneIndexBaseRefPtr const& scene, SdfPath const& id)
{
    // From the scene itself: it only makes what is asked for, and not a copy of all nodes.
    HdContainerDataSourceHandle const prim = scene ? scene->GetPrim(id).dataSource : nullptr;
    HdMaterialSchema const material = prim ? HdMaterialSchema::GetFromParent(prim) : HdMaterialSchema(nullptr);
    // The one in MaterialX, or if there is none the one for all renderers.
    std::optional<Look> look = lookOf(material.GetMaterialNetwork(_tokens->mtlx));
    if (!look)
        look = lookOf(material.GetMaterialNetwork());
    if (!look)
        look = Look();
    usdcc_npr::ClearMaterial clear;
    clear.through = look->transmission;
    // What is wrong is only told when a picture needs it, and once.
    std::string problem;
    if (!look->problem.empty() && (look->texture || !(look->transmission > 0.0f)))
        problem = "usdcc NPR: <" + id.GetString() + "> hides lines behind it that may show through: it uses " +
                  look->problem + ", which is not supported";
    if (look->texture || !problem.empty())
    {
        clear.key = (look->texture ? look->texture->Key() : std::string()) + problem;
        clear.coordinates = look->texture ? look->texture->channels[0].texture.coordinates : TfToken();
        clear.load = [texture = look->texture, problem]() -> std::shared_ptr<const usdcc_npr::ClearMap> {
            if (!problem.empty())
                TF_WARN("%s", problem.c_str());
            return texture ? texture->Load() : nullptr;
        };
    }
    return {look->isMirror, std::move(clear)};
}

}  // namespace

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
    // Meshes have been read without the coordinates that it needs now.
    if (param->SetCoordinates(GetId(), told.clear.coordinates))
        HdUsdccNprDirtyPlacements(sceneDelegate->GetRenderIndex());
    usdcc_npr::Scene* const edits = param->EditScene();
    edits->setMirrorMaterial(GetId(), told.isMirror);
    edits->setClearMaterial(GetId(), std::move(told.clear));
}

void HdUsdccNprDirtyUnreadMaterials(HdRenderIndex& index)
{
    for (SdfPath const& id : index.GetSprimSubtree(HdPrimTypeTokens->material, SdfPath::AbsoluteRootPath()))
        if (auto* const material = dynamic_cast<HdUsdccNprMaterial*>(index.GetSprim(HdPrimTypeTokens->material, id));
            material && material->_isUnread)
            index.GetChangeTracker().MarkSprimDirty(id, HdMaterial::AllDirty);
}

void HdUsdccNprMaterial::Finalize(HdRenderParam* renderParam)
{
    _SetUnread(renderParam, false);
    usdcc_npr::Scene* const edits = static_cast<HdUsdccNprRenderParam*>(renderParam)->EditScene();
    edits->setMirrorMaterial(GetId(), false);
    edits->setClearMaterial(GetId(), 0.0f);
    static_cast<HdUsdccNprRenderParam*>(renderParam)->SetCoordinates(GetId(), TfToken());
}

PXR_NAMESPACE_CLOSE_SCOPE
