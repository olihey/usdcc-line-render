// One frame: the stages of the pipeline in order.
#pragma once

#include "core/frame.h"
#include "core/scene.h"

#include <functional>

namespace ulr {

struct RenderStats
{
    size_t instances = 0, segments = 0;
    double seconds = 0.0;
};

// Renders `scene` into `image`. False when `cancelled` stopped it: the image is of no use then.
bool render(Scene& scene, const Frame& frame, const std::function<bool()>& cancelled, Image* image,
            RenderStats* stats);

}  // namespace ulr
