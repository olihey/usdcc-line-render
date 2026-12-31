#include "core/pixelPalette.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Pixels that are looked at for the colors of a picture. More make no difference to be seen.
constexpr size_t kSamples = 1 << 16;

// Of so many pixels one counts as a part of an outline too. In pictures it is about as many.
constexpr size_t kOutlined = 8;

// How much of a color is left in the darkest outline, as in pixel_dither of styleKernels.metal.
constexpr float kOutlineShade = 0.22f;

GfVec3f fromHex(uint32_t rgb)
{
    return GfVec3f(float((rgb >> 16) & 255), float((rgb >> 8) & 255), float(rgb & 255)) / 255.0f;
}

template <size_t N>
std::vector<GfVec3f> fromHex(const uint32_t (&colors)[N])
{
    std::vector<GfVec3f> all;
    for (const uint32_t rgb : colors)
        all.push_back(fromHex(rgb));
    return all;
}

constexpr uint32_t kGameBoy[] = {0x0f380f, 0x306230, 0x8bac0f, 0x9bbc0f};
constexpr uint32_t kPico8[] = {0x000000, 0x1d2b53, 0x7e2553, 0x008751, 0xab5236, 0x5f574f, 0xc2c3c7, 0xfff1e8,
                               0xff004d, 0xffa300, 0xffec27, 0x00e436, 0x29adff, 0x83769c, 0xff77a8, 0xffccaa};
constexpr uint32_t kCommodore64[] = {0x000000, 0xffffff, 0x68372b, 0x70a4b2, 0x6f3d86, 0x588d43, 0x352879, 0xb8c76f,
                                     0x6f4f25, 0x433900, 0x9a6759, 0x444444, 0x6c6c6c, 0x9ad284, 0x6c5eb5, 0x959595};

// linearToDisplay() of styleKernels.metal.
float toDisplay(float linear)
{
    const float x = std::max(linear, 0.0f);
    const float mapped = std::clamp((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f), 0.0f, 1.0f);
    return std::pow(mapped, 1.0f / 2.2f);
}

// Some of the colors of a picture, and how much they differ along the axis on which they differ most.
struct Box
{
    size_t begin = 0;
    size_t end = 0;
    GfVec3f mean{0.0f};
    int axis = 0;
    double spread = 0.0;
};

Box measure(const std::vector<GfVec3f>& colors, size_t begin, size_t end)
{
    Box box{begin, end};
    double sum[3] = {}, squares[3] = {};
    for (size_t i = begin; i < end; ++i)
        for (int c = 0; c < 3; ++c)
        {
            sum[c] += colors[i][c];
            squares[c] += double(colors[i][c]) * colors[i][c];
        }
    const double count = double(end - begin);
    for (int c = 0; c < 3; ++c)
    {
        box.mean[c] = float(sum[c] / count);
        const double spread = squares[c] - sum[c] * sum[c] / count;
        if (spread > box.spread)
        {
            box.spread = spread;
            box.axis = c;
        }
    }
    return box;
}

}  // namespace

int evenShades(int colors)
{
    int shades = 2;
    while ((shades + 1) * (shades + 1) * (shades + 1) <= colors)
        ++shades;
    return shades;
}

