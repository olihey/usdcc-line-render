// The borders of what a texture cuts out of a mesh, as lines on it, and where the mesh's own lines still have a
// surface.
#pragma once

#include "core/clearMap.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/vec3d.h>

#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace usdcc_npr {

class Mesh;
struct ClearPart;
struct Faces;
struct Instance;

// Lines that no mesh has an edge for, in the space of the mesh.
struct CutLines
{
    struct Piece
    {
        int point[2];
        // The triangle that is there on one side of it. Along an edge of the mesh also the one on its other side,
        // where there is a hole, and else -1.
        int triangle[2];
        int edge;  // the one of the mesh that it lies along, or -1
    };
    std::vector<pxr::GfVec3d> points;
    std::vector<Piece> pieces;
};

// With what a map is looked at: its level, and see ClearMap::trace() for the other number.
struct CutLevel
{
    int level = 0, detail = 0;
    bool operator<(const CutLevel& other) const
    {
        return level != other.level ? level < other.level : detail < other.detail;
    }
};

// The one a part of an instance is seen with.
CutLevel cutLevelOf(const Instance& instance, const ClearPart& part);

// The borders on a mesh. `partOf` gives the part of a triangle if that is cut out, or null, and the level of its map.
CutLines findCutLines(const Mesh& mesh, const std::function<const ClearPart*(int triangle, CutLevel* level)>& partOf);

// What two lists of parts of the same way have in common. Both are in order.
void intersect(const std::vector<std::pair<double, double>>& other, std::vector<std::pair<double, double>>* parts);

// Of a straight way over a triangle of each of two surfaces that meet there: the parts where both are there. True if
// that is all of it, and then `parts` stays as it is.
bool findCrossing(const std::vector<Instance>& instances, const Faces& faces, const pxr::GfVec3d& a,
                  const pxr::GfVec3d& b, std::vector<std::pair<double, double>>* parts);
// Of an edge of a mesh: the parts where one of its triangles is there. True for all of it.
bool findEdge(const Instance& instance, const int points[2], const int triangles[2],
              std::vector<std::pair<double, double>>* parts);

}  // namespace usdcc_npr
