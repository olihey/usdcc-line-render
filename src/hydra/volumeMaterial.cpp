#include "hydra/volumeMaterial.h"

#include <pxr/base/tf/hash.h>
#include <pxr/base/tf/staticTokens.h>
#include <pxr/base/vt/value.h>
#include <pxr/imaging/hd/materialConnectionSchema.h>
#include <pxr/imaging/hd/materialNetworkSchema.h>
#include <pxr/imaging/hd/materialNodeParameterSchema.h>
#include <pxr/imaging/hd/materialNodeSchema.h>
#include <pxr/imaging/hd/materialSchema.h>
#include <pxr/imaging/hd/tokens.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

TF_DEFINE_PRIVATE_TOKENS(_tokens, (mtlx));

namespace {

// What one node says for a number of the field. One number is all three.
struct Value
{
    std::function<GfVec3f(float)> at;
    size_t key = 0;
    int cost = 1;  // how many nodes are asked for it. One that several others use counts for each
};

// A network can ask for a node as often as there are ways to it.
constexpr int kMostCost = 4096;
// The degrees of the colors of fire. Beyond the second one light gets blue, which no fire is.
constexpr float kCoolest = 800.0f, kHottest = 3200.0f;

// How strong the strongest of red, green and blue is at least in the paint of a fire.
constexpr float kDimmest = 0.75f;

float strongest(GfVec3f const& c) { return std::max({c[0], c[1], c[2]}); }

template <class Do>
GfVec3f each(Do&& run)
{
    GfVec3f result;
    for (int i = 0; i < 3; ++i)
    {
        const float value = run(i);
        result[i] = std::isfinite(value) ? value : 0.0f;
    }
    return result;
}

// The color of something that glows at so many degrees, as MaterialX has it (Kim et al., 2002): its luminance is 1.
GfVec3f blackbody(float kelvin)
{
    const double t = 1000.0 / double(std::clamp(kelvin, kCoolest, kHottest)), t2 = t * t, t3 = t2 * t;
    const double x = -0.2661239 * t3 - 0.2343580 * t2 + 0.8776956 * t + 0.179910, x2 = x * x, x3 = x2 * x;
    const double y = t > 1000.0 / 2222.0 ? -1.1063814 * x3 - 1.34811020 * x2 + 2.18555832 * x - 0.20219683
                                         : -0.9549476 * x3 - 1.37418593 * x2 + 2.09137015 * x - 0.16748867;
    const double X = x / y, Z = (1.0 - x - y) / y;
    return GfVec3f(float(std::max(3.2406 * X - 1.5372 - 0.4986 * Z, 0.0)),
                   float(std::max(-0.9689 * X + 1.8758 + 0.0415 * Z, 0.0)),
                   float(std::max(0.0557 * X - 0.2040 + 1.0570 * Z, 0.0)));
}

std::optional<GfVec3f> numbersOf(VtValue const& value)
{
    if (value.IsHolding<GfVec3f>())
        return value.UncheckedGet<GfVec3f>();
    if (const VtValue three = VtValue::Cast<GfVec3f>(value); three.IsHolding<GfVec3f>())
        return three.UncheckedGet<GfVec3f>();
    if (const VtValue one = VtValue::Cast<float>(value); one.IsHolding<float>())
        return GfVec3f(one.UncheckedGet<float>());
    return std::nullopt;
}

class Reader
{
public:
    explicit Reader(HdMaterialNetworkSchema const& network) : _nodes(network.GetNodes()) {}

    std::set<std::string> fields;  // whose numbers were asked for
    std::string problem;

    HdMaterialNodeSchema node(TfToken const& path) const { return _nodes.Get(path); }
    static std::string kind(HdMaterialNodeSchema const& node)
    {
        HdTokenDataSourceHandle const id = node ? node.GetNodeIdentifier() : nullptr;
        return id ? id->GetTypedValue(0.0f).GetString() : std::string();
    }
    // The node an input is connected with. Empty if it is none.
    static TfToken before(HdMaterialNodeSchema const& node, const char* input)
    {
        HdMaterialConnectionVectorContainerSchema const all = node.GetInputConnections();
        HdMaterialConnectionVectorSchema const connected =
            all ? all.Get(TfToken(input)) : HdMaterialConnectionVectorSchema(nullptr);
        if (!connected || connected.GetNumElements() == 0)
            return TfToken();
        HdTokenDataSourceHandle const path = connected.GetElement(0).GetUpstreamNodePath();
        return path ? path->GetTypedValue(0.0f) : TfToken();
    }

