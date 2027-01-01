// A mesh as the line pipeline sees it: triangles that hide lines, and the edges that may become
// lines. Everything here is independent of the camera and built once per change of the mesh.
#pragma once

#include "core/motion.h"
#include "core/style.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/range3d.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/tf/token.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec3i.h>
#include <pxr/base/vt/array.h>
#include <pxr/base/vt/types.h>
#include <pxr/usd/sdf/path.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace usdcc_npr {

// Why an edge may be drawn. An edge has every kind that applies.
enum EdgeKind : uint32_t
{
    kEdgeBorder = 1u << 0,       // one face only
    kEdgeNonManifold = 1u << 1,  // more than two faces
    kEdgePart = 1u << 2,         // between two face subsets
    kEdgeSharp = 1u << 3,        // a subdivision crease
    kEdgeForced = 1u << 4,       // authored: always drawn
    kEdgeConditional = 1u << 5,  // authored: drawn only as a contour
    kEdgeSuppressed = 1u << 6,   // authored: never drawn, whatever else applies
    kEdgeInterior = 1u << 7,     // a diagonal inside one face: drawn only as a contour
    kEdgeAngled = 1u << 8,       // its dihedral angle counts: a crease where it is wide enough
};

struct Edge
{
    int a = 0, b = 0;    // points
    int tri[2] = {-1, -1};
    uint32_t kinds = 0;
    float cosAngle = 1.0f;  // between the normals of its two faces
    bool flipped = false;   // the second triangle winds the other way
};

// Coordinates of a texture on a mesh, by their name. They need not go on from one triangle to the next.
struct TextureCoordinates
{
    pxr::TfToken name;
    std::vector<pxr::GfVec2f> corners;  // three for each triangle
    // For each corner of each face, holes too, in the order the points of its triangles go round it. Only a surface
    // that is refined needs them.
    std::vector<pxr::GfVec2f> faceCorners;
};

// What a mesh says about the fur at each of its points. It goes before what a prim says for all of them, see FurEdits.
// What nothing is said about is empty, or has no flag.
struct FurValues
{
    pxr::VtVec3fArray directions;
    pxr::VtVec3fArray shapes;  // the length, where 0 is bare skin, and the lift
    bool hasLength = false, hasLift = false;

    bool operator==(const FurValues& other) const
    {
        return hasLength == other.hasLength && hasLift == other.hasLift && directions == other.directions &&
               shapes == other.shapes;
    }
};

// What a mesh is built from. Pairs are point indices, two for each edge.
struct MeshInput
{
    pxr::VtVec3fArray points;
    // Where each point is while the mesh is at rest, for marks that stay in place while it bends. Empty if that is where
    // it is now.
    pxr::VtVec3fArray rest;
    FurValues fur;  // one of each for each point
    pxr::VtVec3iArray triangles;
    std::vector<int> triangleFaces;  // the face of each triangle
    // The flat polygon each triangle is a part of, where a face has more than one; may be empty.
    std::vector<int> trianglePolygons;
    std::vector<int> faceParts;      // the subset of each face, -1 for none; may be empty
    std::vector<int> sharpPairs;
    pxr::VtIntArray forcedPairs, conditionalPairs, suppressedPairs;
    // A subdivision surface is smooth across its edges, except where its points are split.
    bool smooth = false;
    // Of a smooth surface, for each point: which way it faces there, or zero where it has a crease or an
    // end. May be empty.
    std::vector<pxr::GfVec3f> normals;
    std::vector<TextureCoordinates> coordinates;  // those that something asks for
    // The names of those that something asks for and the mesh has not. A texture then has one place for all of it.
    std::vector<pxr::TfToken> absentCoordinates;
};

// For each point the first one at the same place, as far as rounding can tell.
std::vector<int> weldPoints(const pxr::GfVec3f* points, size_t count);
// The same for points up to `distance` apart.
std::vector<int> weldPoints(const pxr::GfVec3f* points, size_t count, double distance);

