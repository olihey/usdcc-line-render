// Paint that an airbrush or a spray can blows on the picture: a mist that gets thinner to the sides, and drops.
// It does not touch the paper, so it does not feel it.
#pragma once

#include "core/style.h"

#include <cstdint>

namespace usdcc_npr {

// How much of the mist arrives at some distance from the middle of a line that is 2 * `half` pixels wide: 1 where it
// is densest.
double mistAt(const Spray& spray, double distance, double half);

// How much of a pixel is hidden where that much of the mist arrives. The drops are the same for all of a stroke with
// that key, and larger from a wide jet: `usual` is the width of its style. `scale` is how many pixels each of the
// reference's is (see StyleTable::scale()): the smallest drops are that much larger.
double hiddenAt(const Spray& spray, double mist, int x, int y, double usual, uint32_t key, double scale = 1.0);

// The mean opacity over the width of a line, for a file that can't have a soft border.
double sprayTone(const Spray& spray);

}  // namespace usdcc_npr
