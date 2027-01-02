#include "core/styleMix.h"

#include "core/pixelPalette.h"
#include "core/styleBackend.h"
#include "core/styleEdge.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <array>

using namespace pxr;

namespace usdcc_npr {

namespace {

bool hasBlocks(const FrameStyleSettings& style)
{
    return style.mode == FrameStyleMode::kPixel;
}

// The middle of the block that a pixel is in, along one side of the picture. styleKernels.metal has the same.
int blockMiddle(int at, int cell, int size)
{
    return std::min(at / cell * cell + cell / 2, size - 1);
}

// Which of the styles there are in the picture.
std::vector<bool> findUsed(const std::vector<uint16_t>& pixelStyles, size_t count)
{
    std::vector<bool> used(count);
    // Neighbours mostly have the same.
    int last = -1;
    for (const uint16_t style : pixelStyles)
        if (int(style) != last)
        {
            used[style] = true;
            last = style;
        }
    return used;
}

// `style` for the pixels that have it: the colors of a palette that goes by the picture are those of its objects.
FrameStyleSettings settle(const FrameStyleSettings& style, const StyleBuffers& buffers,
                          const std::vector<uint16_t>& pixelStyles, size_t index)
{
    FrameStyleSettings settled = style;
    if (style.mode != FrameStyleMode::kPixel || style.pixel.palette != PixelPalette::kPicture)
        return settled;
    std::vector<float> own;
    for (size_t p = 0; p < pixelStyles.size(); ++p)
        if (pixelStyles[p] == index)
            own.insert(own.end(), &buffers.color[p * 4], &buffers.color[p * 4] + 4);
    settled.pixel.customColors = pixelPalette(style.pixel, own);
    settled.pixel.palette = PixelPalette::kCustom;
    return settled;
}

// The weights of a pixel and those beside it, which make the stairs along the edge of an object smooth.
constexpr std::array<std::array<float, 3>, 3> kSoft = {{{1, 2, 1}, {2, 4, 2}, {1, 2, 1}}};

// What the styles go by: which one each pixel shows, and the ids and depths of its object.
struct Pixels
{
    std::vector<uint16_t> styles;
    std::vector<uint16_t> ofObject;  // that of the object there, whose place another one's block may have taken
    std::vector<int32_t> ids;
    std::vector<float> depth;
};

Pixels findPixels(const StyleBuffers& buffers, const std::vector<FrameStyleSettings>& styles)
{
    const int width = buffers.width, height = buffers.height;
    const size_t pixels = size_t(width) * size_t(height);
    Pixels all;
    std::vector<uint16_t>& ofObject = all.ofObject;
    std::vector<uint16_t>& found = all.styles;
    ofObject.assign(pixels, 0);
    found = ofObject;
    if (buffers.primId.size() != pixels || buffers.objectStyles.empty())
        return all;

    // In smoke an id is there by chance, so a pixel has that of a pixel nearby.
    std::vector<int32_t> from;
    settleVolumes(buffers, &all.ids, &all.depth, &from);
    const bool hasInstances = buffers.instanceId.size() == pixels;
    WorkParallelForN(pixels, [&](size_t begin, size_t end) {
        for (size_t p = begin; p < end; ++p)
        {
            const size_t at = size_t(from[p]);
            const int style = buffers.objectStyles.find(buffers.primId[at], hasInstances ? buffers.instanceId[at] : -1);
            ofObject[p] = size_t(style) < styles.size() ? uint16_t(style) : uint16_t(0);
        }
    });
    found = ofObject;

    // That of the frame comes last: the blocks of an object lie over those around it.
    std::vector<uint16_t> blocks;
    const std::vector<bool> used = findUsed(ofObject, styles.size());
    for (size_t s = styles.size(); s-- > 0;)
        if (used[s] && hasBlocks(styles[s]))
            blocks.push_back(uint16_t(s));
    if (blocks.empty())
        return all;

    WorkParallelForN(size_t(height), [&](size_t begin, size_t end) {
        for (int y = int(begin); y < int(end); ++y)
            for (int x = 0; x < width; ++x)
            {
                const auto middle = [&](uint16_t style) {
                    const int cell = std::max(styles[style].pixel.size, 1);
                    return ofObject[size_t(blockMiddle(y, cell, height)) * width + blockMiddle(x, cell, width)];
                };
                uint16_t& own = found[size_t(y) * width + x];
                const auto block =
                    std::find_if(blocks.begin(), blocks.end(), [&](uint16_t style) { return middle(style) == style; });
                if (block != blocks.end())
                    own = *block;
                // A block that is another object's in the middle is not drawn, so what is there shows through.
                else if (hasBlocks(styles[own]))
                    own = middle(own);
            }
    });
    return all;
}

// Where nothing of the objects in `area` gets out: something is well in front of them there, or it is the block of
// another object, which stays whole.
std::vector<uint8_t> findHidden(const StyleArea& area, const Pixels& pixels)
{
    std::vector<uint8_t> isHidden(area.nearest.size(), 0);
    WorkParallelForN(isHidden.size(), [&](size_t begin, size_t end) {
        for (size_t p = begin; p < end; ++p)
        {
            if (area.nearest[p] < 0 || area.has(p))
                continue;
            // With a perspective, 1 - depth is about one over the distance.
            const float own = 1.0f - pixels.depth[size_t(area.nearest[p])], there = 1.0f - pixels.depth[p];
            isHidden[p] = there * 0.95f > own || pixels.styles[p] != pixels.ofObject[p];
        }
    });
    return isHidden;
}

// One style of several in a picture.
struct Drawn
{
    std::vector<float> color;  // nothing if it draws nothing
    // Only if it was drawn without everything else.
    StyleArea area;
    std::vector<float> cover;
    std::vector<uint8_t> isHidden;
};

}  // namespace

std::vector<uint16_t> findPixelStyles(const StyleBuffers& buffers, const std::vector<FrameStyleSettings>& styles)
{
    return findPixels(buffers, styles).styles;
}

MixedResult stylizeFrame(const StyleBuffers& buffers, const std::vector<FrameStyleSettings>& styles,
                         const std::string& resourceDir, bool compositeLines,
                         const std::function<bool()>& cancelled)
{
    MixedResult mixed;
    mixed.width = buffers.width;
    mixed.height = buffers.height;
    if (styles.empty())
    {
        mixed.error = "There is no style";
        return mixed;
    }
    const size_t pixels = size_t(buffers.width) * size_t(buffers.height);
    const bool hasLines = compositeLines && buffers.linesColor.size() == pixels * 4;
    const float lineMix = styles[0].lineMix;

    Pixels all;
    std::vector<uint16_t>& pixelStyles = all.styles;
    std::vector<bool> used = {true};
    if (styles.size() > 1 && !buffers.objectStyles.empty())
    {
        all = findPixels(buffers, styles);
        used = findUsed(pixelStyles, styles.size());
    }
    // Where the whole frame has one style the last kernel lays the lines over it too.
    const bool isFused = hasLines && pixelStyles.empty();
    const size_t kinds = size_t(std::count(used.begin(), used.end(), true));
    bool needsLines = hasLines;
    mixed.ok = true;
    // One after the other: they share their buffers.
    std::vector<Drawn> drawn(used.size());
    for (size_t s = 0; s < used.size(); ++s)
    {
        if (!used[s] || styles[s].mode == FrameStyleMode::kOff)
            continue;
        const FrameStyleSettings style = pixelStyles.empty() ? styles[s] : settle(styles[s], buffers, pixelStyles, s);
        Drawn& own = drawn[s];
        StylizedResult result;
        if (kinds == 1)
        {
            result = stylizeWhole(buffers, style, resourceDir, isFused, cancelled);
        }
        else
        {
            std::vector<uint8_t> isInside(pixels);
            for (size_t p = 0; p < pixels; ++p)
                isInside[p] = pixelStyles[p] == s;
            own.area = findArea(isInside, buffers.width, buffers.height, styleReach(style));
            own.isHidden = findHidden(own.area, all);
            // That of the frame goes around the others and not over them.
            FrameStyleSettings ends = style;
            if (s == 0)
                ends.overhang = 0.0f;
            own.cover = findCover(own.area, ends, own.isHidden);
            const StyleBuffers cut = cutOut(buffers, own.area, all.ids, all.depth, ends, own.cover);
            result = stylizeWhole(cut, style, resourceDir, false, cancelled);
        }
        if (!result.ok)
        {
            mixed.ok = false;
            mixed.error = result.error;
        }
        needsLines = needsLines && !(isFused && result.ok);
        own.color = result.ok ? std::move(result.color) : buffers.color;
    }

    if (kinds == 1)
    {
        const size_t only = size_t(std::find(used.begin(), used.end(), true) - used.begin());
        mixed.color = std::move(drawn[only].color);
        if (mixed.color.empty())
            mixed.color.assign(pixels * 4, 0.0f);
        if (only == 0)
            pixelStyles.clear();
    }
    else
    {
        const int width = buffers.width, height = buffers.height;
        // How much of a style there is at a pixel beyond its objects.
        const auto coverAt = [&](uint16_t style, size_t p) {
            const Drawn& own = drawn[style];
            if (style == 0 || own.cover.empty() || own.area.nearest[p] < 0 || own.area.has(p))
                return 0.0f;
            return std::max({own.cover[p * 3], own.cover[p * 3 + 1], own.cover[p * 3 + 2]});
        };
        mixed.color.assign(pixels * 4, 0.0f);
        WorkParallelForN(size_t(height), [&](size_t begin, size_t end) {
            for (int y = int(begin); y < int(end); ++y)
                for (int x = 0; x < width; ++x)
                {
                    const size_t p = size_t(y) * width + x;
                    float* const to = &mixed.color[p * 4];
                    const auto add = [&](uint16_t style, float weight) {
                        if (!drawn[style].color.empty())
                            for (size_t c = 0; c < 4; ++c)
                                to[c] += weight * drawn[style].color[p * 4 + c];
                    };
                    // Blocks have hard edges, also where they meet something else.
                    if (hasBlocks(styles[pixelStyles[p]]))
                    {
                        add(pixelStyles[p], 1.0f);
                        continue;
                    }
                    float sum = 0.0f;
                    const auto visit = [&](auto const& use) {
                        for (int v = std::max(y - 1, 0); v <= std::min(y + 1, height - 1); ++v)
                            for (int u = std::max(x - 1, 0); u <= std::min(x + 1, width - 1); ++u)
                            {
                                const uint16_t style = pixelStyles[size_t(v) * width + u];
                                if (hasBlocks(styles[style]))
                                    continue;
                                const float weight = kSoft[size_t(v - y + 1)][size_t(u - x + 1)];
                                // Where paint goes on beyond the border there is none to soften.
                                const float own = coverAt(pixelStyles[p], size_t(v) * width + u);
                                const float other = own > 0.0f ? 0.0f : coverAt(style, p);
                                use(style, weight * (1.0f - own) * (1.0f - other));
                                use(pixelStyles[p], weight * (own + other));
                            }
                    };
                    bool isInside = true;
                    visit([&](uint16_t style, float weight) {
                        isInside = isInside && (style == pixelStyles[p] || weight <= 0.0f);
                        sum += weight;
                    });
                    if (isInside)
                        add(pixelStyles[p], 1.0f);
                    else
                        visit([&](uint16_t style, float weight) { add(style, weight / sum); });
                }
        });
        for (size_t s = 1; s < used.size(); ++s)
            if (!drawn[s].color.empty())
                layOverhang(drawn[s].area, styles[s], drawn[s].cover, drawn[s].isHidden, drawn[s].color, &mixed.color);
    }
    if (needsLines)
        compositeLinesOver(buffers.linesColor, lineMix, &mixed.color);
    mixed.pixelStyles = std::move(pixelStyles);
    return mixed;
}

}  // namespace usdcc_npr
