#include "hydra/strandColor.h"

#include <pxr/base/tf/stringUtils.h>
#include <pxr/imaging/hd/materialConnectionSchema.h>
#include <pxr/imaging/hd/materialNodeParameterSchema.h>
#include <pxr/imaging/hd/tokens.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <utility>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

// What a node does with its inputs. A single number is in all four places, so most of it goes place by place.
enum class Op
{
    kNumbers,  // with no input: its own
    kPrimvar,  // the same, for curves that have none
    kTexture,  // at the coordinates of its input
    kPick,     // one place of it
    kJoin,     // a number for each place
    kAddAlpha,
    kAdd,
    kSubtract,
    kMultiply,
    kDivide,
    kModulo,
    kPower,
    kLeast,
    kMost,
    kInvert,
    kAbsolute,
    kSign,
    kFloor,
    kCeil,
    kRound,
    kRoot,
    kLog,
    kExp,
    kSine,
    kCosine,
    kClamp,
    kRemap,
    kRange,
    kSmooth,
    kContrast,
    kMix,
    kOverlay,
    kScreen,
    kBurn,
    kDodge,
    kDifference,
    kPlus,
    kMinus,
    kToHsv,
    kToRgb,
    kAdjustHsv,
    kLuminance,
    kSaturate,
    kIfGreater,
    kIfGreaterOrEqual,
    kIfEqual,
    kRampAcross,
    kAbsorptionOfColor,    // what hair of a color takes away of the light
    kAbsorptionOfMelanin,
    kColorOfAbsorption,    // and the color of hair that takes so much away
};

constexpr size_t kMostInputs = 7;

struct Input
{
    const char* name;
    GfVec4f fallback;
};

struct Known
{
    Op op;
    std::vector<Input> inputs;
};

// The nodes of MaterialX that do the same to each strand, by the middle of their names. See its stdlib_defs.mtlx.
std::map<std::string, Known> const& KnownNodes()
{
    static const GfVec4f zero(0.0f), one(1.0f), half(0.5f), lumas(0.2722287f, 0.6740818f, 0.0536895f, 0.0f);
    static const auto composed = [](Op op) { return Known{op, {{"fg", zero}, {"bg", zero}, {"mix", one}}}; };
    static const auto alone = [](Op op) { return Known{op, {{"in", zero}}}; };
    static const std::map<std::string, Known> known = {
        {"add", {Op::kAdd, {{"in1", zero}, {"in2", zero}}}},
        {"subtract", {Op::kSubtract, {{"in1", zero}, {"in2", zero}}}},
        {"multiply", {Op::kMultiply, {{"in1", zero}, {"in2", one}}}},
        {"divide", {Op::kDivide, {{"in1", zero}, {"in2", one}}}},
        {"modulo", {Op::kModulo, {{"in1", zero}, {"in2", one}}}},
        {"power", {Op::kPower, {{"in1", zero}, {"in2", one}}}},
        {"min", {Op::kLeast, {{"in1", zero}, {"in2", zero}}}},
        {"max", {Op::kMost, {{"in1", zero}, {"in2", zero}}}},
        {"invert", {Op::kInvert, {{"in", zero}, {"amount", one}}}},
        {"absval", alone(Op::kAbsolute)},
        {"sign", alone(Op::kSign)},
        {"floor", alone(Op::kFloor)},
        {"ceil", alone(Op::kCeil)},
        {"round", alone(Op::kRound)},
        {"sqrt", alone(Op::kRoot)},
        {"ln", {Op::kLog, {{"in", one}}}},
        {"exp", alone(Op::kExp)},
        {"sin", alone(Op::kSine)},
        {"cos", alone(Op::kCosine)},
        {"clamp", {Op::kClamp, {{"in", zero}, {"low", zero}, {"high", one}}}},
        {"remap", {Op::kRemap, {{"in", zero}, {"inlow", zero}, {"inhigh", one}, {"outlow", zero}, {"outhigh", one}}}},
        {"range",
         {Op::kRange,
          {{"in", zero}, {"inlow", zero}, {"inhigh", one}, {"outlow", zero}, {"outhigh", one}, {"gamma", one}, {"doclamp", zero}}}},
        {"smoothstep", {Op::kSmooth, {{"in", zero}, {"low", zero}, {"high", one}}}},
        {"contrast", {Op::kContrast, {{"in", zero}, {"amount", one}, {"pivot", half}}}},
        {"mix", {Op::kMix, {{"fg", zero}, {"bg", zero}, {"mix", zero}}}},
        {"overlay", composed(Op::kOverlay)},
        {"screen", composed(Op::kScreen)},
        {"burn", composed(Op::kBurn)},
        {"dodge", composed(Op::kDodge)},
        {"difference", composed(Op::kDifference)},
        {"plus", composed(Op::kPlus)},
        {"minus", composed(Op::kMinus)},
        {"rgbtohsv", alone(Op::kToHsv)},
        {"hsvtorgb", alone(Op::kToRgb)},
        {"hsvadjust", {Op::kAdjustHsv, {{"in", zero}, {"amount", GfVec4f(0.0f, 1.0f, 1.0f, 1.0f)}}}},
        {"luminance", {Op::kLuminance, {{"in", zero}, {"lumacoeffs", lumas}}}},
        {"saturate", {Op::kSaturate, {{"in", zero}, {"amount", one}, {"lumacoeffs", lumas}}}},
        {"ifgreater", {Op::kIfGreater, {{"value1", one}, {"value2", zero}, {"in1", zero}, {"in2", zero}}}},
        {"ifgreatereq", {Op::kIfGreaterOrEqual, {{"value1", one}, {"value2", zero}, {"in1", zero}, {"in2", zero}}}},
        {"ifequal", {Op::kIfEqual, {{"value1", zero}, {"value2", zero}, {"in1", zero}, {"in2", zero}}}},
    };
    return known;
}

