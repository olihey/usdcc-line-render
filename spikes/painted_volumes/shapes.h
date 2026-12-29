// Shapes in a picture of numbers: where it is above a level, the borders of that, and how far inside a place is.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/gf/vec2f.h>

#include <algorithm>
#include <cmath>
#include <vector>

// A number for each pixel. The number is that of the pixel's middle.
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
        const float x = p[0] - 0.5f, y = p[1] - 0.5f, fx = std::floor(x), fy = std::floor(y);
        const int ix = int(fx), iy = int(fy);
        const float tx = x - fx, ty = y - fy;
        const float low = at(ix, iy) + (at(ix + 1, iy) - at(ix, iy)) * tx;
        const float high = at(ix, iy + 1) + (at(ix + 1, iy + 1) - at(ix, iy + 1)) * tx;
        return low + (high - low) * ty;
    }
    // The way in which it rises fastest, by as much as it rises over a pixel.
    pxr::GfVec2f slope(const pxr::GfVec2f& p, float reach = 2.0f) const
    {
        return pxr::GfVec2f(sample(p + pxr::GfVec2f(reach, 0.0f)) - sample(p - pxr::GfVec2f(reach, 0.0f)),
                            sample(p + pxr::GfVec2f(0.0f, reach)) - sample(p - pxr::GfVec2f(0.0f, reach))) /
               (2.0f * reach);
    }
};

// Blurred as a lens out of focus would, with a bell curve of that many pixels.
Field blur(const Field& field, double sigma);

// A border, as points about `spacing` pixels apart. A closed one does not repeat its first point.
struct Loop
{
    std::vector<pxr::GfVec2f> points;
    bool closed = true;
};

// The borders of where a field is above a level. Those around less than `leastArea` pixels are left out, islands and
// holes alike. Beyond the picture a field counts as below the level, so every border closes.
std::vector<Loop> borders(const Field& field, float level, double leastArea, float spacing = 2.5f);

// For each pixel where the field is above the level: how many pixels it is from the nearest one that is not.
// 0 for the others.
Field depthInside(const Field& field, float level);
