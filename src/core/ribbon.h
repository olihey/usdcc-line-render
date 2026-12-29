// The border of a line whose width changes, for files that only know lines of one width.
#pragma once

#include "core/curve.h"

#include <vector>

namespace usdcc_npr {

// The width of a line at a distance along it. Distances never fall.
struct WidthAt
{
    double distance, width;
};

// Closed curves that together cover what a line along `line` covers. They all turn the same way round, so
// the nonzero rule fills them, overlaps too. `line` runs through the distances of `widths` from the first
// to the last, and the curves are up to `tolerance` off. An end is round unless it is flat.
std::vector<std::vector<Bezier>> findRibbon(const std::vector<Bezier>& line, const std::vector<WidthAt>& widths,
                                            bool flatStart, bool flatEnd, double tolerance);

}  // namespace usdcc_npr