    std::optional<Value> input(HdMaterialNodeSchema const& node, const char* name, GfVec3f const& fallback)
    {
        if (const TfToken path = before(node, name); !path.IsEmpty())
            return _value(path);
        const VtValue said = _parameter(node, name);
        const std::optional<GfVec3f> value = said.IsEmpty() ? std::optional<GfVec3f>(fallback) : numbersOf(said);
        if (!value)
            return _fail("an input '" + std::string(name) + "' that is no number");
        return _constant(*value);
    }

    // The light of an EDF.
    std::optional<Value> light(TfToken const& path, int depth = 0)
    {
        HdMaterialNodeSchema const at = node(path);
        const std::string name = kind(at);
        if (depth > 32)
            return _fail("a loop");
        if (name == "ND_uniform_edf")
            return input(at, "color", GfVec3f(1.0f));
        return _together(at, name, "edf", depth, [this](TfToken const& next, int d) { return light(next, d); });
    }

    // What a VDF takes away and what it scatters, one of both.
    std::optional<Value> medium(TfToken const& path, const char* part, int depth = 0)
    {
        HdMaterialNodeSchema const at = node(path);
        const std::string name = kind(at);
        if (depth > 32)
            return _fail("a loop");
        if (name == "ND_absorption_vdf" || name == "ND_anisotropic_vdf")
            return name == "ND_absorption_vdf" && std::string(part) == "scattering"
                       ? std::optional<Value>(_constant(GfVec3f(0.0f)))
                       : input(at, part, GfVec3f(0.0f));
        return _together(at, name, "vdf", depth, [&](TfToken const& next, int d) { return medium(next, part, d); });
    }

private:
    static VtValue _parameter(HdMaterialNodeSchema const& node, const char* name)
    {
        HdMaterialNodeParameterContainerSchema const all = node.GetParameters();
        HdMaterialNodeParameterSchema const parameter =
            all ? all.Get(TfToken(name)) : HdMaterialNodeParameterSchema(nullptr);
        HdSampledDataSourceHandle const source = parameter ? parameter.GetValue() : nullptr;
        return source ? source->GetValue(0.0f) : VtValue();
    }
    static Value _constant(GfVec3f const& value)
    {
        return {[value](float) { return value; }, TfHash::Combine(value[0], value[1], value[2]), 1};
    }
    std::nullopt_t _fail(std::string const& what)
    {
        if (problem.empty())
            problem = what;
        return std::nullopt;
    }
    std::optional<Value> _known(Value value)
    {
        return value.cost > kMostCost ? std::optional<Value>(_fail("too many nodes")) : std::optional<Value>(value);
    }

    // `run` makes one number of those of the inputs, each for red, green and blue.
    template <class Do>
    std::optional<Value> _of(HdMaterialNodeSchema const& node, std::string const& name,
                             std::vector<std::pair<const char*, float>> const& inputs, Do run)
    {
        std::vector<Value> from;
        Value result;
        result.key = TfHash()(name);
        for (auto const& [input, fallback] : inputs)
        {
            std::optional<Value> value = this->input(node, input, GfVec3f(fallback));
            if (!value)
                return std::nullopt;
            result.key = TfHash::Combine(result.key, value->key);
            result.cost += value->cost;
            from.push_back(std::move(*value));
        }
        result.at = [from = std::move(from), run](float x) {
            std::vector<GfVec3f> in;
            in.reserve(from.size());
            for (Value const& value : from)
                in.push_back(value.at(x));
            return each([&](int i) { return run(in, i); });
        };
        return _known(std::move(result));
    }