// See Chiang et al. 2016, for hair that is about as rough across as it is by itself.
constexpr float kLong = 5.9f;

GfVec4f Mixed(GfVec4f const& a, GfVec4f const& b, GfVec4f const& amount)
{
    return a + GfCompMult(b - a, amount);
}

GfVec4f ToHsv(GfVec4f const& c)
{
    const float most = std::max({c[0], c[1], c[2]}), range = most - std::min({c[0], c[1], c[2]});
    const float saturation = most > 0.0f ? range / most : 0.0f;
    float hue = 0.0f;
    if (saturation > 0.0f)
        hue = (c[0] >= most ? (c[1] - c[2]) / range : c[1] >= most ? 2.0f + (c[2] - c[0]) / range : 4.0f + (c[0] - c[1]) / range) / 6.0f;
    return GfVec4f(hue < 0.0f ? hue + 1.0f : hue, saturation, most, c[3]);
}

GfVec4f ToRgb(GfVec4f const& c)
{
    // Each of the three is a trapezoid over the hue.
    const auto at = [&](float shift) {
        const float hue = 6.0f * (c[0] + shift - std::floor(c[0] + shift));
        return c[2] * (1.0f - c[1] * (1.0f - std::clamp(std::abs(hue - 3.0f) - 1.0f, 0.0f, 1.0f)));
    };
    return GfVec4f(at(0.0f), at(2.0f / 3.0f), at(1.0f / 3.0f), c[3]);
}

