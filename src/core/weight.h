// The weight of a line: how its width follows the distance from the camera and the shape of what it is on.
#pragma once

#include "core/stroke.h"

#include <vector>

namespace usdcc_npr {

// Sets the width of each point of one stroke, whose distances count from 0, and adds points where the width
// changes between them. What is left of it, the `part` of a point, stays so. `middle` is how far the camera is from the middle of the scene, or 0 where a distance
// means nothing, as without a perspective.
void weighLine(const LineStyle& style, double middle, bool isClosed, std::vector<StrokePoint>* points);

}  // namespace usdcc_npr
