// From the edges of a scene to the visible segments of an image.
#pragma once

#include "core/frame.h"
#include "core/scene.h"

#include <functional>
#include <vector>

namespace ulr {

// The visible pieces of every edge that is a line in this view, in the same order every time.
// Stops early, with false, once `cancelled` says so: it is only called from this thread.
bool findSegments(const Scene& scene, const Frame& frame, const std::function<bool()>& cancelled,
                  std::vector<Segment>* segments);

}  // namespace ulr