// `in` are the values of its inputs, of which there are as many as it needs.
GfVec4f Do(Op op, std::array<GfVec4f, kMostInputs> const& in, int at)
{
    const auto each = [&](auto const& what) {
        GfVec4f result;
        for (int i = 0; i < 4; ++i)
            result[i] = what(i);
        return result;
    };
    const auto luminance = [&](GfVec4f const& coefficients) {
        return in[0][0] * coefficients[0] + in[0][1] * coefficients[1] + in[0][2] * coefficients[2];
    };
    const auto remapped = [&](int i) { return (in[0][i] - in[1][i]) / (in[2][i] - in[1][i]); };
    // Of the two that are laid over each other, `in[1]` is below.
    const auto composed = [&](auto const& what) { return Mixed(in[1], each(what), in[2]); };
    switch (op)
    {
    case Op::kNumbers:
    case Op::kPrimvar:
    case Op::kTexture: break;
    case Op::kPick: return GfVec4f(in[0][at]);
    case Op::kJoin: return GfVec4f(in[0][0], in[1][0], in[2][0], in[3][0]);
    case Op::kAddAlpha: return GfVec4f(in[0][0], in[0][1], in[0][2], in[1][0]);
    case Op::kAdd: return in[0] + in[1];
    case Op::kSubtract: return in[0] - in[1];
    case Op::kMultiply: return GfCompMult(in[0], in[1]);
    case Op::kDivide: return GfCompDiv(in[0], in[1]);
    case Op::kModulo: return each([&](int i) { return in[0][i] - in[1][i] * std::floor(in[0][i] / in[1][i]); });
    case Op::kPower: return each([&](int i) { return std::pow(in[0][i], in[1][i]); });
    case Op::kLeast: return each([&](int i) { return std::min(in[0][i], in[1][i]); });
    case Op::kMost: return each([&](int i) { return std::max(in[0][i], in[1][i]); });
    case Op::kInvert: return in[1] - in[0];
    case Op::kAbsolute: return each([&](int i) { return std::abs(in[0][i]); });
    case Op::kSign: return each([&](int i) { return float(in[0][i] > 0.0f) - float(in[0][i] < 0.0f); });
    case Op::kFloor: return each([&](int i) { return std::floor(in[0][i]); });
    case Op::kCeil: return each([&](int i) { return std::ceil(in[0][i]); });
    case Op::kRound: return each([&](int i) { return std::floor(in[0][i] + 0.5f); });
    case Op::kRoot: return each([&](int i) { return std::sqrt(in[0][i]); });
    case Op::kLog: return each([&](int i) { return std::log(in[0][i]); });
    case Op::kExp: return each([&](int i) { return std::exp(in[0][i]); });
    case Op::kSine: return each([&](int i) { return std::sin(in[0][i]); });
    case Op::kCosine: return each([&](int i) { return std::cos(in[0][i]); });
    case Op::kClamp: return each([&](int i) { return std::min(std::max(in[0][i], in[1][i]), in[2][i]); });
    case Op::kRemap: return each([&](int i) { return in[3][i] + remapped(i) * (in[4][i] - in[3][i]); });
    case Op::kRange:
        return each([&](int i) {
            const float part = std::copysign(std::pow(std::abs(remapped(i)), 1.0f / in[5][i]), remapped(i));
            const float value = in[3][i] + part * (in[4][i] - in[3][i]);
            return in[6][i] != 0.0f ? std::min(std::max(value, in[3][i]), in[4][i]) : value;
        });
    case Op::kSmooth:
        return each([&](int i) {
            if (in[0][i] <= in[1][i] || in[0][i] >= in[2][i])
                return in[0][i] >= in[2][i] ? 1.0f : 0.0f;
            return remapped(i) * remapped(i) * (3.0f - 2.0f * remapped(i));
        });
    case Op::kContrast: return GfCompMult(in[0] - in[2], in[1]) + in[2];
    case Op::kMix: return Mixed(in[1], in[0], in[2]);
    case Op::kOverlay:
        return composed([&](int i) {
            return in[1][i] >= 0.5f ? 1.0f - 2.0f * (1.0f - in[0][i]) * (1.0f - in[1][i]) : 2.0f * in[0][i] * in[1][i];
        });
    case Op::kScreen: return composed([&](int i) { return 1.0f - (1.0f - in[0][i]) * (1.0f - in[1][i]); });
    // These two are 0 as a whole where they would be endless.
    case Op::kBurn:
        return each([&](int i) {
            const float burnt = 1.0f - (1.0f - in[1][i]) / in[0][i];
            return std::abs(in[0][i]) < 1e-8f ? 0.0f : in[1][i] + in[2][i] * (burnt - in[1][i]);
        });
    case Op::kDodge:
        return each([&](int i) {
            const float rest = 1.0f - in[0][i];
            return std::abs(rest) < 1e-8f ? 0.0f : in[1][i] + in[2][i] * (in[1][i] / rest - in[1][i]);
        });
    case Op::kDifference: return composed([&](int i) { return std::abs(in[0][i] - in[1][i]); });
    case Op::kPlus: return composed([&](int i) { return in[1][i] + in[0][i]; });
    case Op::kMinus: return composed([&](int i) { return in[1][i] - in[0][i]; });
    case Op::kToHsv: return ToHsv(in[0]);
    case Op::kToRgb: return ToRgb(in[0]);
    case Op::kAdjustHsv:
    {
        GfVec4f const hsv = ToHsv(in[0]);
        return ToRgb(GfVec4f(hsv[0] + in[1][0], hsv[1] * in[1][1], hsv[2] * in[1][2], hsv[3]));
    }
    case Op::kLuminance: return GfVec4f(luminance(in[1]), luminance(in[1]), luminance(in[1]), in[0][3]);
    case Op::kSaturate: return Mixed(GfVec4f(luminance(in[2])), in[0], in[1]);
    case Op::kIfGreater: return in[0][0] > in[1][0] ? in[2] : in[3];
    case Op::kIfGreaterOrEqual: return in[0][0] >= in[1][0] ? in[2] : in[3];
    case Op::kIfEqual: return in[0][0] == in[1][0] ? in[2] : in[3];
    case Op::kRampAcross: return Mixed(in[0], in[1], GfVec4f(std::clamp(in[2][0], 0.0f, 1.0f)));
    case Op::kAbsorptionOfColor:
        return each([&](int i) {
            const float root = std::log(std::clamp(in[0][i], 1e-4f, 1.0f)) / kLong;
            return root * root;
        });
    case Op::kAbsorptionOfMelanin:
    {
        // See mx_deon_hair_absorption_from_melanin() of MaterialX.
        const float melanin = -std::log(std::max(1.0f - in[0][0], 0.0001f));
        return each([&](int i) {
            return -melanin * ((1.0f - in[1][0]) * std::log(std::max(in[2][i], 1e-4f)) +
                               in[1][0] * std::log(std::max(in[3][i], 1e-4f)));
        });
    }
    case Op::kColorOfAbsorption:
        return each([&](int i) { return std::exp(-kLong * std::sqrt(std::max(in[0][i], 0.0f))); });
    }
    return GfVec4f(0.0f);
}

}  // namespace

