// The meshes of a scene and the ray tracing structure over them. Surfaces are never drawn:
// they are here because they hide lines.
#pragma once

#include "core/frame.h"
#include "core/intersection.h"
#include "core/mesh.h"

#include <embree4/rtcore.h>

#include <pxr/base/gf/range3d.h>
#include <pxr/usd/sdf/path.h>

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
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
};

// The rounding of an instance of a mesh.
double roundingOf(const Mesh& mesh, const pxr::GfMatrix4d& transform);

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
    // triangles in whose plane `from` lies, as far as rounding can tell.
    bool occluded(const pxr::GfVec3d& from, const pxr::GfVec3d& to, const Faces& faces) const;
    // Which part of the way from one place to another is free of surfaces. 1 is all of it.
    double firstHit(const pxr::GfVec3d& from, const pxr::GfVec3d& to) const;

private:
    struct Entry
    {
        std::shared_ptr<Mesh> mesh;
        RTCScene bvh = nullptr;
        uint64_t builtVersion = 0;
        pxr::SdfPathVector order;  // as its placement says
    };

    struct MeshEdit
    {
        std::shared_ptr<Mesh> mesh;  // null to remove it
        Placement placement;
    };

    void _buildMesh(Entry& entry);
    void _sortMeshes();

    RTCDevice _device = nullptr;
    RTCScene _top = nullptr;
    std::mutex _editMutex;
    std::map<pxr::SdfPath, MeshEdit> _meshEdits;
    std::map<pxr::SdfPath, std::optional<StyleEdits>> _styleEdits;  // none to remove it
    std::map<pxr::SdfPath, Entry> _meshes;
    std::vector<Entry*> _sorted;  // the same ones
    std::vector<Entry> _extras;
    std::map<pxr::SdfPath, StyleEdits> _styles;
    std::vector<Instance> _instances;
    size_t _builtCount = 0;
    uint64_t _commit = 0;  // different for every commit of any scene
    Intersections _intersections;
};

}  // namespace ulr
