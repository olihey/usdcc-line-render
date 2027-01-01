#include "hydra/texture.h"

#include "core/halve.h"

#include <pxr/base/gf/half.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/imaging/hd/materialConnectionSchema.h>
#include <pxr/imaging/hd/materialNodeParameterSchema.h>
#include <pxr/imaging/hio/image.h>
#include <pxr/imaging/hio/types.h>
#include <pxr/usd/ar/resolver.h>
#include <pxr/usd/sdf/assetPath.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>

PXR_NAMESPACE_OPEN_SCOPE

std::vector<float> HdUsdccNprNumbers(VtValue const& value)
{
    if (value.IsHolding<GfVec2f>())
        return {value.UncheckedGet<GfVec2f>().data(), value.UncheckedGet<GfVec2f>().data() + 2};
    if (value.IsHolding<GfVec3f>())
        return {value.UncheckedGet<GfVec3f>().data(), value.UncheckedGet<GfVec3f>().data() + 3};
    if (value.IsHolding<GfVec4f>())
        return {value.UncheckedGet<GfVec4f>().data(), value.UncheckedGet<GfVec4f>().data() + 4};
    VtValue const number = VtValue::Cast<float>(value);
    return number.IsHolding<float>() ? std::vector<float>{number.UncheckedGet<float>()} : std::vector<float>();
}

std::string HdUsdccNprText(VtValue const& value)
{
    if (value.IsHolding<TfToken>())
        return value.UncheckedGet<TfToken>().GetString();
    return value.GetWithDefault<std::string>();
}

size_t HdUsdccNprCountOf(std::string const& type)
{
    return type == "float" ? 1 : type == "vector2" ? 2 : type == "color3" || type == "vector3" ? 3
         : type == "color4" || type == "vector4" ? 4 : 0;
}

namespace {

// A network may lead back to where it began.
constexpr int kMostNodes = 32;

using Sum = HdUsdccNprValue::Sum;
using Wrap = usdcc_npr::ClearMap::Wrap;

HdUsdccNprValue NumbersOf(std::vector<float> const& numbers)
{
    HdUsdccNprValue value;
    for (const float number : numbers)
        value.parts.push_back(Sum{0.0f, 0.0f, 0.0f, 0.0f, number});
    return value;
}

// Follows a network from one of its nodes on.
class Reader
{
public:
    Reader(HdMaterialNetworkSchema const& network, std::string* problem) : _network(network), _problem(problem) {}

    // What an input gets from the node it is connected to.
    std::optional<HdUsdccNprValue> connected(HdMaterialNodeSchema const& node, TfToken const& input)
    {
        TfToken output;
        HdMaterialNodeSchema const above = _above(node, input, &output);
        return above ? _output(above, output.GetString()) : _fail("a connection to nothing");
    }

private:
    // An affine map of the coordinates that a primvar has.
    struct Coordinates
    {
        TfToken name;
        GfMatrix3d transform{1.0};
        GfVec2f fallback{0.0f};  // for a mesh that has none with this name
    };

    std::nullopt_t _fail(std::string const& problem)
    {
        if (_problem->empty())
            *_problem = problem;
        return std::nullopt;
    }

    static bool _isConnected(HdMaterialNodeSchema const& node, TfToken const& input)
    {
        HdMaterialConnectionVectorContainerSchema const connections = node.GetInputConnections();
        HdMaterialConnectionVectorSchema const found =
            connections ? connections.Get(input) : HdMaterialConnectionVectorSchema(nullptr);
        return found && found.GetNumElements() > 0;
    }

    HdMaterialNodeSchema _above(HdMaterialNodeSchema const& node, TfToken const& input, TfToken* output) const
    {
        HdMaterialConnectionSchema const connection = node.GetInputConnections().Get(input).GetElement(0);
        HdTokenDataSourceHandle const path = connection.GetUpstreamNodePath();
        HdTokenDataSourceHandle const name = connection.GetUpstreamNodeOutputName();
        *output = name ? name->GetTypedValue(0.0f) : TfToken();
        return _network.GetNodes().Get(path ? path->GetTypedValue(0.0f) : TfToken());
    }

    static HdMaterialNodeParameterSchema _parameter(HdMaterialNodeSchema const& node, const char* name)
    {
        HdMaterialNodeParameterContainerSchema const parameters = node.GetParameters();
        return parameters ? parameters.Get(TfToken(name)) : HdMaterialNodeParameterSchema(nullptr);
    }

    static VtValue _get(HdMaterialNodeSchema const& node, const char* name)
    {
        HdMaterialNodeParameterSchema const parameter = _parameter(node, name);
        HdSampledDataSourceHandle const source = parameter ? parameter.GetValue() : nullptr;
        return source ? source->GetValue(0.0f) : VtValue();
    }

    // An input with a value of its own or from others.
    std::optional<HdUsdccNprValue> _input(HdMaterialNodeSchema const& node, const char* name,
                                          std::vector<float> const& fallback)
    {
        if (_isConnected(node, TfToken(name)))
            return connected(node, TfToken(name));
        std::vector<float> const numbers = HdUsdccNprNumbers(_get(node, name));
        return NumbersOf(numbers.empty() ? fallback : numbers);
    }

