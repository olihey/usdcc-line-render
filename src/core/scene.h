// The meshes of a scene and the ray tracing structure over them. Surfaces are never drawn:
// they are here because they hide lines.
#pragma once

#include "core/mesh.h"

#include <embree4/rtcore.h>

#include <pxr/usd/sdf/path.h>

#include <map>
#include <memory>
#include <mutex>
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
};

class Scene
{
public:
    Scene();
    ~Scene();
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    // From any thread. The caller changes a mesh or the scene only while nothing renders.
    void setMesh(const pxr::SdfPath& id, std::shared_ptr<Mesh> mesh);
    void removeMesh(const pxr::SdfPath& id);

    // Brings the instances and the ray tracing structure up to date. Meshes with one of
    // `renderTags`, or all of them when it is empty.
    void commit(const pxr::TfTokenVector& renderTags);

    // As of the last commit(), in the order of the meshes' paths.
    const std::vector<Instance>& instances() const { return _instances; }

    // Whether something lies between `from` and `to`. The two triangles of `ignored` don't
    // count, on instance `instance`: those are the faces an edge belongs to. Nor do triangles in
    // whose plane `from` lies, as far as rounding can tell.
    bool occluded(const pxr::GfVec3d& from, const pxr::GfVec3d& to, int instance, const int ignored[2]) const;

private:
    struct Entry
    {
        std::shared_ptr<Mesh> mesh;
        RTCScene bvh = nullptr;
        uint64_t builtVersion = 0;
    };

    void _buildMesh(Entry& entry);

    RTCDevice _device = nullptr;
    RTCScene _top = nullptr;
    std::mutex _mutex;
    std::map<pxr::SdfPath, Entry> _meshes;
    std::vector<Instance> _instances;
};

}  // namespace ulr
