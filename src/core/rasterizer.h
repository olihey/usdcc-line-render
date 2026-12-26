// Anti-aliased segments into an image, on the CPU.
#pragma once

#include "core/frame.h"

#include <vector>

namespace ulr {

// Draws every segment `width` pixels wide with round ends. A pixel's coverage is the largest of
// the lines over it, not their sum: every line has one color, so two that meet or lie on each other
// look like one. Depth and ids are those of the nearest line.
void rasterize(const std::vector<Segment>& segments, float width, const pxr::GfRect2i& window, Image* image);

}  // namespace ulr
