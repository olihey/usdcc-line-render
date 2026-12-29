// Cuts the faces of a mesh into triangles.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec3i.h>
#include <pxr/base/vt/array.h>

#include <vector>

namespace usdcc_npr {

// The faces of a mesh as it comes: each has a run of `indices` as long as its entry in `counts` says.
struct Polygons
{
    pxr::VtIntArray counts, indices;
    pxr::VtIntArray holes;   // faces that are not there
    bool leftHanded = false;  // whose faces go round the other way
};

// Every side of a face becomes the side of a triangle, also where some of its points lie on a line, and
// a face with a bay stays out of it. `faces` becomes the face of each triangle, and `corners`, if it is not null, where
// in the indices of all faces its three points are.
void triangulate(const Polygons& polygons, const pxr::VtVec3fArray& points, pxr::VtVec3iArray* triangles,
                 std::vector<int>* faces, std::vector<pxr::GfVec3i>* corners = nullptr);

}  // namespace usdcc_npr
