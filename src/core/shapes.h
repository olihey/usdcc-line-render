// Shapes in a picture of numbers: where it is above a level, the borders of that, and how far inside a pixel is.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/gf/vec2f.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace usdcc_npr {

// A number for each pixel, which is that of the pixel's middle. Rows count from the bottom.
struct Field
{
    int width = 0, height = 0;
    std::vector<float> values;

    Field() = default;
    Field(int w, int h, float value = 0.0f) : width(w), height(h), values(size_t(w) * size_t(h), value) {}

    // To write to, of a pixel that is there.
    float& set(int x, int y) { return values[size_t(y) * size_t(width) + size_t(x)]; }
    // To read: beyond the picture it is the number of the nearest pixel.
    float at(int x, int y) const
    {
        return values[size_t(std::clamp(y, 0, height - 1)) * size_t(width) + size_t(std::clamp(x, 0, width - 1))];
    }
    // Between the pixels around a place.
    float sample(const pxr::GfVec2f& p) const
    {
        const float x = p[0] - 0.5f, y = p[1] - 0.5f, left = std::floor(x), bottom = std::floor(y);
        const int ix = int(left), iy = int(bottom);
        const float tx = x - left, ty = y - bottom;
        const float low = at(ix, iy) + (at(ix + 1, iy) - at(ix, iy)) * tx;
        const float high = at(ix, iy + 1) + (at(ix + 1, iy + 1) - at(ix, iy + 1)) * tx;
        return low + (high - low) * ty;
    }
};

// Blurred with a bell curve whose deviation is that many pixels.
Field blur(const Field& field, double sigma);

// The border of a shape: points at even distances, from the last of which it goes on to the first.
using Border = std::vector<pxr::GfVec2f>;

// The borders of where a field is at a level or above it, with points about `spacing` pixels apart. The shape is to
// the left of its border: that goes counterclockwise around a shape, and clockwise around a hole in one. Those
// around less than `leastArea` pixels are left out, shapes and holes alike. Beyond the picture nothing is above the
// level, so a shape that goes on there has its border along the picture's. The longest come first.
std::vector<Border> findBorders(const Field& field, float level, double leastArea, float spacing = 2.5f);

// The same field, but below 0 in shapes of less than `leastArea` pixels, where a shape is what is at 0 or above, and
// above 0 in holes as small as that.
Field withoutSpecks(Field field, double leastArea);

// The area inside a border, in pixels. Negative for a hole.
double areaOf(const Border& border);

// For each pixel where the field is at the level or above it: how far it is to where it is not, in pixels. 0 for
// the others, and beyond the picture it is not.
Field depthInside(const Field& field, float level);

}  // namespace usdcc_npr
