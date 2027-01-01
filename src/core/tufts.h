// Fur on meshes that have no groom: strokes that are made up on the skin, from the direction and the length of the fur
// there. They are strokes, which go the same way as any others from here on.
#pragma once

#include "core/frame.h"
#include "core/scene.h"
#include "core/stroke.h"

#include <functional>

namespace usdcc_npr {

struct TuftStats
{
    size_t instances = 0;  // those with fur
    size_t tufts = 0;      // the places that were chosen
    size_t strokes = 0;    // what is seen of those
};

// Adds the tufts of the instances that ask for them (see FurEdits), of a scene that has to be committed for the frame. They
// are authored lines in the style of their mesh, with what the style of the pen says over that.
//
// How many there are is the same question as for strands: see strandLines.h. Here the skin is known, and it hides what is
// behind it, so there is no coat.
//
// A place for a tuft is where a line meets the surface, out of a grid of lines along each axis of the object at rest. So
// it stays where it is on the object when the camera moves, when the mesh bends, and when a curved surface gets finer
// triangles. There are grids of every fineness, each with four times as many lines as the one before. A place is drawn if
// that many are wanted there, so those that are drawn stay while more are wanted.
//
// False when `cancelled` stopped it. It is asked from more than one thread.
bool addTufts(const Scene& scene, const Frame& frame, const std::function<bool()>& cancelled, StyleTable* styles,
              Strokes* strokes, TuftStats* stats);

}  // namespace usdcc_npr
