// Hides lines without rays: finds the part of a line that lies in the shadow each triangle throws
// away from the camera, and takes all of them out. Nothing is sampled, so nothing is too short to
// be seen.
//
// A line on a face must not be hidden by it, and no line may show through a seam. Both are decided
// by how far rounding can have moved the points, which is known for each instance, and never by a
// distance along the way to the camera. Triangles of one mesh share their points, so between them
// there is no gap to close: a contour just beside another face of its own mesh stays.
//
// What is clear hides nothing. It throws a shadow of its own kind, in which a line is seen through it.
#pragma once

#include "core/frame.h"
#include "core/mirror.h"
#include "core/scene.h"

#include <pxr/base/gf/vec4d.h>

#include <utility>
#include <vector>

namespace usdcc_npr {

// A part of a way, and what it is seen through.
struct SightPart
{
    double from, to;
    Sight sight;
};

class Shadows
{
public:
    // `margin`: how far outside of the frame's window lines are followed, as a part of its size.
    // With a mirror the frame is what its mirrored camera sees: nothing behind it hides a line then, and lines are
    // only followed where the mirror is.
    Shadows(const Scene& scene, const Frame& frame, double margin, const Mirror* mirror = nullptr);

    // The visible parts of the way from `a` to `b`, which both are in front of the near plane and
    // within the margin, in order. `faces` as for Scene::occluded().
    void visible(const pxr::GfVec3d& a, const pxr::GfVec3d& b, const Faces& faces,
                 std::vector<std::pair<double, double>>* parts) const;

    // The clear surfaces before the same way: parts in order that make up all of it, and no two that follow each
    // other are seen through the same.
    void covers(const pxr::GfVec3d& a, const pxr::GfVec3d& b, const Faces& faces, std::vector<SightPart>* parts) const;

private:
    struct Occluder
    {
        int instance, triangle;
        float minX, minY, maxX, maxY;  // pixels
        float minDepth;
        // How much shows through it, and above 0 it hides nothing. kByPlace if it has a map.
        float clear;
    };

    struct Corner
    {
        pxr::GfVec3d point;
        double w;
    };

    // The triangle's part behind the near plane, and in front of the mirror: up to five corners.
    static constexpr int kMostCorners = 5;
    int _corners(const Instance& instance, int triangle, Corner corners[kMostCorners]) const;
    bool _hides(const Occluder& occluder, const Corner& a, const Corner& b, const Faces& faces, double* from,
                double* to) const;
    static constexpr float kByPlace = -1.0f;
    // For one with a map that is before the way between two points from `from` to `to`: which parts let how much
    // through, as parts of all of the way.
    void _look(const Occluder& occluder, const pxr::GfVec3d& a, const pxr::GfVec3d& b, double from, double to,
               std::vector<ClearMap::Piece>* pieces) const;
    // Calls `use` with the index of each occluder that may be before the way between two points, once, until it
    // says false. After each tile it calls `next`, which may say false too.
    template <class Use, class Next>
    void _forOccluders(const pxr::GfVec3d& a, const pxr::GfVec3d& b, const Faces& faces, Use&& use, Next&& next) const;
    pxr::GfVec4d _clip(const pxr::GfVec3d& p) const;
    pxr::GfVec3d _pixel(const pxr::GfVec4d& clip) const;  // and depth, -1 to 1
    int _tileX(double x) const;
    int _tileY(double y) const;

    const Scene& _scene;
    const Mirror* _mirror;
    pxr::GfMatrix4d _worldToClip;
    pxr::GfVec4d _eye;  // a point, or for parallel rays the direction to the camera with w 0
    pxr::GfRect2i _window;
    double _originX, _originY;
    int _tilesX, _tilesY;
    std::vector<Occluder> _occluders;
    // The occluders of tile i: _entries from _starts[i] to _starts[i + 1].
    std::vector<size_t> _starts;
    std::vector<uint32_t> _entries;
    bool _hasClear = false;
};

}  // namespace usdcc_npr
