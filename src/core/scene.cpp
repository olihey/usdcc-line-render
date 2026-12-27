#include "core/scene.h"

#include "core/surface.h"

#include <pxr/base/gf/matrix4f.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <utility>

using namespace pxr;

namespace ulr {

namespace {

// Compact: refined surfaces have tens of millions of triangles, and it is no slower.
const RTCSceneFlags kSceneFlags = RTCSceneFlags(RTC_SCENE_FLAG_ROBUST | RTC_SCENE_FLAG_COMPACT |
                                                RTC_SCENE_FLAG_FILTER_FUNCTION_IN_ARGUMENTS);

struct OcclusionContext
{
    RTCRayQueryContext base;  // first: Embree hands back a pointer to it
    Faces faces;
    double rounding;  // of the point
    const std::vector<Instance>* instances;
    GfVec3d from;
    int hitInstance = -1, hitTriangle = -1;  // what hides the point
};

bool liesOn(const OcclusionContext& context, unsigned instanceIndex, unsigned triangle)
{
    const Instance& instance = (*context.instances)[instanceIndex];
    const GfVec3i& v = instance.mesh->triangles()[triangle];
    const auto point = [&](int i) { return instance.transform.Transform(GfVec3d(instance.mesh->points()[size_t(v[i])])); };
    const GfVec3d a = point(0);
    const GfVec3d normal = GfCross(point(1) - a, point(2) - a).GetNormalized();
    return std::abs(GfDot(normal, context.from - a)) <=
           kRoundingSafety * (instance.rounding + context.rounding);
}

void ignoreFaces(const RTCFilterFunctionNArguments* args)
{
    auto* context = reinterpret_cast<OcclusionContext*>(args->context);
    for (unsigned i = 0; i < args->N; ++i)
    {
        if (args->valid[i] == 0)
            continue;
        const unsigned instance = RTCHitN_instID(args->hit, args->N, i, 0);
        const unsigned triangle = RTCHitN_primID(args->hit, args->N, i);
        const Faces& faces = context->faces;
        if ((int(instance) == faces.instance[0] && int(triangle) == faces.triangle[0]) ||
            (int(instance) == faces.instance[1] && int(triangle) == faces.triangle[1]) ||
            liesOn(*context, instance, triangle))
            args->valid[i] = 0;
        else
        {
            context->hitInstance = int(instance);
            context->hitTriangle = int(triangle);
        }
    }
}

// How many times the rounding of floats a ray has to be clear of the sides of a triangle, for LastHit. Once was
// enough in four million rays.
constexpr double kDoubt = 16.0;

// The triangle that hid the last point a thread has asked for. Lines next to each other are often behind the same
// one, and most lines are hidden.
struct LastHit
{
    uint64_t commit = 0;  // of the scene: a triangle may be another one after the next
    int instance = -1, triangle = -1;
    GfVec3d a, ab, ac, normal;  // in the world
    double area2 = 0.0, longest = 0.0;  // twice its area, as long as the normal, and its longest side
    double rounding = 0.0;

