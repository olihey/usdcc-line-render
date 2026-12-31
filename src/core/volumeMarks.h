// Marks of a pen that show the light and the form of smoke: contour lines, engraved lines, hatching, dots and ribbons.
// They are found from pictures of numbers and know nothing about volumes.
#pragma once

#include "core/shapes.h"
#include "core/volume.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/rect2i.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3f.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <vector>

namespace usdcc_npr {

// What marks are made from, for each pixel.
struct Form
{
    Field inside;  // above 0 in the smoke. It does not matter how much, but it goes evenly through 0
    Field dark;    // from 0 in the light to 1 in the shadow
    Field height;  // pixels by which the smoke comes towards the camera, from a place that does not move
};

// Lengths are pixels of the picture.
struct MarkLook
{
    VolumeLook::Marks marks = VolumeLook::Marks::kNone;
    VolumeLook::Pattern pattern = VolumeLook::Pattern::kPlain;
    bool isOfLight = false;      // the widest marks are in the light, for a pale pen on a dark ground
    bool hasRelief = false;      // of contour lines: those that face the light are of the other color
    float spacing = 9.0f;        // from one mark to the next
    float width = 4.0f;          // of the widest one
    float angle = 14.0f;         // degrees from the horizontal
    float bend = 0.35f;          // how far lines move up for each pixel of height
    float scale = 1.0f;          // see StyleTable::scale()
    pxr::GfVec2f anchor{0.0f};   // the place that rows are counted from
    pxr::GfVec2f middle{0.0f};   // of the whole picture
    float reach = 0.0f;          // from there to its corners
};

// A run of points, with a width for each. One with two points at the same place is a dot.
struct Mark
{
    Border points;
    std::vector<float> widths;
    bool isPale = false;  // whether it is of the other color
    uint32_t id = 0;      // the same number for the same mark in every frame, as far as there is one
};

// By how much the height is blurred in pixels, to find how the whole smoke leans: only its billows bend lines.
constexpr double kBroad = 40.0;
// How long a ribbon is, as a multiple of the spacing, and the most in pixels at a scale of 1: the picture is looked at
// that much farther than its borders.
constexpr float kRibbon = 13.0f, kLongestRibbon = 600.0f;
inline float ribbonLength(float spacing, float scale) { return std::min(kRibbon * spacing, kLongestRibbon * scale); }

// `wayAt` says in which direction the smoke goes at a place, one long, or 0 if in none. Only ribbons ask it.
std::vector<Mark> findMarks(const Form& form, const MarkLook& look,
                            const std::function<pxr::GfVec2f(const pxr::GfVec2f&)>& wayAt);

// The same numbers, blurred with others as their weights. Where there is nothing near it is `outside`.
Field blurWithin(Field field, const Field& weight, double sigma, float outside);

// The ink of marks without a style.
inline const pxr::GfVec3f kMarkInk(0.012f, 0.014f, 0.022f);

// From 0 to 1 while x goes from one number to the other, flat at both ends.
inline float smoothly(float from, float to, float x)
{
    const float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

}  // namespace usdcc_npr