struct HdUsdccNprStrandColor::Node
{
    Op op = Op::kNumbers;
    std::array<int, kMostInputs> inputs{-1, -1, -1, -1, -1, -1, -1};  // the nodes that they come from
    int at = 0;            // which place, primvar or texture
    GfVec4f value{0.0f};   // of its own
};

// Follows a network from its surface on. What it gives are places in the list of nodes, or -1 for what it can't tell.
class HdUsdccNprStrandColor::Builder
{
public:
    Builder(HdMaterialNetworkSchema const& network, HdUsdccNprStrandColor* color) : _network(network), _color(color) {}

    int Surface(HdMaterialNodeSchema const& node, int depth)
    {
        constexpr int kMostMixes = 8;
        const std::string name = _nameOf(node);
        const auto product = [&](const char* amount, const char* color, float fallback) {
            return _add(Op::kMultiply, {_input(node, color, GfVec4f(fallback)), _input(node, amount, GfVec4f(1.0f))});
        };
        if (depth > kMostMixes)
            return -1;
        if (TfStringStartsWith(name, "ND_mix_surfaceshader"))
            return _add(Op::kMix, {Surface(_above(node, "fg"), depth + 1), Surface(_above(node, "bg"), depth + 1),
                                   _input(node, "mix", GfVec4f(0.0f))});
        if (name == "ND_surface")
        {
            HdMaterialNodeSchema const hair = _above(node, "bsdf");
            if (!TfStringStartsWith(_nameOf(hair), "ND_chiang_hair_bsdf"))
                return -1;
            return _add(Op::kColorOfAbsorption, {_input(hair, "absorption_coefficient", GfVec4f(0.0f))});
        }
        if (name == "UsdPreviewSurface" || TfStringStartsWith(name, "ND_UsdPreviewSurface_surfaceshader"))
            return _input(node, "diffuseColor", GfVec4f(0.18f));
        if (TfStringStartsWith(name, "ND_standard_surface_surfaceshader"))
            return product("base", "base_color", 0.8f);
        if (TfStringStartsWith(name, "ND_open_pbr_surface_surfaceshader"))
            return product("base_weight", "base_color", 0.8f);
        if (TfStringStartsWith(name, "ND_surface_unlit"))
            return product("emission", "emission_color", 1.0f);
        return -1;
    }

private:
    static constexpr size_t kMostNodes = 512;