    // Whether it hides a point beyond doubt. Embree has to give the same answer, or a picture would depend on what
    // a thread has done before, and Embree calculates with floats: so not close to a side of the triangle, and
    // even less so where the ray meets it at a flat angle.
    bool hides(const GfVec3d& from, const GfVec3d& to, const Faces& faces, double roundingOfPoint) const
    {
        if ((instance == faces.instance[0] && triangle == faces.triangle[0]) ||
            (instance == faces.instance[1] && triangle == faces.triangle[1]))
            return false;
        const GfVec3d way = to - from, start = from - a;
        const double toward = GfDot(normal, way), above = GfDot(normal, start), length = way.GetLength();
        const double error = kDoubt * (rounding + roundingOfPoint + std::numeric_limits<float>::epsilon() * length);
        // On different sides of its plane, and neither of them on it.
        if (above * (above + toward) >= 0.0 || std::abs(above) <= error * area2 ||
            std::abs(above + toward) <= error * area2)
            return false;
        const GfVec3d across = GfCross(start, way);
        const double u = GfDot(ac, across) / -toward, v = GfDot(ab, across) / toward;
        // The error along the plane, as a part of the triangle's height over its longest side.
        const double least = error * length * longest / std::abs(toward);
        return u > least && v > least && 1.0 - u - v > least;
    }
};

// Meshes to build between two looks at `cancelled`.
constexpr size_t kMeshesPerRound = 64;

// How fine a surface has to be.
struct Fineness
{
    int level = 0;
    double tolerance = 0.0;  // in the surface's own space
};

// The coarsest level of a mesh's surface that is good enough wherever the frame shows it, and how far off
// the surface may be there. It depends on nothing but the frame, so a view looks the same whatever was
// seen before.
Fineness finenessFor(const Mesh& mesh, const Frame& frame)
{
    const Surface& surface = *mesh.surface();
    const GfRange3d bounds = surface.bounds();
    const bool parallel = frame.projection[3][3] != 0.0;
    // The distance of the near plane, before which nothing is seen.
    const GfVec4d nearest = GfVec4d(0.0, 0.0, -1.0, 1.0) * frame.projection.GetInverse();
    const double nearDistance = parallel ? 1.0 : std::abs(nearest[2] / nearest[3]);
    const double pixels = 0.5 * std::max(std::abs(frame.projection[0][0]) * frame.window.GetWidth(),
                                         std::abs(frame.projection[1][1]) * frame.window.GetHeight());
    Fineness result;
    double most = 0.0;  // pixels for a unit of the surface's space
    for (const GfMatrix4d& instance : mesh.placement.instances)
    {
        const GfMatrix4d toClip = instance * frame.view * frame.projection;
        int outside = ~0;  // a bit for each plane that all corners are beyond
        double closest = HUGE_VAL;
        for (size_t i = 0; i < 8; ++i)
        {
            const GfVec3d corner = bounds.GetCorner(i);
            const GfVec4d p = GfVec4d(corner[0], corner[1], corner[2], 1.0) * toClip;
            int beyond = 0;
            for (int axis = 0; axis < 3; ++axis)
                beyond |= (p[axis] < -p[3] ? 1 << (2 * axis) : 0) | (p[axis] > p[3] ? 2 << (2 * axis) : 0);
            outside &= beyond;
            closest = std::min(closest, p[3]);
        }
        // What is not in the picture can't hide anything in it either.
        if (outside)
            continue;
        double scale = 0.0;
        for (int row = 0; row < 3; ++row)
            scale = std::max(scale, GfVec3d(instance[row][0], instance[row][1], instance[row][2]).GetLength());
        most = std::max(most, scale * pixels / std::max(closest, nearDistance));
    }
    int& level = result.level;
    while (level < surface.finestLevel() && surface.error(level) * most > frame.settings.curveTolerance)
        ++level;
    // In steps, as a surface is built again when it changes. Wider ones would make it finer than needed.
    if (const double tolerance = frame.settings.curveTolerance / most; std::isfinite(tolerance) && tolerance > 0.0)
        result.tolerance = std::exp2(0.5 * std::floor(2.0 * std::log2(tolerance)));
    return result;
}

void reportError(void*, RTCError, const char* message)
{
    TF_RUNTIME_ERROR("usdcc Line: Embree: %s", message ? message : "unknown error");
}

RTCRay rayBetween(const GfVec3d& from, const GfVec3d& to)
{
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
    return ray;
}

}  // namespace

// Points and most translations and instancer positions are floats.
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
    setExtras({});
    if (_top)
        rtcReleaseScene(_top);
    if (_device)
        rtcReleaseDevice(_device);
}

void Scene::setMesh(const SdfPath& id, std::shared_ptr<Mesh> mesh, Placement placement)
{
    std::lock_guard<std::mutex> lock(_editMutex);
    _meshEdits[id] = {std::move(mesh), std::move(placement)};
}

void Scene::removeMesh(const SdfPath& id)
{
    std::lock_guard<std::mutex> lock(_editMutex);
    _meshEdits[id] = {};
}

void Scene::setStyle(const SdfPath& id, const StyleEdits& style)
{
    std::lock_guard<std::mutex> lock(_editMutex);
    _styleEdits[id] = style;
}

void Scene::removeStyle(const SdfPath& id)
{
    std::lock_guard<std::mutex> lock(_editMutex);
    _styleEdits[id] = std::nullopt;
}

