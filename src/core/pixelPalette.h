// The colors of the full-frame style `pixel`.
#pragma once

#include "core/frame.h"

#include <pxr/base/gf/vec3f.h>

#include <optional>
#include <string>
#include <vector>

namespace usdcc_npr {

// The most colors a palette has.
inline constexpr int kMostPixelColors = 512;

// How many shades of red, green and blue each make up no more than `colors` colors. Never less than two.
int evenShades(int colors);

// The colors in a text such as "#0f380f #306230, 8bac0f", as a screen shows them, from 0 to 1. Nothing if there is
// something else in it. What is beyond kMostPixelColors is left out.
std::optional<std::vector<pxr::GfVec3f>> parseHexColors(const std::string& text);

// Up to `count` colors that stand for those of a picture (4 floats a pixel, premultiplied linear RGBA), as a screen
// shows them, and for outlines as dark as PixelStyle::outline says. The same picture gives the same colors.
std::vector<pxr::GfVec3f> pictureColors(const std::vector<float>& rgba, int count, float outline);

// The colors that `style` asks for, as a screen shows them. None for PixelPalette::kEven, which needs no list.
std::vector<pxr::GfVec3f> pixelPalette(const PixelStyle& style, const std::vector<float>& rgba);

// How far a color is from the one next to it, on average: how much dithering has to add to get from one to the other.
float paletteStep(const std::vector<pxr::GfVec3f>& colors);

}  // namespace usdcc_npr
