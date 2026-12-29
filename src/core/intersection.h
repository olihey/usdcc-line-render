// Where surfaces run through each other: lines that no mesh has an edge for. They depend on the
// scene alone, so they are kept until something moves.
//
// Two surfaces that lie to each other as two others do, with the same geometry, have the same lines. They are
// found once, in the space of the first of the two, so a group that moves as one keeps them too.
//
// Surfaces that only touch have no such line. Whether they do is decided as for visibility: by how
// far rounding can have moved the points.
#pragma once

#include "core/boxtree.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/vec3d.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>

namespace usdcc_npr {

class Mesh;
struct Instance;

// A straight piece, on one triangle of each of the two surfaces.
struct Crossing
{
    int point[2];
    int triangle[2];
    // The edge of either mesh that it lies along, or -1.
    int edge[2];
};

struct Crossings
{
    std::vector<pxr::GfVec3d> points;
    std::vector<Crossing> pieces;
};

// Two instances that run through each other. Or one that does so with itself: then both are the same one.
struct Meeting
{
    int instance[2];
    std::shared_ptr<const Crossings> crossings;  // never without a piece
    // Whether the points are in the space of the first one's mesh, and not in the scene's.
    bool isInMesh = false;
};

class Intersections
{
public:
    // Brings meetings() up to date for the instances that are `wanted`. False when `cancelled`
    // stopped it, which is only called from this thread.
    bool update(const std::vector<Instance>& instances, const std::vector<char>& wanted,
                const std::function<bool()>& cancelled);

    // In the order of their instances.
    const std::vector<Meeting>& meetings() const { return _meetings; }

private:
    // One surface, or a pair of them. One with itself has no second, and is not placed. Of a pair the first is not
    // placed and the second is where it is as seen from the first, in steps. Or both are where they are in the
    // scene, if the first is placed in a way that keeps no distances.
    struct Key
    {
        uint64_t version[2];
        pxr::GfMatrix4d transform[2];
        bool operator==(const Key& other) const;
    };
    struct KeyHash
    {
        size_t operator()(const Key& key) const;
    };
    struct Placed
    {
        uint64_t version;
        pxr::GfMatrix4d transform;
        bool wanted;
        bool operator==(const Placed& other) const;
    };

    std::vector<Placed> _placed;  // what _meetings are of
    std::vector<Meeting> _meetings;
    std::unordered_map<Key, std::shared_ptr<const Crossings>, KeyHash> _known;
    std::map<uint64_t, std::shared_ptr<const BoxTree>> _trees;  // by the version of the mesh
};

}  // namespace usdcc_npr
