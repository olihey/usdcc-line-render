#include "core/styleMix.h"

#include "core/pixelPalette.h"
#include "core/styleMetal.h"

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

}  // namespace

std::vector<uint16_t> findPixelStyles(const StyleBuffers& buffers, const std::vector<FrameStyleSettings>& styles)
{
    const int width = buffers.width, height = buffers.height;
    const size_t pixels = size_t(width) * size_t(height);
    std::vector<uint16_t> ofObject(pixels, 0);
    if (buffers.primId.size() != pixels || buffers.objectStyles.empty())
        return ofObject;

    // In smoke an id is there by chance, so a pixel has that of a pixel nearby.
    std::vector<int32_t> ids, from;
    std::vector<float> depth;
    if (!buffers.volumeIds.empty())
        settleVolumes(buffers, &ids, &depth, &from);
    const bool hasInstances = buffers.instanceId.size() == pixels;
    WorkParallelForN(pixels, [&](size_t begin, size_t end) {
        for (size_t p = begin; p < end; ++p)
        {
            const size_t at = from.empty() ? p : size_t(from[p]);
            const int style = buffers.objectStyles.find(buffers.primId[at], hasInstances ? buffers.instanceId[at] : -1);
            ofObject[p] = size_t(style) < styles.size() ? uint16_t(style) : uint16_t(0);
        }
    });

    // That of the frame comes last: the blocks of an object lie over those around it.
    std::vector<uint16_t> blocks;
    const std::vector<bool> used = findUsed(ofObject, styles.size());
    for (size_t s = styles.size(); s-- > 0;)
        if (used[s] && hasBlocks(styles[s]))
            blocks.push_back(uint16_t(s));
    if (blocks.empty())
        return ofObject;

    std::vector<uint16_t> found = ofObject;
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
    return found;
}

MixedResult stylizeFrame(const StyleBuffers& buffers, const std::vector<FrameStyleSettings>& styles,
                         const std::string& resourceDir, bool compositeLines)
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

    std::vector<uint16_t> pixelStyles;
    std::vector<bool> used = {true};
    if (styles.size() > 1 && !buffers.objectStyles.empty())
    {
        pixelStyles = findPixelStyles(buffers, styles);
        used = findUsed(pixelStyles, styles.size());
    }
    // Where the whole frame has one style the GPU lays the lines over it too.
    const bool isFused = hasLines && pixelStyles.empty();
    const size_t kinds = size_t(std::count(used.begin(), used.end(), true));
    bool needsLines = hasLines;
    mixed.ok = true;
    // One after the other: they share the GPU's buffers, and the base render goes there once.
    std::vector<std::vector<float>> drawn(used.size());
    for (size_t s = 0; s < used.size(); ++s)
    {
        if (!used[s] || styles[s].mode == FrameStyleMode::kOff)
            continue;
        const FrameStyleSettings style = pixelStyles.empty() ? styles[s] : settle(styles[s], buffers, pixelStyles, s);
        StylizedResult result = stylizeFrameMetal(buffers, style, resourceDir, isFused);
        if (!result.ok)
        {
            mixed.ok = false;
            mixed.error = result.error;
        }
        needsLines = needsLines && !(isFused && result.ok);
        drawn[s] = result.ok ? std::move(result.color) : buffers.color;
    }

    if (kinds == 1)
    {
        const size_t only = size_t(std::find(used.begin(), used.end(), true) - used.begin());
        mixed.color = std::move(drawn[only]);
        if (mixed.color.empty())
            mixed.color.assign(pixels * 4, 0.0f);
        if (only == 0)
            pixelStyles.clear();
    }
    else
    {
        const int width = buffers.width, height = buffers.height;
        mixed.color.assign(pixels * 4, 0.0f);
        WorkParallelForN(size_t(height), [&](size_t begin, size_t end) {
            for (int y = int(begin); y < int(end); ++y)
                for (int x = 0; x < width; ++x)
                {
                    const size_t p = size_t(y) * width + x;
                    float* const to = &mixed.color[p * 4];
                    const auto add = [&](uint16_t style, float weight) {
                        if (!drawn[style].empty())
                            for (size_t c = 0; c < 4; ++c)
                                to[c] += weight * drawn[style][p * 4 + c];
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
                                if (!hasBlocks(styles[style]))
                                    use(style, kSoft[size_t(v - y + 1)][size_t(u - x + 1)]);
                            }
                    };
                    bool isInside = true;
                    visit([&](uint16_t style, float weight) {
                        isInside = isInside && style == pixelStyles[p];
                        sum += weight;
                    });
                    if (isInside)
                        add(pixelStyles[p], 1.0f);
                    else
                        visit([&](uint16_t style, float weight) { add(style, weight / sum); });
                }
        });
    }
    if (needsLines)
        compositeLinesOver(buffers.linesColor, lineMix, &mixed.color);
    mixed.pixelStyles = std::move(pixelStyles);
    return mixed;
}

}  // namespace usdcc_npr
