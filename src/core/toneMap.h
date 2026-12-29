// What a painter looks at before the first stroke: for each pixel how much smoke is there, how lit it is, how hot and
// how far away. A ray for each pixel adds up what lies along it, which evens out much of what a volume is too rough in.
#pragma once

#include "core/frame.h"
#include "core/shapes.h"
#include "core/volume.h"

#include <pxr/base/gf/matrix4d.h>

#include <functional>

namespace ulr {

class Scene;

// Of the pixels of a frame's image.
struct ToneMap
{
    Field alpha;  // how much of what is behind the smoke it hides, from 0 to 1
    // Of the smoke that is seen, the nearer the more it counts. 0 where there is none.
    Field lit;   // from 0 in its own shadow to 1 in full light
    Field heat;  // from 0 to 1
    Field depth;  // as an image has it. 1 where there is no smoke
    // How much smoke with a density of 1 hides over a length of 1 in the scene: all but exp(-strength) of what is
    // behind it. 0 if there is nothing to see.
    double strength = 0.0;
};

// Looks at a volume that lies in the scene as `toWorld` says, with the frame's camera. The light is that of paint: it
// comes from the upper left, in front of the picture.
//
// Smoke has a `strength` as above. If that is 0 the volume gets one with which its body just hides what is behind it.
// That depends on the volume and on the side it is seen from, not on the size of the picture or how near it is.
//
// Surfaces of `scene`, which has to be committed for the frame, hide the smoke behind them, unless the frame's settings
// say that nothing hides anything. It may be null.
//
// `cancelled` is asked from more than one thread. False if it says yes: the map is of no use then.
bool makeToneMap(const Volume& volume, const pxr::GfMatrix4d& toWorld, const Frame& frame, const Scene* scene,
                 double strength, const std::function<bool()>& cancelled, ToneMap* map);

}  // namespace ulr