    // Sums and products of EDFs or VDFs.
    template <class Next>
    std::optional<Value> _together(HdMaterialNodeSchema const& at, std::string const& name, std::string const& type,
                                   int depth, Next&& next)
    {
        const auto connected = [&](const char* input) {
            const TfToken path = before(at, input);
            return path.IsEmpty() ? std::optional<Value>(_constant(GfVec3f(0.0f))) : next(path, depth + 1);
        };
        const auto join = [&](std::optional<Value> const& a, std::optional<Value> const& b,
                              std::optional<Value> const& t, auto run) -> std::optional<Value> {
            if (!a || !b || !t)
                return std::nullopt;
            return _known({[a = *a, b = *b, t = *t, run](float x) {
                               const GfVec3f p = a.at(x), q = b.at(x), r = t.at(x);
                               return each([&](int i) { return run(p[i], q[i], r[i]); });
                           },
                           TfHash::Combine(name, a->key, b->key, t->key), a->cost + b->cost + t->cost + 1});
        };
        const std::optional<Value> none = _constant(GfVec3f(0.0f));
        if (name == "ND_multiply_" + type + "F" || name == "ND_multiply_" + type + "C")
            return join(connected("in1"), input(at, "in2", GfVec3f(1.0f)), none,
                        [](float a, float b, float) { return a * b; });
        if (name == "ND_add_" + type)
            return join(connected("in1"), connected("in2"), none, [](float a, float b, float) { return a + b; });
        if (name == "ND_mix_" + type)
            return join(connected("bg"), connected("fg"), input(at, "mix", GfVec3f(0.0f)),
                        [](float a, float b, float t) { return a + (b - a) * t; });
        return _fail(name.empty() ? "a node that is not there" : "the node " + name);
    }

    std::optional<Value> _value(TfToken const& path)
    {
        if (const auto known = _values.find(path); known != _values.end())
            return known->second ? known->second : std::optional<Value>(_fail("a loop"));
        // Nothing until it is known: it is asked for again only by itself.
        _values[path] = std::nullopt;
        return _values[path] = _read(node(path));
    }

    std::optional<Value> _read(HdMaterialNodeSchema const& at)
    {
        using In = std::vector<GfVec3f> const&;
        const std::string name = kind(at);
        // ND_multiply_color3FA is a `multiply`, whatever it multiplies.
        const size_t first = name.rfind("ND_", 0) == 0 ? 3 : 0;
        const std::string base = name.substr(first, name.find('_', first) - first);
        if (base == "geompropvalue")
        {
            const VtValue said = _parameter(at, "geomprop");
            const std::string field = said.IsHolding<std::string>() ? said.UncheckedGet<std::string>()
                                      : said.IsHolding<TfToken>()   ? said.UncheckedGet<TfToken>().GetString()
                                                                    : std::string();
            if (field.empty() || name != "ND_geompropvalue_float")
                return _fail("the node " + name + ", which is no field with one number");
            fields.insert(field);
            return Value{[](float x) { return GfVec3f(x); }, TfHash()(field), 1};
        }
        if (base == "constant")
            return _of(at, base, {{"value", 0.0f}}, [](In in, int i) { return in[0][i]; });
        if (base == "convert" || base == "dot")
            return _of(at, base, {{"in", 0.0f}}, [](In in, int i) { return in[0][i]; });
        if (base == "add")
            return _of(at, base, {{"in1", 0.0f}, {"in2", 0.0f}}, [](In in, int i) { return in[0][i] + in[1][i]; });
        if (base == "subtract")
            return _of(at, base, {{"in1", 0.0f}, {"in2", 0.0f}}, [](In in, int i) { return in[0][i] - in[1][i]; });
        if (base == "multiply")
            return _of(at, base, {{"in1", 0.0f}, {"in2", 1.0f}}, [](In in, int i) { return in[0][i] * in[1][i]; });
        if (base == "divide")
            return _of(at, base, {{"in1", 0.0f}, {"in2", 1.0f}}, [](In in, int i) { return in[0][i] / in[1][i]; });
        if (base == "power")
            return _of(at, base, {{"in1", 0.0f}, {"in2", 1.0f}},
                       [](In in, int i) { return std::pow(in[0][i], in[1][i]); });
        if (base == "min")
            return _of(at, base, {{"in1", 0.0f}, {"in2", 0.0f}},
                       [](In in, int i) { return std::min(in[0][i], in[1][i]); });
        if (base == "max")
            return _of(at, base, {{"in1", 0.0f}, {"in2", 0.0f}},
                       [](In in, int i) { return std::max(in[0][i], in[1][i]); });
        if (base == "sqrt")
            return _of(at, base, {{"in", 0.0f}}, [](In in, int i) { return std::sqrt(in[0][i]); });
        if (base == "invert")
            return _of(at, base, {{"in", 0.0f}, {"amount", 1.0f}}, [](In in, int i) { return in[1][i] - in[0][i]; });
        if (base == "clamp")
            return _of(at, base, {{"in", 0.0f}, {"low", 0.0f}, {"high", 1.0f}},
                       [](In in, int i) { return std::min(std::max(in[0][i], in[1][i]), in[2][i]); });
        if (base == "mix")
            return _of(at, base, {{"bg", 0.0f}, {"fg", 0.0f}, {"mix", 0.0f}},
                       [](In in, int i) { return in[0][i] + (in[1][i] - in[0][i]) * in[2][i]; });
        if (base == "remap")
            return _of(at, base,
                       {{"in", 0.0f}, {"inlow", 0.0f}, {"inhigh", 1.0f}, {"outlow", 0.0f}, {"outhigh", 1.0f}},
                       [](In in, int i) {
                           return in[3][i] + (in[0][i] - in[1][i]) / (in[2][i] - in[1][i]) * (in[4][i] - in[3][i]);
                       });
        if (base == "smoothstep")
            return _of(at, base, {{"in", 0.0f}, {"low", 0.0f}, {"high", 1.0f}}, [](In in, int i) {
                if (in[0][i] >= in[2][i])
                    return 1.0f;
                const float t = std::max((in[0][i] - in[1][i]) / (in[2][i] - in[1][i]), 0.0f);
                return t * t * (3.0f - 2.0f * t);
            });
        if (base == "combine3")
            return _of(at, base, {{"in1", 0.0f}, {"in2", 0.0f}, {"in3", 0.0f}},
                       [](In in, int i) { return in[size_t(i)][0]; });
        if (base == "blackbody")
            return _of(at, base, {{"temperature", 5000.0f}}, [](In in, int i) { return blackbody(in[0][0])[i]; });
        return _fail(name.empty() ? "a node that is not there" : "the node " + name);
    }