    static std::string _nameOf(HdMaterialNodeSchema const& node)
    {
        HdTokenDataSourceHandle const identifier = node ? node.GetNodeIdentifier() : nullptr;
        return identifier ? identifier->GetTypedValue(0.0f).GetString() : std::string();
    }

    static HdMaterialConnectionSchema _connection(HdMaterialNodeSchema const& node, const char* input)
    {
        HdMaterialConnectionVectorContainerSchema const connections =
            node ? node.GetInputConnections() : HdMaterialConnectionVectorContainerSchema(nullptr);
        HdMaterialConnectionVectorSchema const found =
            connections ? connections.Get(TfToken(input)) : HdMaterialConnectionVectorSchema(nullptr);
        return found && found.GetNumElements() > 0 ? found.GetElement(0) : HdMaterialConnectionSchema(nullptr);
    }

    HdMaterialNodeSchema _above(HdMaterialNodeSchema const& node, const char* input) const
    {
        HdMaterialConnectionSchema const connection = _connection(node, input);
        HdTokenDataSourceHandle const path = connection ? connection.GetUpstreamNodePath() : nullptr;
        return _network.GetNodes().Get(path ? path->GetTypedValue(0.0f) : TfToken());
    }

    static VtValue _get(HdMaterialNodeSchema const& node, const char* name)
    {
        HdMaterialNodeParameterContainerSchema const parameters = node.GetParameters();
        HdMaterialNodeParameterSchema const parameter =
            parameters ? parameters.Get(TfToken(name)) : HdMaterialNodeParameterSchema(nullptr);
        HdSampledDataSourceHandle const source = parameter ? parameter.GetValue() : nullptr;
        return source ? source->GetValue(0.0f) : VtValue();
    }

    // The numbers of a parameter as a node has them.
    static GfVec4f _number(HdMaterialNodeSchema const& node, const char* name, GfVec4f const& fallback)
    {
        VtValue const value = _get(node, name);
        if (value.IsHolding<bool>())
            return GfVec4f(value.UncheckedGet<bool>() ? 1.0f : 0.0f);
        std::vector<float> const numbers = HdUsdccNprNumbers(value);
        if (numbers.empty())
            return fallback;
        if (numbers.size() == 1)
            return GfVec4f(numbers[0]);
        GfVec4f result(0.0f, 0.0f, 0.0f, 1.0f);
        std::copy(numbers.begin(), numbers.end(), result.data());
        return result;
    }

    int _push(Node const& node)
    {
        std::vector<Node>& nodes = _color->_nodes;
        if (nodes.size() >= kMostNodes)
            return -1;
        nodes.push_back(node);
        return int(nodes.size()) - 1;
    }

    int _numbers(GfVec4f const& value)
    {
        Node node;
        node.value = value;
        return _push(node);
    }

