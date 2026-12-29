// Who is smeared, by what, and where the points of a mesh go then.
#pragma once

#include "smear/smear.h"

#include <pxr/base/gf/vec3d.h>
#include <pxr/base/tf/token.h>
#include <pxr/base/vt/array.h>
#include <pxr/base/vt/types.h>
#include <pxr/imaging/hd/dataSource.h>
#include <pxr/imaging/hd/sceneIndex.h>
#include <pxr/usd/sdf/path.h>

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <shared_mutex>
#include <string>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

// In frames from the one that is drawn.
using UsdccSmear_Time = HdSampledDataSource::Time;

// The points of a mesh at a time, smeared, and whether that moved any of them.
struct UsdccSmear_Points
{
    VtVec3fArray points;
    bool isMoved = false;
};

// What has been worked out for a mesh. It holds until something it depends on is new.
struct UsdccSmear_Memory
{
    std::mutex givenMutex;
    std::map<UsdccSmear_Time, VtVec3fArray> given;  // its points as they came in
    std::mutex smearedMutex;
    std::map<UsdccSmear_Time, UsdccSmear_Points> smeared;
};
using UsdccSmear_MemoryPtr = std::shared_ptr<UsdccSmear_Memory>;

// What follows a joint, as one piece that goes one way, over all meshes of a figure. A glove and the fingers in
// it are two meshes and have to lag by the same, or they part.
class UsdccSmear_Piece
{
public:
    // Which way it goes at a time, in the world, and how fast in units a frame. The speed is 0 if it does not move.
    struct Way
    {
        GfVec3d along = GfVec3d(0.0);
        double speed = 0.0;
        double low = 0.0, high = 0.0;  // from its rear to its front along that way
    };

    // A mesh that follows the joint, with how much each of its points does.
    struct Follower
    {
        UsdccSmear_MemoryPtr memory;
        std::vector<float> weights;
        bool isSolid = false;  // some point does by half or more, so the way of the piece is its way too
    };

    explicit UsdccSmear_Piece(std::string const& joint) : joint(joint) {}

    const std::string joint;
    std::mutex mutex;
    // Nothing until someone asks.
    std::optional<std::map<SdfPath, Follower>> followers;
    std::map<UsdccSmear_Time, Way> ways;
};
using UsdccSmear_Pieces = std::vector<std::shared_ptr<UsdccSmear_Piece>>;

// What a prim says about its motion: whether it says anything, whether that is "smear" at the frame, the
// container that has it with the numbers of the smear, and the pieces if it names joints.
struct UsdccSmear_Said
{
    bool is = false;
    bool smears = false;
    HdContainerDataSourceHandle says;
    std::vector<std::string> joints;
    UsdccSmear_Pieces pieces;
};

UsdccSmear_Said UsdccSmear_SaidBy(HdContainerDataSourceHandle const& prim);

// What has to be called new after a change.
struct UsdccSmear_News
{
    // A mesh that hears what a prim above it says now, with whether it was smeared before and is after.
    struct Heard
    {
        SdfPath mesh;
        bool was = false, is = false;
    };
    std::vector<Heard> heard;
    bool hasOtherJoints = false;
    // Meshes that share a piece with what has changed.
    std::set<SdfPath> sharing;
};

// The prims that say how they move, and the meshes of the scene. A mesh goes by the nearest such prim at or above
// it: its figure. Renderers ask on many threads. The scene tells of changes on one, and not while they ask.
//
// What the filter hands out shares this, and Hydra throws such things away on a thread of its own, some time after
// the filter is gone. So this keeps no scene alive: the last one to let go of a scene takes it down, with all
// before it up to the stage, and that is for the one who made it. Nobody asks for points once the filter is gone.
class UsdccSmear_Figures
{
public:
    // The scene before the filter, and the same with the points worked out that a skeleton or blend shapes
    // compute. A render delegate would run that computation. Here it runs before, at any time asked for. Whoever
    // makes this keeps both.
    UsdccSmear_Figures(HdSceneIndexBasePtr const& input, HdSceneIndexBasePtr const& computed);

    // Whether any prim says anything.
    bool any() const { return _any.load(std::memory_order_acquire); }
    bool isSmeared(SdfPath const& mesh) const;

    // A mesh with points of its own, also where a skeleton or blend shapes compute them. Nothing for one that is
    // drawn many times: a smear belongs to one of them at one place.
    HdContainerDataSourceHandle posed(SdfPath const& mesh, HdContainerDataSourceHandle const& prim) const;

    // The points of a smeared mesh. Nothing if it is not smeared, or has none.
    std::optional<UsdccSmear_Points> pointsOf(SdfPath const& mesh, UsdccSmear_Time time) const;

    // The scene has changed. What was worked out and does not hold any more is thrown away.
    //
    // A prim is new, or another one than before.
    UsdccSmear_News add(SdfPath const& path, bool isMesh, UsdccSmear_Said const& now);
    // A prim says something else than before, or nothing any more.
    UsdccSmear_News say(SdfPath const& path, UsdccSmear_Said const& now);
    // A prim is gone, with all below it.
    UsdccSmear_News forget(SdfPath const& path);
    // The points, the place or the faces of a mesh are new, or how it is bound to its joints.
    UsdccSmear_News change(SdfPath const& mesh, bool isBinding);
    // The mesh is to be worked out again.
    void renew(SdfPath const& mesh);

private:
    using Said = UsdccSmear_Said;
    using Piece = UsdccSmear_Piece;

    // The prim that a mesh goes by.
    std::map<SdfPath, Said>::const_iterator _nearest(SdfPath const& path) const;
    std::vector<SdfPath> _hearing(SdfPath const& path) const;
    UsdccSmear_News _say(SdfPath const& path, Said now);
    // Throws away the pieces of a figure, and tells which meshes went by them.
    static void _drop(UsdccSmear_Pieces const& pieces, UsdccSmear_News* news);

    std::vector<GfVec3d> _placesOf(SdfPath const& mesh, UsdccSmear_Memory& memory, UsdccSmear_Time time) const;
    VtVec3fArray _givenOf(HdContainerDataSourceHandle const& posed, UsdccSmear_Memory& memory, UsdccSmear_Time time,
                          bool isKept) const;
    // What follows the joint of a piece. To be called with the piece locked.
    void _gather(SdfPath const& figure, Piece& piece) const;
    Piece::Way _wayOf(Piece& piece, UsdccSmear_Time time) const;
    UsdccSmear_Points _smear(SdfPath const& mesh, SdfPath const& figure, Said const& said, UsdccSmear_Memory& memory,
                             HdContainerDataSourceHandle const& posed, UsdccSmear_Time time) const;

    // A mesh as it came in. Nothing once the scene is gone.
    HdContainerDataSourceHandle _given(SdfPath const& mesh) const;

    HdSceneIndexBasePtr const _input, _computed;
    mutable std::shared_mutex _mutex;
    std::atomic<bool> _any{false};
    std::map<SdfPath, Said> _said;
    std::map<SdfPath, UsdccSmear_MemoryPtr> _meshes;
};

PXR_NAMESPACE_CLOSE_SCOPE