void Scene::applyEdits()
{
    std::lock_guard<std::mutex> lock(_editMutex);
    if (!_meshEdits.empty())
        _instances.clear();  // they point into the meshes
    bool sameOrder = true;
    for (auto& [id, edit] : _meshEdits)
    {
        if (edit.mesh)
        {
            Entry& entry = _meshes[id];
            // Often it is the same mesh, whose placement is still the one from before.
            if (!entry.mesh || entry.order != edit.placement.order)
                sameOrder = false;
            entry.order = edit.placement.order;
            edit.mesh->placement = std::move(edit.placement);
            entry.mesh = std::move(edit.mesh);
            continue;
        }
        const auto found = _meshes.find(id);
        if (found == _meshes.end())
            continue;
        if (found->second.bvh)
            rtcReleaseScene(found->second.bvh);
        _meshes.erase(found);
        sameOrder = false;
    }
    _meshEdits.clear();
    if (!sameOrder)
        _sortMeshes();
    for (const auto& [id, style] : _styleEdits)
        if (style)
            _styles[id] = *style;
        else
            _styles.erase(id);
    _styleEdits.clear();
}

void Scene::setExtras(std::vector<std::shared_ptr<Mesh>> meshes)
{
    for (Entry& entry : _extras)
        if (entry.bvh)
            rtcReleaseScene(entry.bvh);
    _extras.clear();
    _instances.clear();  // they may point into the ones before
    for (std::shared_ptr<Mesh>& mesh : meshes)
    {
        Entry entry;
        entry.mesh = std::move(mesh);
        _extras.push_back(std::move(entry));
    }
}

const StyleEdits* Scene::findStyle(const SdfPath& id) const
{
    const auto found = _styles.find(id);
    return found == _styles.end() ? nullptr : &found->second;
}

// Where two lines are at the same place, the first one is drawn, so the order may not differ between two runs.
void Scene::_sortMeshes()
{
    struct Item
    {
        const SdfPath* id;
        Entry* entry;
    };
    std::vector<Item> items;
    items.reserve(_meshes.size());
    for (auto& [id, entry] : _meshes)
        items.push_back({&id, &entry});
    // They are in the order of their paths, which stays for those that are alike.
    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        const SdfPathVector &x = a.entry->order, &y = b.entry->order;
        const SdfPath &first = x.empty() ? *a.id : x[0], &second = y.empty() ? *b.id : y[0];
        if (first != second)
            return first < second;
        return x < y;
    });
    _sorted.clear();
    for (const Item& item : items)
        _sorted.push_back(item.entry);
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

bool Scene::commit(const Frame& frame, const std::function<bool()>& cancelled)
{
    static std::atomic<uint64_t> commits{0};
    _commit = ++commits;
    _instances.clear();
    std::vector<Entry*> shown;
    std::vector<std::pair<Entry*, Fineness>> outdated;  // with what to build
    std::vector<Entry*> all = _sorted;
    for (Entry& entry : _extras)
        all.push_back(&entry);
    for (Entry* const entry : all)
    {
        const Mesh& mesh = *entry->mesh;
        const TfTokenVector& tags = frame.renderTags;
        if (mesh.placement.instances.empty() ||
            (!tags.empty() && std::find(tags.begin(), tags.end(), mesh.placement.renderTag) == tags.end()))
            continue;
        shown.push_back(entry);
    }
    std::vector<Fineness> fineness(shown.size());
    WorkParallelForN(
        shown.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                if (shown[i]->mesh->surface())
                    fineness[i] = finenessFor(*shown[i]->mesh, frame);
        },
        16);
    for (size_t i = 0; i < shown.size(); ++i)
        if (shown[i]->mesh->needsLevel(fineness[i].level, fineness[i].tolerance) ||
            shown[i]->builtVersion != shown[i]->mesh->version())
            outdated.push_back({shown[i], fineness[i]});
    _builtCount = outdated.size();
    for (size_t round = 0; round < outdated.size(); round += kMeshesPerRound)
    {
        if (cancelled())
            return false;
        WorkParallelForN(
            std::min(kMeshesPerRound, outdated.size() - round),
            [&](size_t begin, size_t end) {
                for (size_t i = round + begin; i < round + end; ++i)
                {
                    const auto& [entry, wanted] = outdated[i];
                    if (entry->mesh->needsLevel(wanted.level, wanted.tolerance))
                        entry->mesh->refine(wanted.level, wanted.tolerance);
                    _buildMesh(*entry);
                }
            },
            1);
    }

    if (_top)
        rtcReleaseScene(_top);
    _top = _device ? rtcNewScene(_device) : nullptr;
    if (_top)
        rtcSetSceneFlags(_top, kSceneFlags);

    for (Entry* const entry : shown)
    {
        const Mesh& mesh = *entry->mesh;
        const Placement& placement = mesh.placement;
        for (size_t i = 0; i < placement.instances.size(); ++i)
        {
            const GfMatrix4d& instance = placement.instances[i];
            const unsigned index = unsigned(_instances.size());
            _instances.push_back(
                {&mesh, instance, int(i), roundingOf(mesh, instance), placement.instanceStyles[i]});
            if (!entry->bvh)
                continue;
            RTCGeometry geometry = rtcNewGeometry(_device, RTC_GEOMETRY_TYPE_INSTANCE);
            rtcSetGeometryInstancedScene(geometry, entry->bvh);
            // Gf's rows are Embree's columns.
            const GfMatrix4f transform(instance);
            rtcSetGeometryTransform(geometry, 0, RTC_FORMAT_FLOAT4X4_COLUMN_MAJOR, transform.data());
            rtcCommitGeometry(geometry);
            rtcAttachGeometryByID(_top, geometry, index);
            rtcReleaseGeometry(geometry);
        }
    }
    if (_top)
        rtcCommitScene(_top);
    return true;
}