    // With numbers only it is done here and now.
    int _add(Op op, std::vector<int> const& inputs, int at = 0)
    {
        Node node;
        node.op = op;
        node.at = at;
        bool isKnown = true;
        std::array<GfVec4f, kMostInputs> values;
        for (size_t i = 0; i < inputs.size(); ++i)
        {
            if (inputs[i] < 0)
                return -1;
            Node const& input = _color->_nodes[size_t(inputs[i])];
            isKnown = isKnown && input.op == Op::kNumbers;
            values[i] = input.value;
            node.inputs[i] = inputs[i];
        }
        return isKnown ? _numbers(Do(op, values, at)) : _push(node);
    }

    int _primvar(std::string const& name, GfVec4f const& fallback)
    {
        if (name.empty())
            return -1;
        std::vector<TfToken>& names = _color->_primvars;
        const auto found = std::find(names.begin(), names.end(), TfToken(name));
        Node node;
        node.op = Op::kPrimvar;
        node.at = int(found - names.begin());
        node.value = fallback;
        if (found == names.end())
            names.push_back(TfToken(name));
        return _push(node);
    }

    // What is connected to an input.
    int _texture(HdMaterialNodeSchema const& node, const char* input)
    {
        std::string unused;
        std::optional<HdUsdccNprValue> const value = HdUsdccNprFollow(_network, node, TfToken(input), &unused);
        if (!value || value->parts.empty() || !value->texture)
            return -1;
        HdUsdccNprColorTexture::Factor factor;
        for (size_t i = 0; i < 3; ++i)
            factor.sums[i] = value->parts[value->parts.size() < 3 ? std::min(i, value->parts.size() - 1) : i];
        factor.texture = *value->texture;
        const int place = _primvar(factor.texture.coordinates.GetString(), GfVec4f(0.0f));
        _color->_textures.push_back({{{GfVec3f(1.0f), {std::move(factor)}}}});
        return _add(Op::kTexture, {place}, int(_color->_textures.size()) - 1);
    }

    int _input(HdMaterialNodeSchema const& node, const char* name, GfVec4f const& fallback)
    {
        HdMaterialConnectionSchema const connection = _connection(node, name);
        if (!connection)
            return _numbers(_number(node, name, fallback));
        HdTokenDataSourceHandle const path = connection.GetUpstreamNodePath();
        HdTokenDataSourceHandle const output = connection.GetUpstreamNodeOutputName();
        const std::string key = (path ? path->GetTypedValue(0.0f).GetString() : std::string()) + "." +
                                (output ? output->GetTypedValue(0.0f).GetString() : std::string());
        // Until it is known it is none: a network may lead back to where it began.
        const auto [found, isNew] = _known.emplace(key, -1);
        if (!isNew)
            return found->second;
        HdMaterialNodeSchema const above = _above(node, name);
        const std::string kind = _nameOf(above);
        const int result = kind.find("UsdUVTexture") != std::string::npos || TfStringStartsWith(kind, "ND_image_") ||
                                   TfStringStartsWith(kind, "ND_tiledimage_")
                               ? _texture(node, name)
                               : _node(above, kind, output ? output->GetTypedValue(0.0f).GetString() : std::string());
        _known[key] = result;
        return result;
    }

