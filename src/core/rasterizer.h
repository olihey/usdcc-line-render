// Anti-aliased strokes into an image, on the CPU.
#pragma once

#include "core/frame.h"
#include "core/stroke.h"

#include <functional>

namespace usdcc_npr {

class Sheet;

// Draws every stroke with round corners, and with round or square ends. Hidden lines are drawn
// first, then one type after the other, each over what is there. Among lines that follow each other
// in that order and have one color and opacity, a pixel's coverage is the largest of the lines over
// it, not their sum: where they meet or lie on each other they look like one. If their style asks for
// buildup, that only goes for one line with itself. A stroke with a color of its own lies over those of
// another color that its layer has before it. Depth and ids are those of the nearest line.
// Paint has a body: light from the upper left falls on it once all of it lies there.
//
// Watercolor lies under everything else. It is laid coat by coat, each of which flows and dries before the next,
// and that takes many steps: `cancelled` is asked between them, and the answer is false if it says yes.
//
// If the paper is to be seen, the sheet is laid under all of it.
bool rasterize(const Strokes& strokes, const StyleTable& styles, const pxr::GfRect2i& window, Image* image,
               const std::function<bool()>& cancelled = {});

// Lays the sheet of paper under a picture, lit as the paint is. The picture is opaque after that.
void laySheet(const Paper& paper, const pxr::GfRect2i& window, Image* image);

// How deep the bumps of a sheet are, and how bright it is at a pixel in the light of paint, where a flat one is 1.
float sheetDepth(const Paper& paper);
float sheetLight(const Sheet& sheet, float depth, int x, int y);

}  // namespace usdcc_npr