    HdMaterialNodeContainerSchema _nodes;
    std::map<TfToken, std::optional<Value>> _values;
};

// The colors of the light, the strongest of them 1. Black where there is none.
GfVec3f hueOf(HdUsdccNprVolumeMaterial const& material, float heat)
{
    const GfVec3f light = material.light(heat);
    const float most = strongest(light);
    return most > 0.0f ? each([&](int i) { return std::max(light[i], 0.0f) / most; }) : GfVec3f(0.0f);
}

// From which heat on the color of the light stays as it is.
float lastChange(HdUsdccNprVolumeMaterial const& material)
{
    constexpr int kSteps = 80;  // on each side of 1, four for each doubling
    const auto heatAt = [](int step) { return std::exp2(float(step) / 4.0f); };
    const GfVec3f last = hueOf(material, heatAt(kSteps));
    int step = kSteps;
    const auto isLast = [&](int at) {
        const GfVec3f hue = hueOf(material, heatAt(at));
        return strongest(each([&](int i) { return std::abs(hue[i] - last[i]); })) < 0.01f;
    };
    while (step > -kSteps && isLast(step - 1))
        --step;
    // The same everywhere, or never.
    return step == -kSteps || step == kSteps ? 1.0f : heatAt(step);
}

}  // namespace

HdUsdccNprVolumeMaterial HdUsdccNprReadVolumeMaterial(HdSceneIndexBaseRefPtr const& scene, SdfPath const& id)
{
    HdUsdccNprVolumeMaterial said;
    HdContainerDataSourceHandle const prim = scene && !id.IsEmpty() ? scene->GetPrim(id).dataSource : nullptr;
    HdMaterialSchema const material = prim ? HdMaterialSchema::GetFromParent(prim) : HdMaterialSchema(nullptr);
    HdMaterialNetworkSchema const network =
        material ? material.GetMaterialNetwork(_tokens->mtlx) : HdMaterialNetworkSchema(nullptr);
    HdMaterialConnectionSchema const terminal =
        network ? network.GetTerminals().Get(HdMaterialTerminalTokens->volume) : HdMaterialConnectionSchema(nullptr);
    HdTokenDataSourceHandle const path = terminal ? terminal.GetUpstreamNodePath() : nullptr;
    if (!path)
    {
        said.problem = "it has no volume in MaterialX";
        return said;
    }
    Reader reader(network);
    HdMaterialNodeSchema const volume = reader.node(path->GetTypedValue(0.0f));
    if (const std::string kind = Reader::kind(volume); kind != "ND_volume")
    {
        said.problem = "it uses the node " + kind;
        return said;
    }
    if (const TfToken vdf = Reader::before(volume, "vdf"); !vdf.IsEmpty())
    {
        const std::optional<Value> absorption = reader.medium(vdf, "absorption");
        const std::optional<Value> scattering = reader.medium(vdf, "scattering");
        if (absorption && scattering)
        {
            // With a density of 1.
            const GfVec3f away = absorption->at(1.0f), on = scattering->at(1.0f), all = away + on;
            said.dims = std::max((all[0] + all[1] + all[2]) / 3.0f, 0.0f);
            said.hasSmoke = said.dims > 0.0f;
            said.albedo = each([&](int i) { return std::clamp(on[i] / all[i], 0.0f, 1.0f); });
        }
    }
    reader.fields.clear();
    if (const TfToken edf = Reader::before(volume, "edf"); !edf.IsEmpty())
        if (const std::optional<Value> light = reader.light(edf))
        {
            if (reader.fields.size() == 1)
            {
                said.heat = TfToken(*reader.fields.begin());
                said.light = light->at;
                said.key = TfHash::Combine(light->key, said.dims);
            }
            else if (!reader.fields.empty())
                reader.problem = "light from more than one field";
        }
    if (!reader.problem.empty())
        said.problem = "it uses " + reader.problem;
    return said;
}

