// Dust that a finger or a stump rubs into the paper: what a dry stick left is loose, and part of it spreads around.
#pragma once

#include <cstddef>
#include <vector>

namespace usdcc_npr {

// What lies in a part of a picture before it is rubbed, and after.
struct Dust
{
    int width = 0, height = 0;
    // Five floats a pixel: how much dust there is times its linear color, how much there is, and that times the
    // pixels it spreads by, which are the deviation of where it ends up.
    std::vector<float> values;

    Dust(int w, int h) : width(w), height(h), values(size_t(w) * size_t(h) * 5, 0.0f) {}
    float* at(int x, int y) { return &values[(size_t(y) * size_t(width) + size_t(x)) * 5]; }
    const float* at(int x, int y) const { return &values[(size_t(y) * size_t(width) + size_t(x)) * 5]; }
};

// Spreads the dust of each pixel as far as it says. None is lost but beyond the borders.
void spread(Dust* dust);

}  // namespace usdcc_npr