    // The same, if it has to be numbers.
    std::optional<std::vector<float>> _numbers(HdMaterialNodeSchema const& node, const char* name,
                                               std::vector<float> const& fallback)
    {
        std::optional<HdUsdccNprValue> const value = _input(node, name, fallback);
        if (!value)
            return std::nullopt;
        if (value->texture || value->parts.size() != fallback.size())
            return _fail(std::string("'") + name + "' that is no plain number");
        std::vector<float> numbers;
        for (Sum const& part : value->parts)
            numbers.push_back(part[4]);
        return numbers;
    }

    std::optional<HdUsdccNprValue> _output(HdMaterialNodeSchema const& node, std::string const& output)
    {
        HdTokenDataSourceHandle const identifier = node.GetNodeIdentifier();
        std::string name = identifier ? identifier->GetTypedValue(0.0f).GetString() : std::string();
        if (++_nodes > kMostNodes)
            return _fail("too many nodes");
        const std::string whole = name.empty() ? "a node without a kind" : name;
        if (TfStringStartsWith(name, "ND_"))
            name = name.substr(3);
        if (TfStringStartsWith(name, "UsdUVTexture"))
            return _usdTexture(node, output);
        std::vector<std::string> const words = TfStringTokenize(name, "_");
        std::string const kind = words.empty() ? "" : words[0];
        std::string type = words.size() > 1 ? words[1] : "";
        // Something with several numbers, and one for all of them.
        if (TfStringEndsWith(type, "FA"))
            type.resize(type.size() - 2);
        const size_t count = HdUsdccNprCountOf(type);
        const std::vector<float> zeros(count, 0.0f), ones(count, 1.0f);
        if (count > 0 && (kind == "image" || kind == "tiledimage"))
            return _image(node, kind == "tiledimage", type);
        if (count > 0 && kind == "constant")
            return _input(node, "value", zeros);
        if (count > 0 && kind == "dot")
            return _input(node, "in", zeros);
        if (count > 0 && kind == "invert")
        {
            std::optional<HdUsdccNprValue> value = _input(node, "in", zeros);
            std::optional<std::vector<float>> const amount = _numbers(node, "amount", ones);
            if (!value || !amount || value->parts.size() != count)
                return _fail(whole);
            for (size_t i = 0; i < count; ++i)
            {
                for (float& weight : value->parts[i])
                    weight = -weight;
                value->parts[i][4] += (*amount)[i];
            }
            return value;
        }
        if (count > 0 && kind == "multiply")
        {
            std::optional<HdUsdccNprValue> a = _input(node, "in1", zeros), b = _input(node, "in2", ones);
            if (!a || !b || (a->texture && b->texture))
                return _fail(whole + " of two textures");
            if (b->texture)
                std::swap(a, b);
            if (a->parts.size() != count || (b->parts.size() != count && b->parts.size() != 1))
                return _fail(whole);
            for (size_t i = 0; i < count; ++i)
                for (float& weight : a->parts[i])
                    weight *= b->parts[b->parts.size() == 1 ? 0 : i][4];
            return a;
        }
        if (count > 0 && kind == "extract")
        {
            std::optional<HdUsdccNprValue> value = _input(node, "in", zeros);
            VtValue const index = VtValue::Cast<int>(_get(node, "index"));
            const int at = index.IsHolding<int>() ? index.UncheckedGet<int>() : 0;
            if (!value || at < 0 || size_t(at) >= value->parts.size() || _isConnected(node, TfToken("index")))
                return _fail(whole);
            value->parts = {value->parts[size_t(at)]};
            return value;
        }
        if (count > 0 && (kind == "separate2" || kind == "separate3" || kind == "separate4"))
        {
            std::optional<HdUsdccNprValue> value = _input(node, "in", zeros);
            const std::string last = output.empty() ? "" : output.substr(output.size() - 1);
            const size_t at = std::min(std::string("rgba").find(last), std::string("xyzw").find(last));
            if (!value || last.empty() || at >= value->parts.size())
                return _fail(whole);
            value->parts = {value->parts[at]};
            return value;
        }
        if (const size_t to = kind == "convert" && words.size() > 2 ? HdUsdccNprCountOf(words[2]) : 0; count > 0 && to > 0)
        {
            std::optional<HdUsdccNprValue> value = _input(node, "in", zeros);
            if (!value || value->parts.empty())
                return _fail(whole);
            while (value->parts.size() < to)
                value->parts.push_back(count == 1 ? value->parts[0]
                                                  : Sum{0.0f, 0.0f, 0.0f, 0.0f, value->parts.size() == 3 ? 1.0f : 0.0f});
            value->parts.resize(to);
            return value;
        }
        return _fail(whole);
    }

