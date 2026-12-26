#include "core/scene.h"

#include <pxr/base/gf/matrix4f.h>
#include <pxr/base/tf/diagnostic.h>

#include <algorithm>
#include <cmath>

using namespace pxr;

namespace ulr {

namespace {

const RTCSceneFlags kSceneFlags =
    RTCSceneFlags(RTC_SCENE_FLAG_ROBUST | RTC_SCENE_FLAG_FILTER_FUNCTION_IN_ARGUMENTS);

struct OcclusionContext
{
    RTCRayQueryContext base;  // first: Embree hands back a pointer to it
    unsigned instance;
    unsigned ignored[2];
    const std::vector<Instance>* instances;
    GfVec3d from;
};

// See Instance::rounding. Points and most translations and instancer positions are floats.
double roundingOf(const Mesh& mesh, const GfMatrix4d& transform)
{
    GfVec3d error(0.0);
    for (int column = 0; column < 3; ++column)
    {
        for (int row = 0; row < 3; ++row)
            error[column] += std::abs(transform[row][column]) * mesh.extent()[row];
        error[column] += std::abs(transform[3][column]);
    }
    return error.GetLength() * 0x1p-24;
}

bool liesOn(const OcclusionContext& context, unsigned instanceIndex, unsigned triangle)
{
    const Instance& instance = (*context.instances)[instanceIndex];
    const GfVec3i& v = instance.mesh->triangles()[triangle];
    const auto point = [&](int i) { return instance.transform.Transform(GfVec3d(instance.mesh->points()[size_t(v[i])])); };
    const GfVec3d a = point(0);
    const GfVec3d normal = GfCross(point(1) - a, point(2) - a).GetNormalized();
    return std::abs(GfDot(normal, context.from - a)) <=
           kRoundingSafety * (instance.rounding + (*context.instances)[context.instance].rounding);
}

void ignoreFaces(const RTCFilterFunctionNArguments* args)
{
    const auto* context = reinterpret_cast<const OcclusionContext*>(args->context);
    for (unsigned i = 0; i < args->N; ++i)
    {
        if (args->valid[i] == 0)
            continue;
        const unsigned instance = RTCHitN_instID(args->hit, args->N, i, 0);
        const unsigned triangle = RTCHitN_primID(args->hit, args->N, i);
        if ((instance == context->instance &&
             (triangle == context->ignored[0] || triangle == context->ignored[1])) ||
            liesOn(*context, instance, triangle))
            args->valid[i] = 0;
    }
}

void reportError(void*, RTCError, const char* message)
{
    TF_RUNTIME_ERROR("usdcc Line: Embree: %s", message ? message : "unknown error");
}

}  // namespace

Scene::Scene()
    : _device(rtcNewDevice(nullptr))
{
    if (_device)
        rtcSetDeviceErrorFunction(_device, reportError, nullptr);
    else
        TF_RUNTIME_ERROR("usdcc Line: no Embree device: lines are drawn without hiding any");
}

Scene::~Scene()
{
    for (auto& [id, entry] : _meshes)
        if (entry.bvh)
            rtcReleaseScene(entry.bvh);
    if (_top)
        rtcReleaseScene(_top);
    if (_device)
        rtcReleaseDevice(_device);
}

void Scene::setMesh(const SdfPath& id, std::shared_ptr<Mesh> mesh)
{
    std::lock_guard<std::mutex> lock(_mutex);
    _meshes[id].mesh = std::move(mesh);
}

void Scene::removeMesh(const SdfPath& id)
{
    std::lock_guard<std::mutex> lock(_mutex);
    const auto found = _meshes.find(id);
    if (found == _meshes.end())
        return;
    if (found->second.bvh)
        rtcReleaseScene(found->second.bvh);
    _meshes.erase(found);
    _instances.clear();  // they point into the mesh
}

void Scene::_buildMesh(Entry& entry)
{
    if (entry.bvh)
        rtcReleaseScene(entry.bvh);
    entry.bvh = nullptr;
    entry.builtVersion = entry.mesh->version();
    const std::vector<GfVec3f>& points = entry.mesh->points();
    const std::vector<GfVec3i>& triangles = entry.mesh->triangles();
    if (!_device || triangles.empty())
        return;

    RTCGeometry geometry = rtcNewGeometry(_device, RTC_GEOMETRY_TYPE_TRIANGLE);
    auto* vertices = static_cast<GfVec3f*>(rtcSetNewGeometryBuffer(
        geometry, RTC_BUFFER_TYPE_VERTEX, 0, RTC_FORMAT_FLOAT3, sizeof(GfVec3f), points.size()));
    auto* indices = static_cast<GfVec3i*>(rtcSetNewGeometryBuffer(
        geometry, RTC_BUFFER_TYPE_INDEX, 0, RTC_FORMAT_UINT3, sizeof(GfVec3i), triangles.size()));
    if (vertices && indices)
    {
        std::copy(points.begin(), points.end(), vertices);
        std::copy(triangles.begin(), triangles.end(), indices);
        rtcCommitGeometry(geometry);
        entry.bvh = rtcNewScene(_device);
        rtcSetSceneFlags(entry.bvh, kSceneFlags);
        rtcAttachGeometry(entry.bvh, geometry);
        rtcCommitScene(entry.bvh);
    }
    rtcReleaseGeometry(geometry);
}

void Scene::commit(const TfTokenVector& renderTags)
{
    std::lock_guard<std::mutex> lock(_mutex);
    _instances.clear();
    if (_top)
        rtcReleaseScene(_top);
    _top = _device ? rtcNewScene(_device) : nullptr;
    if (_top)
        rtcSetSceneFlags(_top, kSceneFlags);

    for (auto& [id, entry] : _meshes)
    {
        const Mesh& mesh = *entry.mesh;
        if (mesh.instances.empty() ||
            (!renderTags.empty() &&
             std::find(renderTags.begin(), renderTags.end(), mesh.renderTag) == renderTags.end()))
            continue;
        if (entry.builtVersion != mesh.version())
            _buildMesh(entry);
        for (size_t i = 0; i < mesh.instances.size(); ++i)
        {
            const unsigned index = unsigned(_instances.size());
            _instances.push_back({&mesh, mesh.instances[i], int(i), roundingOf(mesh, mesh.instances[i])});
            if (!entry.bvh)
                continue;
            RTCGeometry geometry = rtcNewGeometry(_device, RTC_GEOMETRY_TYPE_INSTANCE);
            rtcSetGeometryInstancedScene(geometry, entry.bvh);
            // Gf's rows are Embree's columns.
            const GfMatrix4f transform(mesh.instances[i]);
            rtcSetGeometryTransform(geometry, 0, RTC_FORMAT_FLOAT4X4_COLUMN_MAJOR, transform.data());
            rtcCommitGeometry(geometry);
            rtcAttachGeometryByID(_top, geometry, index);
            rtcReleaseGeometry(geometry);
        }
    }
    if (_top)
        rtcCommitScene(_top);
}

bool Scene::occluded(const GfVec3d& from, const GfVec3d& to, int instance, const int ignored[2]) const
{
    if (!_top)
        return false;
    const GfVec3d direction = to - from;
    RTCRay ray;
    ray.org_x = float(from[0]);
    ray.org_y = float(from[1]);
    ray.org_z = float(from[2]);
    ray.dir_x = float(direction[0]);
    ray.dir_y = float(direction[1]);
    ray.dir_z = float(direction[2]);
    ray.tnear = 0.0f;
    ray.tfar = 1.0f;
    ray.time = 0.0f;
    ray.mask = ~0u;
    ray.id = 0;
    ray.flags = 0;

    OcclusionContext context;
    rtcInitRayQueryContext(&context.base);
    context.instance = unsigned(instance);
    context.ignored[0] = unsigned(ignored[0]);
    context.ignored[1] = unsigned(ignored[1]);
    context.instances = &_instances;
    context.from = from;
    RTCOccludedArguments args;
    rtcInitOccludedArguments(&args);
    args.flags = RTCRayQueryFlags(RTC_RAY_QUERY_FLAG_INVOKE_ARGUMENT_FILTER | RTC_RAY_QUERY_FLAG_COHERENT);
    args.context = &context.base;
    args.filter = ignoreFaces;
    rtcOccluded1(_top, &ray, &args);
    return ray.tfar < 0.0f;  // Embree's sign for a hit
}

}  // namespace ulr
