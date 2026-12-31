// The points of subdivision surfaces, by OpenSubdiv's rules. Its own PrimvarRefiner makes them one after the other, and
// the limits of all that a level has. This has the same results to the last bit, but threads share the work, and only
// the limits that are asked for are made.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/gf/vec3d.h>

#include <opensubdiv/far/topologyRefiner.h>

#include <cstddef>
#include <functional>

namespace usdcc_npr {

// The points of `level`, which is 1 or more, from those of the level before. `to` has room for all of them.
void refinePoints(const OpenSubdiv::Far::TopologyRefiner& refiner, int level, const pxr::GfVec3d* from,
                  pxr::GfVec3d* to);

// Where some points of the last level end up on the surface, and two directions along it there. `points` are all of
// that level, and `wanted` says which of them. Calls use(i, place, alongU, alongV) for each wanted[i], from many
// threads.
void findLimits(const OpenSubdiv::Far::TopologyRefiner& refiner, const pxr::GfVec3d* points, const int* wanted,
                size_t count,
                const std::function<void(size_t, const pxr::GfVec3d&, const pxr::GfVec3d&, const pxr::GfVec3d&)>& use);

}  // namespace usdcc_npr
