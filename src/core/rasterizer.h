// Anti-aliased strokes into an image, on the CPU.
#pragma once

#include "core/frame.h"
#include "core/stroke.h"

namespace ulr {

// Draws every stroke with round corners, and with round or square ends. Hidden lines are drawn
// first, then one type after the other, each over what is there. Among lines that follow each other
// in that order and have one color and opacity, a pixel's coverage is the largest of the lines over
// it, not their sum: where they meet or lie on each other they look like one. If their style asks for
// buildup, that only goes for one line with itself. Depth and ids are those of the nearest line.
// Paint has a body: light from the upper left falls on it once all of it lies there.
void rasterize(const Strokes& strokes, const StyleTable& styles, const pxr::GfRect2i& window, Image* image);

// Lays the sheet of paper under a picture, lit as the paint is. The picture is opaque after that.
void laySheet(const Paper& paper, const pxr::GfRect2i& window, Image* image);

}  // namespace ulr
