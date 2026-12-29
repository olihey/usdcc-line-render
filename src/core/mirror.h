// Flat mirrors: which parts of a scene are one, and what a camera sees in them.
//
// In a flat mirror the camera sees what a second one does, which is the first one mirrored at the mirror's plane.
// With the same projection everything is at the very pixels where the reflection is.
#pragma once

#include "core/boxtree.h"
#include "core/frame.h"
#include "core/mesh.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/vec2d.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec4d.h>

#include <functional>
#include <utility>
#include <vector>

namespace usdcc_npr {

struct Instance;

// A part of a mesh that lies in one plane and faces one way, in one piece or in several.
struct Flat
{
    pxr::GfVec3d normal;
    double area;
    std::vector<pxr::GfVec3f> corners;  // of the convex shape around it
};

// The flat parts of the faces that are wanted, the largest first. Those with little of the area of all of these are
// left out: a curved surface made of triangles has nothing else. Of a mesh with a surface it looks at the faces
// that are flat however fine the triangles are. `steps` gets how often a flat piece was held against a plane or put
// back in order: the work that grows with the mesh, counted and not timed.
std::vector<Flat> findFlats(const Mesh& mesh, const std::function<bool(int face)>& isWanted,
                            size_t* steps = nullptr);

// A Flat in the world.
struct MirrorPart
{
    int instance;
    pxr::GfVec3d normal;
    double area, rounding;
    bool isDoubleSided;
    std::vector<pxr::GfVec3d> corners;
};

MirrorPart placeFlat(const Flat& flat, int instance, const pxr::GfMatrix4d& transform, double rounding,
                     bool isDoubleSided);

// All parts in one plane, which are one mirror whether they touch or not.
struct MirrorPlane
{
    pxr::GfVec3d normal;
    double offset;  // of the points on it along the normal
    double area, rounding;
    std::vector<size_t> parts;
};

// The largest first, and the same for the same parts whatever the camera does.
std::vector<MirrorPlane> findPlanes(const std::vector<MirrorPart>& parts);

// A mirror as a camera sees it.
class Mirror
{
public:
    // False if the camera does not see it: it is behind, or beside the picture. `guard` is how far outside of the
    // window lines are followed, as a part of its size.
    bool look(const MirrorPlane& plane, const std::vector<MirrorPart>& parts, const Frame& frame, double guard);
    // Takes the triangles in the plane that mirror, once they are as fine as the frame needs them. False without any.
    bool addTriangles(const std::vector<Instance>& instances,
                      const std::function<bool(const Instance&, int face)>& isWanted);

    // What the mirrored camera sees.
    Frame reflect(const Frame& frame) const;
    const pxr::GfMatrix4d& view() const { return _view; }
    // Of what there is to see of it, in the frame's normalized coordinates, with a little around it.
    const pxr::GfVec2d& low() const { return _low; }
    const pxr::GfVec2d& high() const { return _high; }
    // The least distance from the camera, as its projection has it. What is in the mirror is further away.
    double nearest() const { return _nearest; }

    // How far a point is in front of the plane, on the camera's side.
    double height(const pxr::GfVec3d& p) const { return pxr::GfDot(_normal, p) - _offset; }
    // Up to this height a thing is on the mirror, as far as rounding can tell. Nothing there hides a line.
    double margin() const { return _margin; }
    // Where the way from a point in front of the mirror to the mirrored camera ends, just before the plane. `eye` is
    // that camera, or for parallel rays the direction to it with w 0.
    pxr::GfVec3d trace(const pxr::GfVec3d& p, const pxr::GfVec4d& eye, double height) const;

    // The triangle that such an end is on, or -1.
    int find(const pxr::GfVec3d& p) const;
    // The parts of the way between two of them that are on the mirror, in order.
    void cover(const pxr::GfVec3d& a, const pxr::GfVec3d& b, std::vector<std::pair<double, double>>* parts) const;

    struct Face
    {
        int instance, triangle;
    };
    const Face& face(int triangle) const { return _faces[size_t(triangle)]; }

private:
    struct Triangle
    {
        pxr::GfVec2d corner[3];  // counterclockwise
        pxr::GfVec2d low, high;
    };

    pxr::GfVec2d _flatten(const pxr::GfVec3d& p) const;
    bool _isWithin(const Triangle& triangle, const pxr::GfVec2d& p) const;
    // Whether `use` is true for a triangle whose box meets this one. It stops there.
    template <class Use>
    bool _visit(const pxr::GfVec2d& low, const pxr::GfVec2d& high, const Use& use) const;

    pxr::GfVec3d _normal{0.0}, _origin{0.0}, _axes[2];
    double _offset = 0.0, _margin = 0.0, _rounding = 0.0, _nearest = 0.0;
    pxr::GfMatrix4d _view{1.0};
    pxr::GfVec2d _low{0.0}, _high{0.0};
    std::vector<int> _instances;  // whose parts face the camera, in order
    std::vector<Triangle> _triangles;
    std::vector<Face> _faces;
    BoxTree _tree;
};

}  // namespace usdcc_npr