GfRange3d Scene::bounds() const
{
    if (!_top || _instances.empty())
        return GfRange3d();
    RTCBounds box;
    rtcGetSceneBounds(_top, &box);
    return GfRange3d(GfVec3d(box.lower_x, box.lower_y, box.lower_z), GfVec3d(box.upper_x, box.upper_y, box.upper_z));
}

bool Scene::occluded(const GfVec3d& from, const GfVec3d& to, const Faces& faces) const
{
    if (!_top)
        return false;
    const double rounding = std::max(_instances[size_t(faces.instance[0])].rounding,
                                     _instances[size_t(faces.instance[1])].rounding);
    thread_local LastHit last;
    if (last.commit == _commit && last.hides(from, to, faces, rounding))
        return true;
    RTCRay ray = rayBetween(from, to);

    OcclusionContext context;
    rtcInitRayQueryContext(&context.base);
    context.faces = faces;
    context.rounding = rounding;
    context.instances = &_instances;
    context.from = from;
    RTCOccludedArguments args;
    rtcInitOccludedArguments(&args);
    args.flags = RTCRayQueryFlags(RTC_RAY_QUERY_FLAG_INVOKE_ARGUMENT_FILTER | RTC_RAY_QUERY_FLAG_COHERENT);
    args.context = &context.base;
    args.filter = ignoreFaces;
    rtcOccluded1(_top, &ray, &args);
    if (!(ray.tfar < 0.0f))  // Embree's sign for a hit
        return false;
    const Instance& instance = _instances[size_t(context.hitInstance)];
    const GfVec3i& v = instance.mesh->triangles()[size_t(context.hitTriangle)];
    const auto point = [&](int k) {
        return instance.transform.Transform(GfVec3d(instance.mesh->points()[size_t(v[k])]));
    };
    last.commit = _commit;
    last.instance = context.hitInstance;
    last.triangle = context.hitTriangle;
    last.a = point(0);
    last.ab = point(1) - last.a;
    last.ac = point(2) - last.a;
    last.normal = GfCross(last.ab, last.ac);
    last.area2 = last.normal.GetLength();
    last.longest = std::max({last.ab.GetLength(), last.ac.GetLength(), (last.ac - last.ab).GetLength()});
    last.rounding = instance.rounding;
    return true;
}

double Scene::firstHit(const GfVec3d& from, const GfVec3d& to) const
{
    if (!_top)
        return 1.0;
    RTCRayHit ray;
    ray.ray = rayBetween(from, to);
    ray.hit.geomID = RTC_INVALID_GEOMETRY_ID;
    rtcIntersect1(_top, &ray);
    return ray.hit.geomID == RTC_INVALID_GEOMETRY_ID ? 1.0 : double(ray.ray.tfar);
}

}  // namespace ulr
