// Where an input of a shader has its value from: a number, or a texture with a few simple nodes between the two.
#pragma once

#include "core/clearMap.h"
#include "core/colorMap.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/tf/token.h>
#include <pxr/base/vt/value.h>
#include <pxr/imaging/hd/materialNetworkSchema.h>
#include <pxr/imaging/hd/materialNodeSchema.h>

#include <array>
#include <optional>
#include <string>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

// An image and how it lies on a surface.
struct HdUsdccNprTexture
{
    std::string path;        // as it is resolved
    std::string colorSpace;  // what the material says of it, which may be nothing
    usdcc_npr::ClearMap::Layout layout;
    std::array<float, 4> outside{0.0f, 0.0f, 0.0f, 0.0f};  // the color beyond its borders
    TfToken coordinates;     // the name of the primvar with them
    GfVec2f fallback{0.0f};  // what a mesh without that primvar has in its place, everywhere
    bool isColor = true;     // whether its red, green and blue are one, which may be in sRGB

    // Whether another one may be looked up together with this one.
    bool liesAs(HdUsdccNprTexture const& other) const;
};

// Up to four numbers. With a texture each of them is a sum: so much of its red, green, blue and alpha, and a number.
struct HdUsdccNprValue
{
    using Sum = std::array<float, 5>;
    std::vector<Sum> parts;
    std::optional<HdUsdccNprTexture> texture;
};

// The value of an input that is connected, or nothing if it can't be told. `problem` then says why.
std::optional<HdUsdccNprValue> HdUsdccNprFollow(HdMaterialNetworkSchema const& network,
                                                HdMaterialNodeSchema const& node, TfToken const& input,
                                                std::string* problem);

// The numbers of a parameter: of one, or of a vector or color with two to four. None for anything else.
std::vector<float> HdUsdccNprNumbers(VtValue const& value);
// The text of one, which may come as a token.
std::string HdUsdccNprText(VtValue const& value);
// How many numbers one of the types in the names of MaterialX's nodes has, or 0 for another one.
size_t HdUsdccNprCountOf(std::string const& type);

// A texture of which one sum counts.
struct HdUsdccNprChannel
{
    HdUsdccNprTexture texture;
    HdUsdccNprValue::Sum sum{};
};

// How much shows through a surface, by channels between 0 and 1. `ofCorners` has it for each way of setting all of them
// to 0 or 1, the first channel in the lowest bit, and between these it changes evenly.
struct HdUsdccNprClearTexture
{
    static constexpr size_t kMostChannels = 8;

    std::vector<HdUsdccNprChannel> channels;
    std::vector<float> ofCorners;
    std::optional<usdcc_npr::ClearMap::Cut> cut;  // if the material says so
    // Whether the surface is not there at all somewhere, and not only as clear as glass. Only then it may be a
    // cut-out, whose lines end where it does.
    bool hasHoles = true;

    // Different for any two that differ, and for an image that has changed.
    std::string Key() const;
    // Null, with a warning, if an image can't be read.
    std::shared_ptr<const usdcc_npr::ClearMap> Load() const;
};

// A sum of products of colors between 0 and 1, which is the linear color of a surface.
struct HdUsdccNprColorTexture
{
    struct Factor
    {
        HdUsdccNprTexture texture;
        std::array<HdUsdccNprValue::Sum, 3> sums{};  // for red, green and blue
        // How much of the surface is there. What is not is not seen, whatever color it has.
        std::optional<HdUsdccNprChannel> presence;
    };
    struct Term
    {
        GfVec3f weight = GfVec3f(1.0f);
        std::vector<Factor> factors;
    };

    std::vector<Term> terms;

    bool hasTexture() const;
    // Without a texture.
    GfVec3f Color() const;
    // Different for any two that differ, and for an image that has changed.
    std::string Key() const;
    // One color for all of the surface. Each texture counts with its mean, so the mean of a product is taken for the
    // product of the means. Nothing, with a warning, if an image can't be read.
    std::optional<GfVec3f> LoadMean() const;
    // The texture whose place on a surface is that of all others, or null if there is none or they lie differently.
    HdUsdccNprTexture const* Place() const;
    // The color from place to place, if there is such a texture. Null, with a warning, if an image can't be read.
    std::shared_ptr<const usdcc_npr::ColorMap> LoadMap() const;
};

PXR_NAMESPACE_CLOSE_SCOPE