class Surface;

// What says which faces of a mesh are mirrors, where they are flat. Its materials also say which are clear.
struct MirrorSource
{
    std::optional<bool> isMirror;  // decides whatever the materials are
    pxr::SdfPath material;
    // Those of parts of the mesh that have another one, and the part of each face, -1 for none. May be null.
    std::vector<pxr::SdfPath> partMaterials;
    std::shared_ptr<const std::vector<int>> faceParts;
    bool isDoubleSided = false;  // whether the backs of the faces mirror too
};

// Where a mesh is and how it is drawn. No instances hides it.
struct Placement
{
    std::vector<pxr::GfMatrix4d> instances;
    // What styles the instances ask for, and which of these each instance does.
    std::vector<StyleBinding> styles;
    std::vector<int> instanceStyles;
    int primId = -1;
    pxr::TfToken renderTag;
    // What the mesh comes after others by, one after the other. Its own path where there is nothing.
    pxr::SdfPathVector order;
    // Where it was before the frame, or null if it stands still or nothing asks.
    std::shared_ptr<const Motion> motion;
    MirrorSource mirror;
    // How much of what is behind the mesh shows through it, from 0 to 1, whatever its materials are.
    std::optional<float> transmission;
};

// What a mesh is made of: its triangles, and the edges that may become lines. It stays as it is made, so meshes that
// are made from the same input can have one between them. Then what is made for it, such as a tree to trace rays in
// or the places where it runs through itself, is made once for all of them.
class Geometry
{
public:
    // Nothing, with the version 0.
    Geometry() = default;
    // Points at the same place become one, so that a mesh whose exporter split its points along seams still has
    // neighbours there.
    explicit Geometry(const MeshInput& input);

    const std::vector<pxr::GfVec3f>& points() const { return _points; }
    const std::vector<pxr::GfVec3i>& triangles() const { return _triangles; }
    const std::vector<pxr::GfVec3f>& normals() const { return _normals; }
    const pxr::GfVec3i& edgesOf(int triangle) const { return _triangleEdges[size_t(triangle)]; }
    const std::vector<int>& triangleFaces() const { return _triangleFaces; }
    const pxr::GfVec2f* findCoordinates(const pxr::TfToken& name) const;
    // Where the corners of the triangles are at rest, three for each, or empty as in MeshInput. Points that are at one
    // place now need not be at one then.
    const std::vector<pxr::GfVec3f>& restCorners() const { return _restCorners; }
    // As in MeshInput, but three for each triangle, for its corners.
    const FurValues& furCorners() const { return _furCorners; }
    bool lacksCoordinates(const pxr::TfToken& name) const;
    const std::vector<pxr::GfVec3d>& triangleNormals() const { return _triangleNormals; }
    // Which way the surface faces at the corners of its triangles, three for each: even over an edge where it bends
    // little, as if a coarse mesh were round, and that of the triangle beside a sharper one. Those of the input, where
    // it has them. Made by the first who asks, which must not be a part of a parallel loop.
    const std::vector<pxr::GfVec3f>& cornerNormals() const;
    const std::vector<Edge>& edges() const { return _edges; }
    int findEdge(int a, int b) const;
    const pxr::GfVec3d& extent() const { return _extent; }
    const pxr::GfRange3d& bounds() const { return _bounds; }
    uint64_t version() const { return _version; }

private:
    void _markPairs(const int* pairs, size_t count, const std::vector<int>& weld, uint32_t kind);
    std::vector<pxr::GfVec3f> _makeCornerNormals() const;