    int _node(HdMaterialNodeSchema const& node, std::string const& whole, std::string const& output)
    {
        const GfVec4f zero(0.0f);
        const std::string name = TfStringStartsWith(whole, "ND_") ? whole.substr(3) : whole;
        if (name == "chiang_hair_absorption_from_color")
            return _add(Op::kAbsorptionOfColor, {_input(node, "color", GfVec4f(1.0f))});
        if (name == "deon_hair_absorption_from_melanin")
            return _add(Op::kAbsorptionOfMelanin,
                        {_input(node, "melanin_concentration", GfVec4f(0.25f)), _input(node, "melanin_redness", GfVec4f(0.5f)),
                         _input(node, "eumelanin_color", GfVec4f(0.657704f, 0.498077f, 0.254107f, 1.0f)),
                         _input(node, "pheomelanin_color", GfVec4f(0.829444f, 0.67032f, 0.349938f, 1.0f))});
        std::vector<std::string> const words = TfStringTokenize(name, "_");
        if (words.size() < 2)
            return -1;
        std::string const& kind = words[0];
        // Behind the type may be what kind of numbers it has besides, as in color3FA.
        std::string type = words[1];
        while (!type.empty() && type.back() >= 'A' && type.back() <= 'Z')
            type.pop_back();
        const std::string besides = words[1].substr(type.size());
        const size_t count = HdUsdccNprCountOf(type);
        if (kind == "UsdPrimvarReader")
            return _connection(node, "varname") ? -1
                                                : _primvar(HdUsdccNprText(_get(node, "varname")), _number(node, "fallback", zero));
        if (count == 0)
            return -1;
        if (kind == "geompropvalue")
            return _connection(node, "geomprop") ? -1
                                                 : _primvar(HdUsdccNprText(_get(node, "geomprop")), _number(node, "default", zero));
        if (kind == "geomcolor")
            return _primvar(HdTokens->displayColor.GetString(), zero);
        if (kind == "texcoord")
            return _number(node, "index", zero)[0] == 0.0f ? _primvar("st", zero) : -1;
        if (kind == "constant")
            return _input(node, "value", zero);
        if (kind == "dot")
            return _input(node, "in", zero);
        if (kind == "convert")
        {
            const size_t to = words.size() > 2 ? HdUsdccNprCountOf(words[2]) : 0;
            const int in = to > 0 ? _input(node, "in", zero) : -1;
            if (count == 2 && to > 2)
                return _add(Op::kJoin, {_add(Op::kPick, {in}, 0), _add(Op::kPick, {in}, 1), _numbers(zero), _numbers(GfVec4f(1.0f))});
            return count == 3 && to == 4 ? _add(Op::kAddAlpha, {in, _numbers(GfVec4f(1.0f))})
                   : count > 1 && to == 1 ? _add(Op::kPick, {in}, 0)
                                          : in;
        }
        if (kind == "extract")
            return _connection(node, "index")
                       ? -1
                       : _add(Op::kPick, {_input(node, "in", zero)}, std::clamp(int(_number(node, "index", zero)[0]), 0, int(count) - 1));
        if (kind == "separate2" || kind == "separate3" || kind == "separate4")
        {
            const char last = output.empty() ? ' ' : output.back();
            const size_t at = std::min(std::string("rgba").find(last), std::string("xyzw").find(last));
            return at < count ? _add(Op::kPick, {_input(node, "in", zero)}, int(at)) : -1;
        }
        if (kind == "combine2" && besides == "CF")
            return _add(Op::kAddAlpha, {_input(node, "in1", zero), _input(node, "in2", zero)});
        if ((kind == "combine2" || kind == "combine3" || kind == "combine4") && besides.empty())
            return _add(Op::kJoin, {_input(node, "in1", zero), _input(node, "in2", zero),
                                    count > 2 ? _input(node, "in3", zero) : _numbers(zero),
                                    count > 3 ? _input(node, "in4", zero) : _numbers(GfVec4f(1.0f))});
        if (kind == "ramplr")
            return _add(Op::kRampAcross, {_input(node, "valuel", zero), _input(node, "valuer", zero),
                                          _connection(node, "texcoord") ? _input(node, "texcoord", zero) : _primvar("st", zero)});
        const auto known = KnownNodes().find(kind);
        if (known == KnownNodes().end())
            return -1;
        std::vector<int> inputs;
        for (Input const& input : known->second.inputs)
            inputs.push_back(_input(node, input.name, input.fallback));
        return _add(known->second.op, inputs);
    }

    HdMaterialNetworkSchema _network;
    HdUsdccNprStrandColor* _color;
    std::map<std::string, int> _known;  // by node and output
};

HdUsdccNprStrandColor::HdUsdccNprStrandColor() = default;
HdUsdccNprStrandColor::~HdUsdccNprStrandColor() = default;

