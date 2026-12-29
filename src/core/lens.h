// Depth of field: the lines of a picture, as blurred as the lens of a camera makes what they are on.
#pragma once

#include "core/frame.h"
#include "core/scene.h"

#include <functional>

namespace usdcc_npr {

// Whether a frame's lens blurs anything: it needs a perspective, an open lens and a distance it is focused on.
bool hasBlur(const Frame& frame);

// How far the lens spreads a point at that distance from the camera to each side, in pixels.
double blurAt(const Frame& frame, double distance);

// Spreads the color of each pixel over the disc that the lens makes of a point as far away as the line there.
// `depth` must still be the one of the lines themselves. It stays as it is and so do the ids: they are where a line
// would be without a lens. Nearer lines cover those behind them.
//
// Where a surface of `scene` that is less blurred lies in front of a line, it cuts the blur of the line off. Without a
// scene nothing does.
//
// What a lens would spread into the picture from beyond its borders is not known. The picture counts as mirrored
// there, so a line that leaves it does not fade.
//
// False when `cancelled` stopped it: the image is of no use then.
bool blurLines(const Frame& frame, const Scene* scene, const std::function<bool()>& cancelled, Image* image);

}  // namespace usdcc_npr
