// From the edges of a scene to the segments of an image.
#pragma once

#include "core/frame.h"
#include "core/scene.h"
#include "core/stroke.h"

#include <functional>
#include <vector>

namespace usdcc_npr {

// The pieces of every edge that is a line in this view, and of every line where surfaces meet, visible
// or hidden, whose style leaves a mark. In the same order every time, and one group after the other.
// `styleBases` is the first style of each of the scene's instances. Stops early, with false, once
// `cancelled` says so: it is only called from this thread.
bool findSegments(const Scene& scene, const Frame& frame, const StyleTable& styles,
                  const std::vector<int>& styleBases, const std::function<bool()>& cancelled,
                  std::vector<Segment>* segments);

}  // namespace usdcc_npr
