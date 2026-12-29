// Lines as a hand draws them: with a changing width, ends that get thin, gaps and wobble.
#pragma once

#include "core/stroke.h"

namespace usdcc_npr {

// Draws the strokes whose style asks for it (see LineStyle) as a hand would: each becomes one stroke or
// more, with points close enough to each other to follow the hand. The others stay as they are. This
// comes after joinEnds() and before cutDashes().
//
// Wobble and pressure come from a noise that fills the space around each object, so a point of an object
// is always moved the same way: lines stay closed where they meet, and nothing jumps when a part of a line
// gets hidden or the camera moves. The noise is as fine as the picture needs: `pixel` is the size of a
// pixel at a distance of 1 from the camera, or at any distance without a perspective. For `middle` see
// weighLine().
void drawByHand(const StyleTable& styles, double pixel, double middle, Strokes* strokes);

}  // namespace usdcc_npr
