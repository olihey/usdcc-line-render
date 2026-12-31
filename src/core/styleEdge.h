// How the full-frame style of an object ends: paint does not stop where the object does.
#pragma once

#include "core/styleFrame.h"

#include <cstdint>
#include <vector>

namespace usdcc_npr {

// What a style does at the edge of its objects.
enum class StyleEdge
{
    kCut,      // it ends there
    kWash,     // wet paint runs out, further in some places than in others
    kPlates,   // each color is printed a little beside the others
    kSmudge,   // a finger has rubbed it out along one direction
    kGlow,     // what is bright shines on what is around
    kStrokes,  // the strokes of a brush go on for a bit
};
StyleEdge styleEdge(FrameStyleMode mode);

// The area of some objects in a picture, and what is around it.
struct StyleArea
{
    int width = 0, height = 0;
    // The pixel of the area that is nearest to each one: itself for those in it, and -1 where all are too far away.
    std::vector<int32_t> nearest;

    bool has(size_t pixel) const { return nearest[pixel] == int32_t(pixel); }
    float distance(int x, int y) const;
};

// The area of the pixels that `isInside` says, and what is up to `reach` pixels around it.
StyleArea findArea(const std::vector<uint8_t>& isInside, int width, int height, int reach);

// How far around its objects a style looks for colors, and may get to.
int styleReach(const FrameStyleSettings& style);

// For each pixel and each of red, green and blue how much of the style is there: 1 in the area, and beyond it as
// `overhang` says. Where `isHidden` says so nothing gets out, as something is in front. For kGlow it is the area alone.
std::vector<float> findCover(const StyleArea& area, const FrameStyleSettings& style,
                             const std::vector<uint8_t>& isHidden);

// The frame as if there were nothing but the objects of `area`, and as if they went on around it. So no color of
// something else gets into theirs. `primId` and `depth` are settled ones, see settleVolumes(). The edges of objects are
// where `cover` ends, as paint is darker there. The color of the lines is left out.
StyleBuffers cutOut(const StyleBuffers& buffers, const StyleArea& area, const std::vector<int32_t>& primId,
                    const std::vector<float>& depth, const FrameStyleSettings& style, const std::vector<float>& cover);

// Lays the overhang of a style over a picture. `drawn` is what the style makes of cutOut(). The pixels of the area are
// left alone, but for those that a color plate misses.
void layOverhang(const StyleArea& area, const FrameStyleSettings& style, const std::vector<float>& cover,
                 const std::vector<uint8_t>& isHidden, const std::vector<float>& drawn, std::vector<float>* picture);

}  // namespace usdcc_npr