    // The file of a texture, or nothing if it is none that can be read here.
    bool _file(HdMaterialNodeSchema const& node, HdUsdccNprTexture* texture)
    {
        SdfAssetPath const file = _get(node, "file").GetWithDefault<SdfAssetPath>();
        texture->path = file.GetResolvedPath().empty() ? file.GetAssetPath() : file.GetResolvedPath();
        if (texture->path.empty() || _isConnected(node, TfToken("file")))
            _fail("a texture without a file");
        else if (texture->path.find("<UDIM>") != std::string::npos)
            _fail("a texture in tiles (<UDIM>)");
        else
        {
            HdTokenDataSourceHandle const space = _parameter(node, "file").GetColorSpace();
            texture->colorSpace = space ? space->GetTypedValue(0.0f).GetString() : std::string();
            return true;
        }
        return false;
    }

    std::optional<HdUsdccNprValue> _usdTexture(HdMaterialNodeSchema const& node, std::string const& output)
    {
        HdUsdccNprTexture texture;
        if (!_file(node, &texture))
            return std::nullopt;
        if (std::string const space = HdUsdccNprText(_get(node, "sourceColorSpace")); !space.empty() && space != "auto")
            texture.colorSpace = space;
        const char* const wraps[2] = {"wrapS", "wrapT"};
        for (int i = 0; i < 2; ++i)
        {
            std::string const wrap = HdUsdccNprText(_get(node, wraps[i]));
            // Without one it is what the file says, and few do.
            texture.layout.wrap[i] = wrap == "repeat" || wrap == "periodic" ? Wrap::kRepeat
                                     : wrap == "mirror"                     ? Wrap::kMirror
                                     : wrap == "clamp"                      ? Wrap::kClamp
                                                                            : Wrap::kOutside;
        }
        std::optional<Coordinates> const coordinates = _coordinates(node, "st", false);
        std::optional<std::vector<float>> const scale = _numbers(node, "scale", {1.0f, 1.0f, 1.0f, 1.0f});
        std::optional<std::vector<float>> const bias = _numbers(node, "bias", {0.0f, 0.0f, 0.0f, 0.0f});
        if (!coordinates || !scale || !bias)
            return std::nullopt;
        texture.coordinates = coordinates->name;
        texture.fallback = coordinates->fallback;
        texture.layout.transform = coordinates->transform;
        const std::string all = "rgba", wanted = output == "rgb" || output == "rgba" ? output : output.substr(0, 1);
        HdUsdccNprValue value;
        for (const char channel : wanted)
        {
            const size_t at = all.find(channel);
            if (at == std::string::npos)
                return _fail("an output of a texture that it does not have");
            Sum sum{};
            sum[at] = (*scale)[at];
            sum[4] = (*bias)[at];
            value.parts.push_back(sum);
        }
        if (value.parts.empty())
            return _fail("an output of a texture that it does not have");
        value.texture = texture;
        return value;
    }

    std::optional<HdUsdccNprValue> _image(HdMaterialNodeSchema const& node, bool isTiled, std::string const& type)
    {
        HdUsdccNprTexture texture;
        if (!_file(node, &texture))
            return std::nullopt;
        if (!HdUsdccNprText(_get(node, "layer")).empty() || !HdUsdccNprText(_get(node, "framerange")).empty())
            return _fail("a texture with layers or frames");
        // Only colors are in a color space.
        texture.isColor = type == "color3" || type == "color4";
        const char* const modes[2] = {"uaddressmode", "vaddressmode"};
        for (int i = 0; i < 2 && !isTiled; ++i)
        {
            std::string const mode = HdUsdccNprText(_get(node, modes[i]));
            texture.layout.wrap[i] = mode == "constant" ? Wrap::kOutside
                                     : mode == "clamp"  ? Wrap::kClamp
                                     : mode == "mirror" ? Wrap::kMirror
                                                        : Wrap::kRepeat;
        }
        const size_t count = HdUsdccNprCountOf(type);
        std::optional<Coordinates> coordinates = _coordinates(node, "texcoord", true);
        std::optional<std::vector<float>> const outside = _numbers(node, "default", std::vector<float>(count, 0.0f));
        if (!coordinates || !outside)
            return std::nullopt;
        std::copy(outside->begin(), outside->end(), texture.outside.begin());
        if (isTiled)
        {
            std::optional<std::vector<float>> const tiling = _numbers(node, "uvtiling", {1.0f, 1.0f});
            std::optional<std::vector<float>> const offset = _numbers(node, "uvoffset", {0.0f, 0.0f});
            std::optional<std::vector<float>> const image = _numbers(node, "realworldimagesize", {1.0f, 1.0f});
            std::optional<std::vector<float>> const tile = _numbers(node, "realworldtilesize", {1.0f, 1.0f});
            if (!tiling || !offset || !image || !tile)
                return std::nullopt;
            GfMatrix3d tiled(1.0);
            for (int i = 0; i < 2; ++i)
            {
                const double size = double((*tile)[size_t(i)]) / double((*image)[size_t(i)]);
                tiled[i][i] = double((*tiling)[size_t(i)]) * size;
                tiled[2][i] = -double((*offset)[size_t(i)]) * size;
            }
            coordinates->transform *= tiled;
        }
        texture.coordinates = coordinates->name;
        texture.fallback = coordinates->fallback;
        texture.layout.transform = coordinates->transform;
        HdUsdccNprValue value;
        for (size_t i = 0; i < count; ++i)
        {
            value.parts.push_back(Sum{});
            value.parts.back()[i] = 1.0f;
        }
        value.texture = texture;
        return value;
    }