std::shared_ptr<const HdUsdccNprStrandColor> HdUsdccNprStrandColor::Read(HdMaterialNetworkSchema const& network,
                                                                         HdMaterialNodeSchema const& surface)
{
    std::shared_ptr<HdUsdccNprStrandColor> color(new HdUsdccNprStrandColor);
    const int last = Builder(network, color.get()).Surface(surface, 0);
    if (last < 0)
        return nullptr;
    color->_nodes.resize(size_t(last) + 1);
    for (Node const& node : color->_nodes)
    {
        color->_key += TfStringPrintf("%d:%d", int(node.op), node.at);
        for (const int input : node.inputs)
            color->_key += input < 0 ? std::string() : TfStringPrintf(",%d", input);
        color->_key += TfStringPrintf("(%.9g %.9g %.9g %.9g)", double(node.value[0]), double(node.value[1]),
                                      double(node.value[2]), double(node.value[3]));
    }
    for (TfToken const& name : color->_primvars)
        color->_key += " " + name.GetString();
    for (HdUsdccNprColorTexture const& texture : color->_textures)
        color->_key += " " + texture.Key();
    return color;
}

std::optional<GfVec3f> HdUsdccNprStrandColor::Single() const
{
    if (_nodes.back().op != Op::kNumbers)
        return std::nullopt;
    std::vector<GfVec4f> scratch;
    return At({}, &scratch);
}

bool HdUsdccNprStrandColor::Load() const
{
    // A material is made anew with each change of it, and most of these leave its textures as they are.
    static std::mutex knownMutex;
    static std::map<std::string, std::weak_ptr<const usdcc_npr::ColorMap>> known;
    std::lock_guard<std::mutex> lock(_mutex);
    if (_maps.empty())
        for (HdUsdccNprColorTexture const& texture : _textures)
        {
            std::string const key = texture.Key();
            std::shared_ptr<const usdcc_npr::ColorMap> map;
            {
                std::lock_guard<std::mutex> knownLock(knownMutex);
                for (auto it = known.begin(); it != known.end();)
                    it = it->second.expired() ? known.erase(it) : std::next(it);
                if (const auto found = known.find(key); found != known.end())
                    map = found->second.lock();
            }
            if (!map)
            {
                map = texture.LoadMap();
                std::lock_guard<std::mutex> knownLock(knownMutex);
                known[key] = map;
            }
            _maps.push_back(std::move(map));
        }
    return std::all_of(_maps.begin(), _maps.end(), [](auto const& map) { return bool(map); });
}

GfVec3f HdUsdccNprStrandColor::At(std::vector<GfVec4f const*> const& values, std::vector<GfVec4f>* scratch) const
{
    scratch->resize(_nodes.size());
    std::array<GfVec4f, kMostInputs> inputs;
    for (size_t i = 0; i < _nodes.size(); ++i)
    {
        Node const& node = _nodes[i];
        GfVec4f& result = (*scratch)[i];
        if (node.op == Op::kNumbers || node.op == Op::kPrimvar)
        {
            GfVec4f const* const told = node.op == Op::kPrimvar ? values[size_t(node.at)] : nullptr;
            result = told ? *told : node.value;
            continue;
        }
        for (size_t k = 0; k < kMostInputs && node.inputs[k] >= 0; ++k)
            inputs[k] = (*scratch)[size_t(node.inputs[k])];
        if (node.op == Op::kTexture)
        {
            usdcc_npr::ColorMap const& map = *_maps[size_t(node.at)];
            // Curves that do not say where they are on it have its mean.
            const bool isThere = values[size_t(_nodes[size_t(node.inputs[0])].at)] != nullptr;
            GfVec3f const color = isThere ? map.at(GfVec2d(double(inputs[0][0]), double(inputs[0][1])), 1.0) : map.mean();
            result = GfVec4f(color[0], color[1], color[2], 1.0f);
        }
        else
            result = Do(node.op, inputs, node.at);
    }
    GfVec3f color;
    for (int i = 0; i < 3; ++i)
    {
        const float value = scratch->back()[i];
        color[i] = std::isfinite(value) ? std::max(value, 0.0f) : 0.0f;
    }
    return color;
}

PXR_NAMESPACE_CLOSE_SCOPE