std::optional<std::vector<GfVec3f>> parseHexColors(const std::string& text)
{
    std::vector<GfVec3f> colors;
    const std::string between = " \t\r\n,;";
    for (size_t at = text.find_first_not_of(between); at != std::string::npos;)
    {
        const size_t end = std::min(text.find_first_of(between, at), text.size());
        const std::string one = text.substr(at, end - at);
        const std::string digits = one.front() == '#' ? one.substr(1) : one;
        if (digits.size() != 6 || digits.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
            return std::nullopt;
        if (colors.size() < size_t(kMostPixelColors))
            colors.push_back(fromHex(uint32_t(std::stoul(digits, nullptr, 16))));
        at = text.find_first_not_of(between, end);
    }
    return colors;
}

std::vector<GfVec3f> pictureColors(const std::vector<float>& rgba, int count, float outline)
{
    const size_t pixels = rgba.size() / 4;
    // Odd, so that it does not look at the same few columns of a picture over and over.
    const size_t step = std::max<size_t>(pixels / kSamples, 1) | 1;
    std::vector<GfVec3f> colors;
    colors.reserve(pixels / step + 1);
    for (size_t p = 0; p < pixels; p += step)
    {
        const float* const px = &rgba[p * 4];
        const float alpha = std::min(px[3], 1.0f);
        if (alpha > 1e-4f && std::isfinite(px[0]) && std::isfinite(px[1]) && std::isfinite(px[2]))
            colors.emplace_back(toDisplay(px[0] / alpha), toDisplay(px[1] / alpha), toDisplay(px[2] / alpha));
    }
    if (colors.empty())
        return {GfVec3f(0.0f)};
    if (outline > 0.0f)
        for (size_t i = 0, all = colors.size(); i < all; i += kOutlined)
            colors.push_back(colors[i] * (1.0f - (1.0f - kOutlineShade) * outline));

    // The colors that differ most are cut in two at their mean, until there are enough.
    std::vector<Box> boxes = {measure(colors, 0, colors.size())};
    while (boxes.size() < size_t(std::clamp(count, 1, kMostPixelColors)))
    {
        const auto most = std::max_element(boxes.begin(), boxes.end(),
                                           [](const Box& a, const Box& b) { return a.spread < b.spread; });
        const Box box = *most;
        const auto first = colors.begin() + std::ptrdiff_t(box.begin), last = colors.begin() + std::ptrdiff_t(box.end);
        const auto middle =
            std::partition(first, last, [&](const GfVec3f& c) { return c[box.axis] < box.mean[box.axis]; });
        // No picture needs colors closer than a screen can tell apart.
        if (box.spread < 1e-6 * double(box.end - box.begin) || middle == first || middle == last)
            break;
        const size_t cut = size_t(middle - colors.begin());
        *most = measure(colors, box.begin, cut);
        boxes.push_back(measure(colors, cut, box.end));
    }
    std::vector<GfVec3f> palette;
    for (const Box& box : boxes)
        palette.push_back(box.mean);
    return palette;
}

std::vector<GfVec3f> pixelPalette(const PixelStyle& style, const std::vector<float>& rgba)
{
    const int count = std::clamp(style.colors, 2, kMostPixelColors);
    switch (style.palette)
    {
    case PixelPalette::kEven:
        return {};
    case PixelPalette::kPicture:
        return pictureColors(rgba, count, std::clamp(style.outline, 0.0f, 1.0f));
    case PixelPalette::kGrays:
    {
        std::vector<GfVec3f> grays;
        for (int i = 0; i < count; ++i)
            grays.emplace_back(float(i) / float(count - 1));
        return grays;
    }
    case PixelPalette::kGameBoy:
        return fromHex(kGameBoy);
    case PixelPalette::kPico8:
        return fromHex(kPico8);
    case PixelPalette::kCommodore64:
        return fromHex(kCommodore64);
    case PixelPalette::kCustom:
        return style.customColors;
    }
    return {};
}

float paletteStep(const std::vector<GfVec3f>& colors)
{
    if (colors.size() < 2)
        return 0.0f;
    double sum = 0.0;
    for (size_t i = 0; i < colors.size(); ++i)
    {
        float nearest = std::numeric_limits<float>::max();
        for (size_t j = 0; j < colors.size(); ++j)
            if (j != i)
                nearest = std::min(nearest, (colors[i] - colors[j]).GetLength());
        sum += nearest;
    }
    // Dithering adds the same to red, green and blue, which is a longer way than along one of them.
    return float(sum / double(colors.size()) / std::sqrt(3.0));
}

}  // namespace usdcc_npr
