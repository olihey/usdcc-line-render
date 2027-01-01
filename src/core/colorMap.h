// The color that a texture gives a surface from place to place, for paint.
#pragma once

#include "core/clearMap.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/vec2d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec3h.h>

#include <array>
#include <cstdint>
#include <vector>

namespace usdcc_npr {

class ColorMap
{
public:
    // `values` are linear, from 0 to 1, a row after the other and beginning at (0, 0). `layout` says how they lie on a
    // surface, as for a ClearMap, and `outside` is the color where it says that there is one beyond the borders.
    ColorMap(int width, int height, std::vector<pxr::GfVec3f> values, const ClearMap::Layout& layout,
             const pxr::GfVec3f& outside);

    // The color at a place given by the surface's coordinates, as a brush mixes it that is so many values wide. It changes
    // evenly with the place and with the width.
    pxr::GfVec3f at(const pxr::GfVec2d& place, double width) const;
    // How much larger an area is in values than in the surface's coordinates.
    double density() const;
    const pxr::GfVec3f& mean() const { return _mean; }

    // The few colors that it is made of, at least one. They go by the map alone, so they are the same in every picture.
    const std::vector<pxr::GfVec3f>& palette() const { return _palette; }
    // The one of them that there is most of around a place. Two that are beside each other have no third one between them,
    // which the color that a brush mixes of them might be like. But if all of the texture is too fine for
    // that width, it is the one most like the mixed color, or the mean.
    const pxr::GfVec3f& mostAt(const pxr::GfVec2d& place, double width) const;

private:
    static constexpr size_t kMostColors = 8;
    struct Level
    {
        int width = 0, height = 0;
        std::vector<pxr::GfVec3h> values;
        std::vector<std::array<uint8_t, kMostColors>> shares;  // of 255. None in the first levels if they are large
        float clearness = 1.0f;  // the part of each value that is its most frequent color, for the mean of them
    };
    // The four values around a place, and how much each counts. One is -1 beyond the borders if there is another color.
    struct Around
    {
        std::array<long, 4> values;
        std::array<float, 4> weights;
    };

    Around _around(const Level& level, const pxr::GfVec2d& place) const;
    pxr::GfVec3f _at(const Level& level, const pxr::GfVec2d& place) const;
    // Where on the texture a place is, and the level for a width, which may be between two.
    pxr::GfVec2d _placeOf(const pxr::GfVec2d& coordinates) const;
    double _levelFor(double width) const;
    void _findPalette(int width, int height, const std::vector<pxr::GfVec3f>& values);

    std::vector<Level> _levels;  // each has half the width and height of the one before
    ClearMap::Layout _layout;
    pxr::GfVec3f _outside, _mean{0.0f};
    std::vector<pxr::GfVec3f> _palette;
    size_t _outsideColor = 0;  // the one of the palette for what is outside
};

// How different two linear colors look, from 0 to 1 as black and white.
float differenceOf(const pxr::GfVec3f& a, const pxr::GfVec3f& b);

}  // namespace usdcc_npr
