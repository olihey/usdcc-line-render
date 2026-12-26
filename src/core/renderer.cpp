#include "core/renderer.h"

#include "core/rasterizer.h"
#include "core/visibility.h"

#include <chrono>

namespace ulr {

bool render(Scene& scene, const Frame& frame, const std::function<bool()>& cancelled, Image* image,
            RenderStats* stats)
{
    const auto start = std::chrono::steady_clock::now();
    image->reset(frame.width, frame.height);
    scene.commit(frame.renderTags);
    std::vector<Segment> segments;
    if (!findSegments(scene, frame, cancelled, &segments))
        return false;
    rasterize(segments, frame.settings.width, frame.window, image);
    stats->instances = scene.instances().size();
    stats->segments = segments.size();
    stats->seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return true;
}

}  // namespace ulr