void HdUsdccNprTakeSmokeColors(HdUsdccNprVolumeMaterial const& material, usdcc_npr::VolumeLook* look)
{
    const size_t count = look->colors.size();
    for (size_t i = 0; i < count; ++i)
    {
        const float share = count > 1 ? float(i) / float(count - 1) : 0.5f;
        // From shadow to light, as far from each other as the tones of a look without a material.
        if (material.hasSmoke)
            look->colors[i] = material.albedo * (0.85f * std::pow(0.07f, 1.0f - share));
        // Nothing but fire: a darker one where it is thin.
        else if (!look->heatColors.empty())
            look->colors[i] = look->heatColors.front() * (0.3f + 0.6f * share);
    }
}

void HdUsdccNprTakeHeatColors(HdUsdccNprVolumeMaterial const& material, usdcc_npr::VolumeLook* look)
{
    const float hottest = look->hottest > 0.0 ? float(look->hottest) : lastChange(material);
    const size_t count = look->heatCuts.size();
    look->heatColors.assign(count, GfVec3f(0.0f));
    for (size_t i = 0; i < count; ++i)
    {
        // In the middle of what has this color. What the cuts are in is x / (1 + x) for x of light (see ToneMap), and
        // paint gets paler with more of it, as a film does: 1 - exp(-x).
        const float at = 0.5f * (look->heatCuts[i] + (i + 1 < count ? look->heatCuts[i + 1] : 1.0f));
        const float middle = std::clamp(at, 0.01f, 0.98f), light = middle / (1.0f - middle);
        // Little light is mostly that of a place that is not very hot, and seldom that of a thin one that is.
        GfVec3f hue = hueOf(material, middle * middle * hottest);
        if (hue == GfVec3f(0.0f))
            hue = hueOf(material, hottest);
        GfVec3f& color = look->heatColors[i];
        color = each([&](int k) { return 1.0f - std::exp(-light * hue[k]); });
        // A little light is added to what is behind it, and paint covers that. So it is not dark, only red.
        if (const float most = strongest(color); most > 0.0f && most < kDimmest)
            color *= kDimmest / most;
    }
}

PXR_NAMESPACE_CLOSE_SCOPE