    std::vector<pxr::GfVec3f> _points;
    std::vector<pxr::GfVec3i> _triangles;
    std::vector<int> _triangleFaces;
    std::vector<TextureCoordinates> _coordinates;
    std::vector<pxr::GfVec3f> _restCorners;
    FurValues _furCorners;
    std::vector<pxr::TfToken> _absentCoordinates;
    std::vector<pxr::GfVec3d> _triangleNormals;  // unit length, by the winding
    std::vector<Edge> _edges;
    size_t _sortedEdges = 0;  // the first ones; those that no face has follow
    pxr::GfVec3d _extent{0.0};
    pxr::GfRange3d _bounds;
    uint64_t _version = 0;
    std::vector<pxr::GfVec3f> _normals;
    std::vector<pxr::GfVec3i> _triangleEdges;
    mutable std::once_flag _hasCornerNormals;
    mutable std::vector<pxr::GfVec3f> _cornerNormals;
};

class Mesh
{
public:
    Mesh();

    // Replaces the geometry by a new one.
    void build(const MeshInput& input);
    // Replaces the geometry by one that another mesh was built with, from the same input. Both have it from then on.
    void setGeometry(std::shared_ptr<const Geometry> geometry);
    // What it is made of. Never null.
    const std::shared_ptr<const Geometry>& geometry() const { return _geometry; }
    // Replaces the geometry by a curved surface. It is built when a frame needs it, at the level that
    // frame needs. A tolerance is for surfaces that adapt.
    void setSurface(std::shared_ptr<const Surface> surface);
    const Surface* surface() const { return _surface.get(); }
    // Whether refine() has something to do.
    bool needsLevel(int level, double tolerance = 0.0) const;
    void refine(int level, double tolerance = 0.0);
    // Three values for each corner of its triangles, from those for each point of its surface's cage. Empty without a cage.
    std::vector<pxr::GfVec3f> carried(const std::vector<pxr::GfVec3f>& ofCage) const;

    const std::vector<pxr::GfVec3f>& points() const { return _geometry->points(); }
    const std::vector<pxr::GfVec3i>& triangles() const { return _geometry->triangles(); }
    // As in MeshInput. Empty if the surface is not smooth.
    const std::vector<pxr::GfVec3f>& normals() const { return _geometry->normals(); }
    // The three edges of a triangle of a mesh with normals, -1 for one it shares with too many others.
    const pxr::GfVec3i& edgesOf(int triangle) const { return _geometry->edgesOf(triangle); }
    const std::vector<int>& triangleFaces() const { return _geometry->triangleFaces(); }
    // Three for each triangle, or null if it has none with this name.
    const pxr::GfVec2f* findCoordinates(const pxr::TfToken& name) const { return _geometry->findCoordinates(name); }
    // See Geometry.
    const std::vector<pxr::GfVec3f>& restCorners() const { return _geometry->restCorners(); }
    const FurValues& furCorners() const { return _geometry->furCorners(); }
    // Whether it was asked for them and has none at all: see MeshInput.
    bool lacksCoordinates(const pxr::TfToken& name) const { return _geometry->lacksCoordinates(name); }
    const std::vector<pxr::GfVec3d>& triangleNormals() const { return _geometry->triangleNormals(); }
    // See Geometry.
    const std::vector<pxr::GfVec3f>& cornerNormals() const { return _geometry->cornerNormals(); }
    // By their points, so in the same order every time.
    const std::vector<Edge>& edges() const { return _geometry->edges(); }
    // The index of the edge between two points of a triangle, or -1.
    int findEdge(int a, int b) const { return _geometry->findEdge(a, b); }
    // The largest coordinate on each axis, without its sign.
    const pxr::GfVec3d& extent() const { return _geometry->extent(); }
    // Around all points.
    const pxr::GfRange3d& bounds() const { return _geometry->bounds(); }
    // Changes with the geometry. Only a mesh with the same geometry has the same.
    uint64_t version() const { return _geometry->version(); }

    // Set by the scene the mesh is in.
    Placement placement;

private:
    std::shared_ptr<const Geometry> _geometry;
    std::shared_ptr<const Surface> _surface;
    int _level = -1;  // of the surface; -1 before it is built
    double _tolerance = 0.0;
};

}  // namespace usdcc_npr
