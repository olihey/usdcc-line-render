// Paint as a brush with hairs leaves it. Everything follows from where a place is on its stroke: nothing is
// remembered from one pixel to the next, nothing flows, and a stroke does not take up what lies under it.
#pragma once

#include "core/pencil.h"
#include "core/style.h"

#include <pxr/base/gf/vec3f.h>

#include <cstdint>

namespace usdcc_npr {

// Where the light comes from that falls on paint: the upper left, in front of the picture. Rows count from the bottom.
inline const pxr::GfVec3f kLight = pxr::GfVec3f(-0.55f, 0.62f, 0.56f).GetNormalized();

// A color in a light from 0 to 1, as painters mix it: shadows are cool, light is warm, and nothing is quite black.
pxr::GfVec3f litPaint(const pxr::GfVec3f& color, float light);

// Where a pixel is on a stroke.
struct BrushPlace
{
    double along = 0.0;   // pixels from where the stroke begins
    double length = 0.0;  // of the whole stroke
    double side = 0.0;    // pixels to the side of its middle
    double half = 0.0;    // half its width there
    double usual = 0.0;   // the width of its style
    double scale = 1.0;   // how many pixels each of the reference's is: see StyleTable::scale()
    uint32_t key = 0;     // the same for all of a stroke: its hairs
};

// What a brush leaves at a place.
struct Dab
{
    double thick = 0.0;  // how much paint lies there: about 1 in the middle of a stroke from a full brush
    double cover = 0.0;  // how much of the ground it hides
    double mix = 0.0;    // the part of it that is the second color
    double tint = 0.0;   // how much lighter this hair's paint is, or darker if negative
};

// The paint in a pixel of which the stroke covers the part `coverage`, on ground of that height.
Dab oilAt(const Oil& oil, const BrushPlace& place, const Height& ground, double coverage);

// Its color, for paint of `color` with `mixColor` as the second one.
pxr::GfVec3f oilColor(const pxr::GfVec3f& mixColor, const pxr::GfVec3f& color, const Dab& dab);

// The color of a whole line, for a file that can't have streaks.
pxr::GfVec3f oilTone(const Oil& oil, const pxr::GfVec3f& mixColor, const pxr::GfVec3f& color);

// How high paint of a thickness stands, in pixels, from a brush as wide as `usual`: a wide one leaves more.
double reliefOf(const Oil& oil, double thick, double usual);

}  // namespace usdcc_npr
