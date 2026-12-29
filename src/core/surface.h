// Curved surfaces: what they are exactly, and triangles for them as fine as a picture needs.
#pragma once

#include "core/mesh.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/range3d.h>

namespace usdcc_npr {

class Surface
{
public:
    virtual ~Surface() = default;

    // Encloses the surface, in its own space as everything here.
    virtual pxr::GfRange3d bounds() const = 0;
    // How far the triangles of a level may be from the surface. Each level has about a quarter of the
    // error of the one before, and four times the triangles. Only one thread at a time may ask a surface.
    virtual double error(int level) const = 0;
    virtual int finestLevel() const = 0;
    // A surface that adapts is coarser than `level` wherever it stays within `tolerance` like that. With a
    // tolerance of 0 it is equally fine everywhere.
    virtual bool adapts() const { return false; }
    virtual MeshInput tessellate(int level, double tolerance = 0.0) const = 0;
    // The faces that are flat, as triangles in the same plane at every level. They may reach further there.
    virtual MeshInput flatFaces() const = 0;
};

// A sphere, cylinder, cone or capsule: a profile turned around an axis.
class RoundShape final : public Surface
{
public:
    enum class Kind
    {
        kSphere,
        kCylinder,  // also a cone, with a radius of 0 at the top
        kCapsule,   // the height is that between the centers of its two half spheres
    };

    // `axis` is 0 to 2 for x to z, and points from the bottom to the top.
    RoundShape(Kind kind, int axis, double height, double bottomRadius, double topRadius);
    bool operator==(const RoundShape& other) const;

    pxr::GfRange3d bounds() const override;
    double error(int level) const override;
    int finestLevel() const override { return 7; }
    // The face of a triangle is 0, or on a cylinder 1 at the bottom and 2 at the top.
    MeshInput tessellate(int level, double tolerance = 0.0) const override;
    MeshInput flatFaces() const override;

private:
    Kind _kind;
    int _axis;
    double _height, _bottomRadius, _topRadius;
};

}  // namespace usdcc_npr
