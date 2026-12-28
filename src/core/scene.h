// The meshes of a scene and the ray tracing structure over them. Surfaces are never drawn:
// they are here because they hide lines.
#pragma once

#include "core/frame.h"
#include "core/intersection.h"
#include "core/mesh.h"
#include "core/mirror.h"

#include <embree4/rtcore.h>

#include <pxr/base/gf/range3d.h>
#include <pxr/usd/sdf/path.h>

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ulr {

// How many times the bound of the rounding still counts as rounding. The bound adds up the errors
// of one point; a plane goes through three.
constexpr double kRoundingSafety = 2.0;

// One placed mesh.
struct Instance
{
    const Mesh* mesh = nullptr;
    pxr::GfMatrix4d transform;
    int index = 0;  // among the instances of its mesh
    // How far a point may be from where it was meant to be, by the rounding of floats alone.
    double rounding = 0.0;
    int styles = 0;  // of its mesh's
    // How much of what is behind them the parts of its mesh let through, the faces without a part first. Null if
    // all of it hides what is behind.
    const std::vector<float>* clear = nullptr;
};

// How much of what is behind a triangle shows through it. 0 hides it.
inline float clearOf(const Instance& instance, int triangle)
{
    if (!instance.clear)
        return 0.0f;
    const MirrorSource& source = instance.mesh->placement.mirror;
    const int face = instance.mesh->triangleFaces()[size_t(triangle)];
    const bool isPart = source.faceParts && face >= 0 && size_t(face) < source.faceParts->size();
    const size_t part = isPart ? size_t((*source.faceParts)[size_t(face)] + 1) : 0;
    return part < instance.clear->size() ? (*instance.clear)[part] : 0.0f;
}

// Whether a ray meets two planes at one place, as far as a rounding of the points tells: two triangles of one
// surface that it meets at once, where they touch. `onFirst` and `onSecond` are where it meets each.
bool isSameCrossing(const pxr::GfVec3d& onFirst, const pxr::GfVec3d& firstNormal, const pxr::GfVec3d& onSecond,
                    const pxr::GfVec3d& secondNormal, double rounding);

// What a place is seen through from another one.
struct Sight
{
    bool isHidden = false;  // by something that is not clear
    int panes = 0;          // the clear surfaces on the way. One that the way meets where two of its triangles touch is one
    float through = 1.0f;   // what all of them let through of what is behind
};

// The rounding of an instance of a mesh.
double roundingOf(const Mesh& mesh, const pxr::GfMatrix4d& transform);
// The same for anything with points within these bounds.
double roundingOf(const pxr::GfRange3d& bounds, const pxr::GfMatrix4d& transform);

// How far outside of a frame's window lines are followed, as a part of its size: what is cut off there must not show.
constexpr double kGuard = 1.1;

// The triangles a line lies on, which can't hide it: the two at an edge of a mesh, or one of each of
// two surfaces that meet. -1 where there is none.
struct Faces
{
    int instance[2];
    int triangle[2];
};

class Scene
{
public:
    Scene();
    ~Scene();
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    // From any thread, also while the scene is drawn: nothing changes before applyEdits(). From then on
    // the mesh is the scene's. The caller makes a new one to change its geometry, and gives the same one
    // again to place it anew.
    void setMesh(const pxr::SdfPath& id, std::shared_ptr<Mesh> mesh, Placement placement);
    void removeMesh(const pxr::SdfPath& id);
    void setStyle(const pxr::SdfPath& id, const StyleEdits& style);
    void removeStyle(const pxr::SdfPath& id);
    // Whether what has a material is a mirror where it is flat. Without a word it is none.
    void setMirrorMaterial(const pxr::SdfPath& id, bool isMirror);
    // How much of what is behind a material shows through it, from 0 to 1. Without a word it is nothing.
    void setClearMaterial(const pxr::SdfPath& id, float transmission);
    // Only while nothing draws the scene.
    void applyEdits();
    // Meshes that are in the scene on top of its own, after them, from the next commit() on and until others
    // are given. Each has its placement. Only from the thread that draws the scene.
    void setExtras(std::vector<std::shared_ptr<Mesh>> meshes);

    // Brings the instances and the ray tracing structure up to date: meshes with one of the frame's
    // render tags, or all of them when it has none, and curved surfaces as fine as the frame needs.
    // False when `cancelled` stopped it.
    bool commit(const Frame& frame, const std::function<bool()>& cancelled);

    // As of the last commit(), in the order that the meshes' placements ask for.
    const std::vector<Instance>& instances() const { return _instances; }
    // Around all of them, as of the same. Empty without any.
    pxr::GfRange3d bounds() const;
    // How many meshes the last commit() had to build.
    size_t builtCount() const { return _builtCount; }
    // The mirrors that the frame's camera sees, if it asks for lines in them.
    const std::vector<Mirror>& mirrors() const { return _mirrors; }
    // Something to say about the mirrors that are too many for the frame's settings, or nothing.
    const std::string& leftOutMirrors() const { return _leftOutMirrors; }
    // Whether any surface is clear, as of the last commit(). None is unless the frame asks for the lines behind them:
    // without that they hide as all others do.
    bool hasClear() const { return _hasClear; }

    // Finds where the instances that are `wanted` run through each other and through themselves, as of
    // the last commit(). False when `cancelled` stopped it.
    bool intersect(const std::vector<char>& wanted, const std::function<bool()>& cancelled)
    {
        return _intersections.update(_instances, wanted, cancelled);
    }
    // As of the last intersect().
    const std::vector<Meeting>& meetings() const { return _intersections.meetings(); }

    // Null when there is no such style.
    const StyleEdits* findStyle(const pxr::SdfPath& id) const;

    // Whether something lies between `from`, a point on `faces`, and `to`. Those don't count, nor do
    // triangles in whose plane `from` lies, as far as rounding can tell, nor does what is clear.
    bool occluded(const pxr::GfVec3d& from, const pxr::GfVec3d& to, const Faces& faces) const;
    // The same, with the clear surfaces on the way.
    Sight sight(const pxr::GfVec3d& from, const pxr::GfVec3d& to, const Faces& faces) const;
    // Which part of the way from one place to another is free of surfaces that are not clear. 1 is all of it.
    double firstHit(const pxr::GfVec3d& from, const pxr::GfVec3d& to) const;

private:
    struct Entry
    {
        std::shared_ptr<Mesh> mesh;
        RTCScene bvh = nullptr;
        uint64_t builtVersion = 0;
        pxr::SdfPathVector order;  // as its placement says
        pxr::SdfPath id;
        // Its flat parts that mirror, as far as they are known: of which geometry, and which of its parts.
        std::shared_ptr<const Mesh> flatsOf;
        std::vector<char> flatParts;
        std::vector<Flat> flats;
        std::vector<float> clear;  // see Instance
    };

    struct MeshEdit
    {
        std::shared_ptr<Mesh> mesh;  // null to remove it
        Placement placement;
    };

    void _buildMesh(Entry& entry);
    // Whether something that is not clear lies on a way, as for occluded(), and what is clear there if `sight` is
    // not null.
    bool _trace(const pxr::GfVec3d& from, const pxr::GfVec3d& to, const Faces& faces, Sight* sight) const;
    void _sortMeshes();
    // Whether a mesh's parts mirror: the faces without a part first. Empty if none does.
    std::vector<char> _mirrorParts(const Placement& placement) const;
    // Finds what the frame's camera sees of the mirrors among these meshes, without their triangles.
    void _findMirrors(const std::vector<Entry*>& shown, const Frame& frame);
    // Says which parts of these meshes are clear, if the frame asks for the lines behind them.
    void _findClear(const std::vector<Entry*>& shown, const Frame& frame);

    RTCDevice _device = nullptr;
    RTCScene _top = nullptr;
    std::mutex _editMutex;
    std::map<pxr::SdfPath, MeshEdit> _meshEdits;
    std::map<pxr::SdfPath, std::optional<StyleEdits>> _styleEdits;  // none to remove it
    std::map<pxr::SdfPath, Entry> _meshes;
    std::vector<Entry*> _sorted;  // the same ones
    std::vector<Entry> _extras;
    std::map<pxr::SdfPath, StyleEdits> _styles;
    std::map<pxr::SdfPath, bool> _materialEdits;
    std::set<pxr::SdfPath> _mirrorMaterials;
    std::map<pxr::SdfPath, float> _clearEdits, _clearMaterials;
    bool _hasClear = false;
    std::vector<Mirror> _mirrors;
    std::string _leftOutMirrors;
    std::vector<Instance> _instances;
    size_t _builtCount = 0;
    uint64_t _commit = 0;  // different for every commit of any scene
    Intersections _intersections;
};

}  // namespace ulr
