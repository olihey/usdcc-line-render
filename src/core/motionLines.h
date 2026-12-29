// Motion in a still picture: what moves leaves lines behind it along its way, or its outline again where it
// was. Both follow where the scene says its meshes were at the times before the frame.
#pragma once

#include "core/frame.h"
#include "core/scene.h"
#include "core/stroke.h"

#include <functional>
#include <vector>

namespace usdcc_npr {

struct MotionStats
{
    size_t lines = 0;      // pieces of motion lines
    size_t multiples = 0;  // meshes that are drawn again
    size_t cut = 0;        // outlines that lines stand for
};

// Adds to the strokes of a picture what the frame's settings and the meshes' motion ask for. `styleBases` is the
// first style of each of the scene's instances, as of its last commit(). Multiples are see-through: they hide
// nothing, so that the picture can lie over one of the surfaces that has none of them; but what is before them
// hides them. So the scene is searched once more for those of each time, with them in it, and is as it was
// afterwards. False when `cancelled` stopped it.
bool drawMotion(Scene& scene, const Frame& frame, const std::vector<int>& styleBases,
                const std::function<bool()>& cancelled, StyleTable* styles, Strokes* strokes, MotionStats* stats);

}  // namespace usdcc_npr
