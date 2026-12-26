// What to render, and what comes out of it.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/rect2i.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/tf/token.h>

#include <vector>

namespace ulr {

// How to tell which parts of a line are hidden. Neither lets a face hide a line that lies on it, as
// far as rounding can tell.
enum class Visibility
{
    // Rays to the camera from points along a line.
    kRounding,
    // Every triangle's shadow is cut out of the line: no rays, no samples. Slower, and the same at any
    // resolution.
    kClip,
};

struct Settings
{
    float width = 1.5f;                       // pixels
    pxr::GfVec3f color = pxr::GfVec3f(0.0f);  // linear
    float creaseAngle = 30.0f;                // degrees between two faces' normals
    bool hideOccluded = true;                 // hidden line removal
    Visibility visibility = Visibility::kRounding;
};

struct Frame
{
    pxr::GfMatrix4d view = pxr::GfMatrix4d(1.0);
    pxr::GfMatrix4d projection = pxr::GfMatrix4d(1.0);
    int width = 0, height = 0;  // of the image
    // The pixels the projection covers. Rows count from the bottom.
    pxr::GfRect2i window;
    pxr::TfTokenVector renderTags;
    Settings settings;
};

// A visible piece of a line, in pixels.
struct Segment
{
    pxr::GfVec2f p[2];
    float depth[2];  // 0 at the near plane, 1 at the far plane
    int primId, instanceId, elementId;
};

// Rows from the bottom, as Hydra's buffers have them.
struct Image
{
    int width = 0, height = 0;
    std::vector<float> coverage;
    // Of the nearest line at a pixel; ids are -1 and the depth is 1 where there is none.
    std::vector<float> depth;
    std::vector<int> primId, instanceId, elementId;

    void reset(int newWidth, int newHeight)
    {
        width = newWidth;
        height = newHeight;
        const size_t pixels = size_t(width) * size_t(height);
        coverage.assign(pixels, 0.0f);
        depth.assign(pixels, 1.0f);
        primId.assign(pixels, -1);
        instanceId.assign(pixels, -1);
        elementId.assign(pixels, -1);
    }
};

}  // namespace ulr
