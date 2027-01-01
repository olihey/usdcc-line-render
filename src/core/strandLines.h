// Curves in a picture: wires, and the strands of hair and fur, of which a few stand for all. They are strokes, which go
// the same way as any others from here on.
#pragma once

#include "core/frame.h"
#include "core/scene.h"
#include "core/stroke.h"

#include <functional>

namespace usdcc_npr {

struct StrandStats
{
    size_t prims = 0;    // instances of curves in the picture
    size_t strands = 0;  // all their curves
    size_t drawn = 0;    // those that were looked at for the picture: all of a wire's, and the chosen ones of fur
    size_t strokes = 0;  // what is seen of those
};

// Adds the strokes of the scene's curves, which has to be committed for the frame. They are authored lines, in the
// style of their prim: at least as wide as that where a curve starts, and as wide as the curve says where that is more.
//
// Of many strands a few are chosen: more where the surface they grow on turns away from the camera and where it is
// dark, and hardly any in the light. Every strand has a number of its own and is drawn if that is below the part that
// is wanted where it starts, so one that is drawn stays while that part grows, and the next picture has the same ones.
// The light is that of marks (Settings::markLight).
//
// Surfaces hide strands. So does the coat: how far away the nearest strand is at each pixel, from all strands and not
// only the chosen ones, so that the far side does not show between those. It hides the far end of a strand that
// starts where the surface faces away from the camera, and such a strand that is all behind it. What lies under the
// tips of the others is drawn, as a hand draws a hair down to where it starts.
//
// False when `cancelled` stopped it. It is asked from more than one thread.
bool addStrands(const Scene& scene, const Frame& frame, const std::function<bool()>& cancelled, StyleTable* styles,
                Strokes* strokes, StrandStats* stats);

}  // namespace usdcc_npr
