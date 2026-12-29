// Round lines in place of the coarse polygons that stand for them.
#pragma once

#include "core/stroke.h"

namespace usdcc_npr {

// Bends the pieces of each stroke between the points where it is Round, such as the rim of a cylinder with
// a few sides. It gets more points between those it has, `tolerance` pixels from a curve at most. A rim follows an
// arc in space, so it is round from every side, and its own points stay where they are. Those of an outline move a
// little to make it bend evenly. A stroke that is as smooth already stays as it is.
//
// The straight outline of a cylinder goes from one corner of its rims to another. It is moved to where it touches
// the rims now that they are round, and a rim that ends at it ends there too. A line that ends at a piece that was
// straight, as it goes behind something there, ends at the curve.
void roundLines(double tolerance, Strokes* strokes);

}  // namespace usdcc_npr
