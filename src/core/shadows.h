// Hides lines without rays: finds the part of a line that lies in the shadow each triangle throws
// away from the camera, and takes all of them out. Nothing is sampled, so nothing is too short to
// be seen.
//
// A line on a face must not be hidden by it, and no line may show through a seam. Both are decided
// by how far rounding can have moved the points, which is known for each instance, and never by a
// distance along the way to the camera. Triangles of one mesh share their points, so between them
// there is no gap to close: a contour just beside another face of its own mesh stays.
#pragma once

#include "core/frame.h"
#include "core/scene.h"

#include <pxr/base/gf/vec4d.h>

#include <utility>
#include <vector>

namespace ulr {

class Shadows
{
public:
    // `margin`: how far outside of the frame's window lines are followed, as a part of its size.
    Shadows(const Scene& scene, const Frame& frame, double margin);

    // The visible parts of the way from `a` to `b`, which both are in front of the near plane and
    // within the margin, in order. `ignored` as for Scene::occluded().
    void visible(const pxr::GfVec3d& a, const pxr::GfVec3d& b, int instance, const int ignored[2],
                 std::vector<std::pair<double, double>>* parts) const;

private:
    struct Occluder
    {
        int instance, triangle;
        float minX, minY, maxX, maxY;  // pixels
        float minDepth;
    };

    struct Corner
    {
        pxr::GfVec3d point;
        double w;
    };

    // The triangle's part behind the near plane: up to four corners.
    int _corners(const Instance& instance, int triangle, Corner corners[4]) const;
    bool _hides(const Occluder& occluder, const Corner& a, const Corner& b, int instance, double* from,
                double* to) const;
    pxr::GfVec4d _clip(const pxr::GfVec3d& p) const;
    pxr::GfVec3d _pixel(const pxr::GfVec4d& clip) const;  // and depth, -1 to 1
    int _tileX(double x) const;
    int _tileY(double y) const;

    const Scene& _scene;
    pxr::GfMatrix4d _worldToClip;
    pxr::GfVec4d _eye;  // a point, or for parallel rays the direction to the camera with w 0
    pxr::GfRect2i _window;
    double _originX, _originY;
    int _tilesX, _tilesY;
    std::vector<Occluder> _occluders;
    // The occluders of tile i: _entries from _starts[i] to _starts[i + 1].
    std::vector<size_t> _starts;
    std::vector<uint32_t> _entries;
};

}  // namespace ulr