    // Where a texture has its coordinates from. Those of MaterialX have a default.
    std::optional<Coordinates> _coordinates(HdMaterialNodeSchema const& node, const char* input, bool hasDefault)
    {
        if (++_nodes > kMostNodes)
            return _fail("too many nodes");
        if (!_isConnected(node, TfToken(input)))
        {
            if (!hasDefault || !_get(node, input).IsEmpty())
                return _fail("a texture without coordinates");
            return Coordinates{TfToken("st")};
        }
        TfToken output;
        HdMaterialNodeSchema const above = _above(node, TfToken(input), &output);
        HdTokenDataSourceHandle const identifier = above ? above.GetNodeIdentifier() : nullptr;
        std::string const whole = identifier ? identifier->GetTypedValue(0.0f).GetString() : std::string();
        std::string const name = TfStringStartsWith(whole, "ND_") ? whole.substr(3) : whole;
        const bool isReader = name == "UsdPrimvarReader_float2" || name == "UsdPrimvarReader_vector2";
        if (isReader || name == "geompropvalue_vector2")
        {
            const char* const by = isReader ? "varname" : "geomprop";
            std::string const primvar = HdUsdccNprText(_get(above, by));
            if (primvar.empty() || _isConnected(above, TfToken(by)))
                return _fail(whole + " without a name");
            Coordinates found{TfToken(primvar)};
            if (std::vector<float> const fallback = HdUsdccNprNumbers(_get(above, isReader ? "fallback" : "default"));
                fallback.size() == 2)
                found.fallback = GfVec2f(fallback[0], fallback[1]);
            return found;
        }
        if (name == "texcoord_vector2")
        {
            VtValue const index = VtValue::Cast<int>(_get(above, "index"));
            if (index.IsHolding<int>() && index.UncheckedGet<int>() != 0)
                return _fail(whole + " of another set than the first");
            return Coordinates{TfToken("st")};
        }
        const bool isUsd = TfStringStartsWith(name, "UsdTransform2d");
        if (!isUsd && name != "place2d_vector2")
            return _fail(whole.empty() ? "a connection to nothing" : whole);
        std::optional<Coordinates> result = _coordinates(above, isUsd ? "in" : "texcoord", !isUsd);
        std::optional<std::vector<float>> const scale = _numbers(above, "scale", {1.0f, 1.0f});
        std::optional<std::vector<float>> const angle = _numbers(above, isUsd ? "rotation" : "rotate", {0.0f});
        std::optional<std::vector<float>> const offset =
            _numbers(above, isUsd ? "translation" : "offset", {0.0f, 0.0f});
        std::optional<std::vector<float>> const pivot = _numbers(above, "pivot", {0.0f, 0.0f});
        if (!result || !scale || !angle || !offset || !pivot)
            return std::nullopt;
        const double radians = double((*angle)[0]) * M_PI / 180.0, s = std::sin(radians), c = std::cos(radians);
        const auto shift = [](std::vector<float> const& by, double times) {
            return GfMatrix3d(1, 0, 0, 0, 1, 0, double(by[0]) * times, double(by[1]) * times, 1);
        };
        // As rows: one that turns by an angle takes (1, 0) to (cos, sin).
        if (isUsd)
        {
            result->transform *= GfMatrix3d((*scale)[0], 0, 0, 0, (*scale)[1], 0, 0, 0, 1) *
                                 GfMatrix3d(c, s, 0, -s, c, 0, 0, 0, 1) * shift(*offset, 1.0);
            return result;
        }
        const GfMatrix3d shrink(1.0 / double((*scale)[0]), 0, 0, 0, 1.0 / double((*scale)[1]), 0, 0, 0, 1);
        const GfMatrix3d turn(c, -s, 0, s, c, 0, 0, 0, 1), away = shift(*offset, -1.0);
        VtValue const order = VtValue::Cast<int>(_get(above, "operationorder"));
        const bool isOffsetFirst = order.IsHolding<int>() && order.UncheckedGet<int>() != 0;
        result->transform *= shift(*pivot, -1.0) * (isOffsetFirst ? away * turn * shrink : shrink * turn * away) *
                             shift(*pivot, 1.0);
        return result;
    }

