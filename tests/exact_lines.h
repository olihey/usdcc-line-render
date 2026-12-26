// The visible lines of a scene, by exact arithmetic: what a picture of it has to show.
//
// Points are snapped to a grid and all decisions are made in whole numbers, so nothing here has a
// tolerance, and nothing is shared with the renderer. It is slow, every line against every
// triangle, and it knows only what the corpus needs: meshes with flat, convex faces and no
// subdivision, and no authored edges.
//
// A point of a line is hidden when a triangle crosses the way to the camera strictly before it. The
// triangle's border counts as part of it, so no ray gets through a seam. One that contains the way,
// seen edge-on, hides nothing.
#pragma once

#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec3i.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/camera.h>

#include <string>
#include <vector>

namespace exact {

struct Line
{
    pxr::GfVec3d a, b;  // in the stage's space
};

struct Result
{
    std::vector<Line> visible;
    std::vector<Line> all;  // before hiding any
    size_t triangles = 0;
    std::string error;  // empty when the result is good
};

// `creaseAngle` in degrees, as the renderer's setting.
Result visibleLines(const pxr::UsdStageRefPtr& stage, const pxr::UsdGeomCamera& camera, double creaseAngle);

}  // namespace exact