    HdMaterialNetworkSchema _network;
    std::string* _problem;
    int _nodes = 0;
};

float FromSrgb(float value)
{
    return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

// One number for each pixel of an image, from below.
struct Picture
{
    int width = 0, height = 0;
    std::vector<float> values;
};

// An image as it is in its file, from below.
struct Pixels
{
    int width = 0, height = 0;
    size_t channels = 0;
    HioType type = HioTypeUnsignedByte;
    bool isSrgb = false;
    std::vector<unsigned char> data;
};

// Whatever type an image has, as a number, and one of its colors by a table if there are few different ones.
template <class T, class Convert>
void Weigh(std::vector<unsigned char> const& pixels, size_t channels, Sum const& sum, bool isSrgb,
           Convert const& convert, std::vector<float>* values)
{
    T const* const data = reinterpret_cast<T const*>(pixels.data());
    // Which of its channels stand for red, green, blue and alpha. One that it has not is 1.
    std::array<size_t, 4> const from = channels == 1   ? std::array<size_t, 4>{0, 0, 0, 4}
                                       : channels == 2 ? std::array<size_t, 4>{0, 0, 0, 1}
                                       : channels == 3 ? std::array<size_t, 4>{0, 1, 2, 4}
                                                       : std::array<size_t, 4>{0, 1, 2, 3};
    float constant = sum[4];
    std::vector<std::pair<size_t, float>> used[2];  // colors, and what is none
    for (size_t i = 0; i < 4; ++i)
        if (sum[i] != 0.0f && from[i] == 4)
            constant += sum[i];
        else if (sum[i] != 0.0f)
            used[isSrgb && i < 3 ? 0 : 1].push_back({from[i], sum[i]});
    for (size_t i = 0; i < values->size(); ++i)
    {
        T const* const pixel = data + i * channels;
        float value = constant;
        for (auto const& [channel, weight] : used[0])
            value += weight * FromSrgb(convert(pixel[channel]));
        for (auto const& [channel, weight] : used[1])
            value += weight * convert(pixel[channel]);
        (*values)[i] = std::clamp(value, 0.0f, 1.0f);
    }
}

// `without` says in a warning what comes of it if an image can't be read. With `most` some of
// its pixels are left out, evenly, if it has more than that along a side. Where they were is lost then.
std::optional<Pixels> ReadPixels(HdUsdccNprTexture const& texture, const char* without, int most = 0)
{
    const bool isSaidSrgb = texture.colorSpace == "sRGB" || texture.colorSpace == "srgb_texture" ||
                            texture.colorSpace == "srgb_rec709_scene";
    const bool isUnsaid = texture.colorSpace.empty() || texture.colorSpace == "auto";
    HioImageSharedPtr const image =
        HioImage::OpenForReading(texture.path, 0, 0,
                                 isSaidSrgb ? HioImage::SRGB : isUnsaid ? HioImage::Auto : HioImage::Raw, true);
    const auto fail = [&]() -> std::optional<Pixels> {
        TF_WARN("usdcc NPR: cannot read the texture @%s@. %s", texture.path.c_str(), without);
        return std::nullopt;
    };
    if (!image || image->GetWidth() <= 0 || image->GetHeight() <= 0)
        return fail();
    const HioFormat format = image->GetFormat();
    const HioType type = HioGetHioType(format);
    const int channels = HioGetComponentCount(format);
    const bool isKnown = type == HioTypeUnsignedByte || type == HioTypeUnsignedByteSRGB ||
                         type == HioTypeUnsignedShort || type == HioTypeHalfFloat || type == HioTypeFloat;
    if (channels < 1 || channels > 4 || HioIsCompressed(format) || !isKnown)
        return fail();
    Pixels picture;
    picture.width = image->GetWidth();
    picture.height = image->GetHeight();
    const size_t count = size_t(picture.width) * size_t(picture.height);
    std::vector<unsigned char>& pixels = picture.data;
    pixels.resize(count * size_t(image->GetBytesPerPixel()));
    HioImage::StorageSpec storage;
    storage.width = picture.width;
    storage.height = picture.height;
    storage.depth = 1;
    storage.format = format;
    storage.flipped = true;
    storage.data = pixels.data();
    if (!image->Read(storage))
        return fail();
    if (most > 0 && std::max(picture.width, picture.height) > most)
    {
        const size_t size = size_t(image->GetBytesPerPixel()), wide = size_t(picture.width);
        const int across = (picture.width - 1) / most + 1, up = (picture.height - 1) / most + 1;
        size_t kept = 0;
        for (int y = up / 2; y < picture.height; y += up)
            for (int x = across / 2; x < picture.width; x += across)
                std::memmove(&pixels[size * kept++], &pixels[size * (size_t(y) * wide + size_t(x))], size);
        picture.width = int(kept);
        picture.height = 1;
    }
    picture.channels = size_t(channels);
    picture.type = type;
    picture.isSrgb = texture.isColor && image->IsColorSpaceSRGB();
    return picture;
}

// One sum for each of its pixels.
Picture PictureOf(Pixels const& pixels, Sum const& sum)
{
    Picture picture{pixels.width, pixels.height, std::vector<float>(size_t(pixels.width) * size_t(pixels.height))};
    const auto weigh = [&](auto sample, auto const& convert) {
        Weigh<decltype(sample)>(pixels.data, pixels.channels, sum, pixels.isSrgb, convert, &picture.values);
    };
    switch (pixels.type)
    {
    case HioTypeUnsignedByte:
    case HioTypeUnsignedByteSRGB:
        weigh(uint8_t(), [](uint8_t v) { return float(v) / 255.0f; });
        break;
    case HioTypeUnsignedShort:
        weigh(uint16_t(), [](uint16_t v) { return float(v) / 65535.0f; });
        break;
    case HioTypeHalfFloat:
        weigh(GfHalf(), [](GfHalf v) { return float(v); });
        break;
    default:
        weigh(float(), [](float v) { return v; });
        break;
    }
    return picture;
}

std::optional<Picture> ReadPicture(HdUsdccNprChannel const& channel, const char* without, int most = 0)
{
    std::optional<Pixels> const pixels = ReadPixels(channel.texture, without, most);
    return pixels ? std::optional<Picture>(PictureOf(*pixels, channel.sum)) : std::nullopt;
}

// The value of a sum beyond the borders of a texture.
float OutsideOf(HdUsdccNprTexture const& texture, Sum const& sum)
{
    float value = sum[4];
    for (size_t k = 0; k < 4; ++k)
        value += sum[k] * texture.outside[k];
    return std::clamp(value, 0.0f, 1.0f);
}

// A picture with another size, between its pixels where it needs to be.
void Resize(Picture* picture, int width, int height)
{
    if (picture->width == width && picture->height == height)
        return;
    Picture result{width, height, std::vector<float>(size_t(width) * size_t(height))};
    const auto at = [&](int x, int y) {
        return picture->values[size_t(std::clamp(y, 0, picture->height - 1)) * size_t(picture->width) +
                               size_t(std::clamp(x, 0, picture->width - 1))];
    };
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
        {
            const float u = (float(x) + 0.5f) * float(picture->width) / float(width) - 0.5f;
            const float v = (float(y) + 0.5f) * float(picture->height) / float(height) - 0.5f;
            const int left = int(std::floor(u)), low = int(std::floor(v));
            const float s = u - float(left), t = v - float(low);
            result.values[size_t(y) * size_t(width) + size_t(x)] =
                (at(left, low) * (1.0f - s) + at(left + 1, low) * s) * (1.0f - t) +
                (at(left, low + 1) * (1.0f - s) + at(left + 1, low + 1) * s) * t;
        }
    *picture = std::move(result);
}

// Different for any two that differ, and for an image that has changed.
std::string KeyOf(HdUsdccNprChannel const& channel)
{
    std::string key;
    const auto add = [&key](double number) { key += TfStringPrintf(" %.9g", number); };
    HdUsdccNprTexture const& texture = channel.texture;
    const ArTimestamp time =
        ArGetResolver().GetModificationTimestamp(texture.path, ArResolvedPath(texture.path));
    key += texture.path + "|" + texture.colorSpace + (texture.isColor ? "|color" : "|");
    add(time.IsValid() ? time.GetTime() : 0.0);
    for (int i = 0; i < 2; ++i)
        add(double(texture.layout.wrap[i]));
    for (int i = 0; i < 9; ++i)
        add(texture.layout.transform[i / 3][i % 3]);
    for (const float number : texture.outside)
        add(double(number));
    for (const float number : channel.sum)
        add(double(number));
    return key;
}

}  // namespace

bool HdUsdccNprTexture::liesAs(HdUsdccNprTexture const& other) const
{
    return coordinates == other.coordinates && fallback == other.fallback && layout.wrap[0] == other.layout.wrap[0] &&
           layout.wrap[1] == other.layout.wrap[1] && layout.transform == other.layout.transform;
}

std::optional<HdUsdccNprValue> HdUsdccNprFollow(HdMaterialNetworkSchema const& network,
                                                HdMaterialNodeSchema const& node, TfToken const& input,
                                                std::string* problem)
{
    return Reader(network, problem).connected(node, input);
}

std::string HdUsdccNprClearTexture::Key() const
{
    std::string key;
    const auto add = [&key](double number) { key += TfStringPrintf(" %.9g", number); };
    for (HdUsdccNprChannel const& channel : channels)
        key += KeyOf(channel);
    for (const float corner : ofCorners)
        add(double(corner));
    if (cut)
        add(double(cut->at));
    key += hasHoles ? "" : " glass";
    return key;
}

std::shared_ptr<const usdcc_npr::ClearMap> HdUsdccNprClearTexture::Load() const
{
    const auto between = [this](std::array<float, kMostChannels> const& at) {
        double sum = 0.0;
        for (size_t corner = 0; corner < ofCorners.size(); ++corner)
        {
            double weight = 1.0;
            for (size_t i = 0; i < channels.size(); ++i)
                weight *= corner >> i & 1 ? double(at[i]) : 1.0 - double(at[i]);
            sum += weight * double(ofCorners[corner]);
        }
        return float(sum);
    };
    std::vector<Picture> pictures;
    int width = 1, height = 1;
    std::array<float, kMostChannels> outside{};
    for (size_t i = 0; i < channels.size() && i < outside.size(); ++i)
    {
        std::optional<Picture> picture = ReadPicture(channels[i], "What has it hides the lines behind it");
        if (!picture)
            return nullptr;
        width = std::max(width, picture->width);
        height = std::max(height, picture->height);
        pictures.push_back(std::move(*picture));
        outside[i] = OutsideOf(channels[i].texture, channels[i].sum);
    }
    for (Picture& picture : pictures)
        Resize(&picture, width, height);
    std::vector<float> values(size_t(width) * size_t(height));
    std::array<float, kMostChannels> at{};
    for (size_t i = 0; i < values.size(); ++i)
    {
        for (size_t k = 0; k < pictures.size(); ++k)
            at[k] = pictures[k].values[i];
        values[i] = between(at);
    }
    usdcc_npr::ClearMap::Layout layout = channels[0].texture.layout;
    layout.outside = double(between(outside));
    const std::optional<usdcc_npr::ClearMap::Cut> by =
        cut ? cut : hasHoles ? usdcc_npr::ClearMap::findCut(width, height, values) : std::nullopt;
    return std::make_shared<const usdcc_npr::ClearMap>(width, height, std::move(values), layout, by);
}

bool HdUsdccNprColorTexture::hasTexture() const
{
    return std::any_of(terms.begin(), terms.end(), [](Term const& term) { return !term.factors.empty(); });
}

GfVec3f HdUsdccNprColorTexture::Color() const
{
    GfVec3f sum(0.0f);
    for (Term const& term : terms)
        sum += term.weight;
    return GfVec3f(std::clamp(sum[0], 0.0f, 1.0f), std::clamp(sum[1], 0.0f, 1.0f), std::clamp(sum[2], 0.0f, 1.0f));
}

namespace {

std::string KeyOf(HdUsdccNprColorTexture::Factor const& factor)
{
    std::string key;
    for (HdUsdccNprValue::Sum const& sum : factor.sums)
        key += KeyOf(HdUsdccNprChannel{factor.texture, sum});
    return key + (factor.presence ? "of " + KeyOf(*factor.presence) : std::string());
}

const char* const kCountsAsWhite = "It counts as white for marks on surfaces";

// The mean color of what is there, or nothing if an image can't be read.
std::optional<GfVec3d> MeanOf(HdUsdccNprColorTexture::Factor const& factor)
{
    // More pixels say no more of a mean.
    constexpr int kMostPixels = 512;
    std::optional<Pixels> const pixels = ReadPixels(factor.texture, kCountsAsWhite, kMostPixels);
    std::optional<Picture> const there =
        pixels && factor.presence ? ReadPicture(*factor.presence, kCountsAsWhite, kMostPixels) : std::nullopt;
    if (!pixels || (factor.presence && !there))
        return std::nullopt;
    GfVec3d mean;
    for (int c = 0; c < 3; ++c)
    {
        if (c > 0 && factor.sums[size_t(c)] == factor.sums[size_t(c - 1)])
        {
            mean[c] = mean[c - 1];
            continue;
        }
        Picture const colors = PictureOf(*pixels, factor.sums[size_t(c)]);
        double all = 0.0, seen = 0.0, plain = 0.0;
        for (size_t i = 0; i < colors.values.size(); ++i)
        {
            const double part = there ? double(there->values[i]) : 1.0;
            all += part;
            seen += part * double(colors.values[i]);
            plain += double(colors.values[i]);
        }
        mean[c] = all > 0.0 ? seen / all : plain / double(colors.values.size());
    }
    return mean;
}

}  // namespace

std::string HdUsdccNprColorTexture::Key() const
{
    std::string key;
    for (Term const& term : terms)
    {
        key += TfStringPrintf("+ %.9g %.9g %.9g", double(term.weight[0]), double(term.weight[1]), double(term.weight[2]));
        for (Factor const& factor : term.factors)
            key += "* " + KeyOf(factor);
    }
    return key;
}

std::optional<GfVec3f> HdUsdccNprColorTexture::LoadMean() const
{
    std::map<std::string, GfVec3d> means;
    GfVec3d sum(0.0);
    for (Term const& term : terms)
    {
        GfVec3d product(term.weight);
        for (Factor const& factor : term.factors)
        {
            std::string const key = KeyOf(factor);
            auto known = means.find(key);
            if (known == means.end())
            {
                std::optional<GfVec3d> const mean = MeanOf(factor);
                if (!mean)
                    return std::nullopt;
                known = means.emplace(key, *mean).first;
            }
            product = GfCompMult(product, known->second);
        }
        sum += product;
    }
    return GfVec3f(float(std::clamp(sum[0], 0.0, 1.0)), float(std::clamp(sum[1], 0.0, 1.0)),
                   float(std::clamp(sum[2], 0.0, 1.0)));
}

HdUsdccNprTexture const* HdUsdccNprColorTexture::Place() const
{
    HdUsdccNprTexture const* place = nullptr;
    for (Term const& term : terms)
        for (Factor const& factor : term.factors)
        {
            if (place && !place->liesAs(factor.texture))
                return nullptr;
            place = place ? place : &factor.texture;
        }
    return place;
}

namespace {

// The color of a factor from place to place.
struct Colors
{
    int width = 0, height = 0;
    std::vector<GfVec3f> values;
    GfVec3f outside{0.0f};
};

// A picture with no more pixels than that along a side.
void Shrink(Picture* picture, int most)
{
    while (std::max(picture->width, picture->height) > most)
    {
        const int width = (picture->width + 1) / 2, height = (picture->height + 1) / 2;
        picture->values = usdcc_npr::halve<double>(picture->values, picture->width, picture->height, width, height);
        picture->width = width;
        picture->height = height;
    }
}

// Nothing if an image can't be read.
std::optional<Colors> ColorsOf(HdUsdccNprColorTexture::Factor const& factor)
{
    // A brush is many pixels wide, so more would hardly be seen.
    constexpr int kMostPixels = 1024;
    std::optional<Pixels> const pixels = ReadPixels(factor.texture, kCountsAsWhite);
    std::optional<Picture> there = pixels && factor.presence ? ReadPicture(*factor.presence, kCountsAsWhite) : std::nullopt;
    if (!pixels || (factor.presence && !there))
        return std::nullopt;
    Colors colors;
    for (size_t c = 0; c < 3; ++c)
    {
        colors.outside[c] = OutsideOf(factor.texture, factor.sums[c]);
        if (c > 0 && factor.sums[c] == factor.sums[c - 1])
        {
            for (GfVec3f& value : colors.values)
                value[c] = value[c - 1];
            continue;
        }
        Picture picture = PictureOf(*pixels, factor.sums[c]);
        if (there)
            for (size_t i = 0; i < picture.values.size(); ++i)
                picture.values[i] *= there->values[i];
        Shrink(&picture, kMostPixels);
        colors.width = picture.width;
        colors.height = picture.height;
        colors.values.resize(picture.values.size(), GfVec3f(0.0f));
        for (size_t i = 0; i < colors.values.size(); ++i)
            colors.values[i][c] = picture.values[i];
    }
    if (!there)
        return colors;
    // What is not there has the mean color of what is, so that a wide brush mixes nothing else into that.
    Shrink(&*there, kMostPixels);
    GfVec3d seen(0.0);
    double all = 0.0;
    for (size_t i = 0; i < colors.values.size(); ++i)
    {
        seen += GfVec3d(colors.values[i]);
        all += double(there->values[i]);
    }
    const GfVec3f mean = all > 0.0 ? GfVec3f(seen / all) : GfVec3f(1.0f);
    for (size_t i = 0; i < colors.values.size(); ++i)
        colors.values[i] += mean * (1.0f - there->values[i]);
    return colors;
}

}  // namespace

std::shared_ptr<const usdcc_npr::ColorMap> HdUsdccNprColorTexture::LoadMap() const
{
    HdUsdccNprTexture const* const place = Place();
    if (!place)
        return nullptr;
    std::map<std::string, Colors> known;
    int width = 1, height = 1;
    for (Term const& term : terms)
        for (Factor const& factor : term.factors)
        {
            const auto [found, isNew] = known.emplace(KeyOf(factor), Colors());
            if (!isNew)
                continue;
            std::optional<Colors> colors = ColorsOf(factor);
            if (!colors)
                return nullptr;
            width = std::max(width, colors->width);
            height = std::max(height, colors->height);
            found->second = std::move(*colors);
        }
    std::vector<GfVec3f> sum(size_t(width) * size_t(height), GfVec3f(0.0f));
    GfVec3f outside(0.0f);
    for (Term const& term : terms)
    {
        std::vector<GfVec3f> product(sum.size(), term.weight);
        GfVec3f beyond = term.weight;
        for (Factor const& factor : term.factors)
        {
            Colors const& colors = known[KeyOf(factor)];
            beyond = GfCompMult(beyond, colors.outside);
            // They need not have the same size. The values of each are as large as those of the picture, or larger.
            for (int y = 0; y < height; ++y)
                for (int x = 0; x < width; ++x)
                {
                    const size_t fromX = size_t(x) * size_t(colors.width) / size_t(width);
                    const size_t fromY = size_t(y) * size_t(colors.height) / size_t(height);
                    GfVec3f& value = product[size_t(y) * size_t(width) + size_t(x)];
                    value = GfCompMult(value, colors.values[fromY * size_t(colors.width) + fromX]);
                }
        }
        for (size_t i = 0; i < sum.size(); ++i)
            sum[i] += product[i];
        outside += beyond;
    }
    const auto clamped = [](GfVec3f const& color) {
        return GfVec3f(std::clamp(color[0], 0.0f, 1.0f), std::clamp(color[1], 0.0f, 1.0f), std::clamp(color[2], 0.0f, 1.0f));
    };
    for (GfVec3f& value : sum)
        value = clamped(value);
    return std::make_shared<const usdcc_npr::ColorMap>(width, height, std::move(sum), place->layout, clamped(outside));
}

PXR_NAMESPACE_CLOSE_SCOPE
