#include "core/scene.h"

#include "core/surface.h"

#include <pxr/base/gf/matrix4f.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <iterator>
#include <limits>
#include <unordered_map>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Compact: refined surfaces have tens of millions of triangles, and it is no slower.
const RTCSceneFlags kSceneFlags = RTCSceneFlags(RTC_SCENE_FLAG_ROBUST | RTC_SCENE_FLAG_COMPACT |
                                                RTC_SCENE_FLAG_FILTER_FUNCTION_IN_ARGUMENTS);

// How many times the rounding of floats a ray has to be clear of the sides of a triangle, for LastHit. Once was
// enough in four million rays.
constexpr double kDoubt = 16.0;

// Where a ray went through a clear surface.
struct Passage
{
    int instance;
    GfVec3d place, normal;  // of the triangle there, one long
};

struct OcclusionContext
{
    RTCRayQueryContext base;  // first: Embree hands back a pointer to it
    Faces faces;
    double rounding;  // of the point
    const std::vector<Instance>* instances;
    GfVec3d from, way;  // the whole ray
    int hitInstance = -1, hitTriangle = -1;  // what hides the point
    // The clear surfaces on the way, if someone asks for them. They hide nothing either way.
    Sight* sight = nullptr;
    std::vector<Passage>* passages = nullptr;
    bool isLight = false;  // what throws no shadow hides nothing then
};

void ignoreFaces(const RTCFilterFunctionNArguments* args)
{
    auto* context = reinterpret_cast<OcclusionContext*>(args->context);
    for (unsigned i = 0; i < args->N; ++i)
    {
        if (args->valid[i] == 0)
            continue;
        const unsigned index = RTCHitN_instID(args->hit, args->N, i, 0);
        const unsigned triangle = RTCHitN_primID(args->hit, args->N, i);
        const Faces& faces = context->faces;
        const Instance& instance = (*context->instances)[index];
        const float clear =
            clearAt(instance, int(triangle), double(RTCHitN_u(args->hit, args->N, i)),
                    double(RTCHitN_v(args->hit, args->N, i)), context->isLight ? instance.glass : instance.clear);
        if ((int(index) == faces.instance[0] && int(triangle) == faces.triangle[0]) ||
            (int(index) == faces.instance[1] && int(triangle) == faces.triangle[1]) ||
            (clear > 0.0f && !context->sight) || (context->isLight && !instance.shades))
        {
            args->valid[i] = 0;
            continue;
        }
        const GfVec3i& v = instance.mesh->triangles()[triangle];
        const GfVec3d a = instance.point(v[0]);
        const GfVec3d normal = GfCross(instance.point(v[1]) - a, instance.point(v[2]) - a).GetNormalized();
        // The point lies on it.
        if (std::abs(GfDot(normal, context->from - a)) <= kRoundingSafety * (instance.rounding + context->rounding))
        {
            args->valid[i] = 0;
            continue;
        }
        if (clear <= 0.0f)
        {
            context->hitInstance = int(index);
            context->hitTriangle = int(triangle);
            continue;
        }
        args->valid[i] = 0;
        // Embree may tell of a triangle twice, and of two where the ray goes through the side they share.
        const GfVec3d place = context->from + context->way * double(RTCRayN_tfar(args->ray, args->N, i));
        const double doubt = kDoubt * (instance.rounding + context->rounding +
                                       std::numeric_limits<float>::epsilon() * context->way.GetLength());
        std::vector<Passage>& passages = *context->passages;
        if (std::any_of(passages.begin(), passages.end(), [&](const Passage& other) {
                return other.instance == int(index) &&
                       isSameCrossing(other.place, other.normal, place, normal, doubt);
            }))
            continue;
        passages.push_back({int(index), place, normal});
        ++context->sight->panes;
        context->sight->through *= clear;
    }
}

// For a ray that only looks for what hides.
void ignoreClear(const RTCFilterFunctionNArguments* args)
{
    const auto* instances = reinterpret_cast<const OcclusionContext*>(args->context)->instances;
    for (unsigned i = 0; i < args->N; ++i)
        if (args->valid[i] != 0 && clearAt((*instances)[RTCHitN_instID(args->hit, args->N, i, 0)],
                                           int(RTCHitN_primID(args->hit, args->N, i)),
                                           double(RTCHitN_u(args->hit, args->N, i)),
                                           double(RTCHitN_v(args->hit, args->N, i))) > 0.0f)
            args->valid[i] = 0;
}

// For a ray that looks for what is seen.
struct SeenContext
{
    RTCRayQueryContext base;  // first, as above
    const std::vector<Instance>* instances;
    // The nearest clear surface on the way that is there.
    unsigned paneInstance = RTC_INVALID_GEOMETRY_ID, paneTriangle = RTC_INVALID_GEOMETRY_ID;
    float paneAt = std::numeric_limits<float>::infinity();
};

// What is clear hides nothing, but the nearest of it is kept.
void notePanes(const RTCFilterFunctionNArguments* args)
{
    auto* context = reinterpret_cast<SeenContext*>(args->context);
    for (unsigned i = 0; i < args->N; ++i)
    {
        if (args->valid[i] == 0)
            continue;
        const unsigned index = RTCHitN_instID(args->hit, args->N, i, 0);
        const unsigned triangle = RTCHitN_primID(args->hit, args->N, i);
        const float clear = clearAt((*context->instances)[index], int(triangle),
                                    double(RTCHitN_u(args->hit, args->N, i)), double(RTCHitN_v(args->hit, args->N, i)));
        if (clear <= 0.0f)
            continue;
        args->valid[i] = 0;
        const float at = RTCRayN_tfar(args->ray, args->N, i);
        if (clear < 1.0f && at < context->paneAt)
        {
            context->paneInstance = index;
            context->paneTriangle = triangle;
            context->paneAt = at;
        }
    }
}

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

// Whether a face mirrors, by what _mirrorParts() says of the parts.
bool isMirrorFace(const MirrorSource& source, const std::vector<char>& parts, int face)
{
    const bool isPart = source.faceParts && face >= 0 && size_t(face) < source.faceParts->size();
    const size_t part = isPart ? size_t((*source.faceParts)[size_t(face)] + 1) : 0;
    return part < parts.size() && parts[part];
}

// Meshes to build between two looks at `cancelled`.
constexpr size_t kMeshesPerRound = 64;

// How fine a surface has to be.
struct Fineness
{
    int level = 0;
    double tolerance = 0.0;  // in the surface's own space
};

// The most pixels on screen for a unit of a space, wherever a camera shows one of its instances with these bounds.
// `low` and `high` are what of the picture counts, and with a mirror it is the mirrored camera.
double pixelsFor(const GfRange3d& bounds, const GfMatrix4d* instances, size_t count, const Frame& frame,
                 const GfVec2d& low, const GfVec2d& high, const Mirror* mirror)
{
    const bool parallel = frame.projection[3][3] != 0.0;
    // The distance of the near plane, before which nothing is seen.
    const GfVec4d nearest = GfVec4d(0.0, 0.0, -1.0, 1.0) * frame.projection.GetInverse();
    const double toNear = parallel ? 1.0 : std::abs(nearest[2] / nearest[3]);
    const double nearDistance = mirror ? std::max(toNear, mirror->nearest()) : toNear;
    const double pixels = 0.5 * std::max(std::abs(frame.projection[0][0]) * frame.window.GetWidth(),
                                         std::abs(frame.projection[1][1]) * frame.window.GetHeight());
    double most = 0.0;
    for (size_t index = 0; index < count; ++index)
    {
        const GfMatrix4d& instance = instances[index];
        const GfMatrix4d toClip = instance * frame.view * frame.projection;
        int outside = ~0;  // a bit for each plane that all corners are beyond
        double closest = HUGE_VAL;
        for (size_t i = 0; i < 8; ++i)
        {
            const GfVec3d corner = bounds.GetCorner(i);
            const GfVec4d p = GfVec4d(corner[0], corner[1], corner[2], 1.0) * toClip;
            int beyond = p[2] < -p[3] ? 1 : 0;
            // Nothing is too far away for a mirror, only behind it.
            beyond |= (mirror ? mirror->height(instance.Transform(corner)) < 0.0 : p[2] > p[3]) ? 2 : 0;
            for (int axis = 0; axis < 2; ++axis)
                beyond |= (p[axis] < low[axis] * p[3] ? 4 << (2 * axis) : 0) |
                          (p[axis] > high[axis] * p[3] ? 8 << (2 * axis) : 0);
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
    return most;
}

// The same for what a frame shows, in its mirrors too.
double pixelsFor(const GfRange3d& bounds, const GfMatrix4d* instances, size_t count, const Frame& frame,
                 const std::vector<Mirror>& mirrors)
{
    double most = pixelsFor(bounds, instances, count, frame, GfVec2d(-1.0), GfVec2d(1.0), nullptr);
    for (const Mirror& mirror : mirrors)
        most = std::max(most, pixelsFor(bounds, instances, count, mirror.reflect(frame), mirror.low(), mirror.high(),
                                        &mirror));
    return most;
}

// The coarsest level of a mesh's surface that is good enough wherever the frame shows it, in a mirror too, and how
// far off the surface may be there. It depends on nothing but the frame, so a view looks the same whatever was
// seen before.
Fineness finenessFor(const Mesh& mesh, const Frame& frame, const std::vector<Mirror>& mirrors)
{
    const Surface& surface = *mesh.surface();
    const std::vector<GfMatrix4d>& instances = mesh.placement.instances;
    const double most = pixelsFor(surface.bounds(), instances.data(), instances.size(), frame, mirrors);
    Fineness result;
    int& level = result.level;
    while (level < surface.finestLevel() && surface.error(level) * most > frame.settings.curveTolerance)
        ++level;
    // In steps, as a surface is built again when it changes. Wider ones would make it finer than needed.
    if (const double tolerance = frame.settings.curveTolerance / most; std::isfinite(tolerance) && tolerance > 0.0)
        result.tolerance = std::exp2(0.5 * std::floor(2.0 * std::log2(tolerance)));
    return result;
}

// 4 to the power of it are the most values of a map on a mesh that are looked at.
constexpr double kMostValues = 14.0;

// Says how fine the map of a part is: see ClearPart. By all triangles of a mesh, as a part of it that is larger in the
// texture than the rest is no different for most meshes.
void measure(const Mesh& mesh, ClearPart* part)
{
    const ClearMap& map = *part->map;
    const GfVec2f* const coordinates = part->coordinates;
    double onMap = 0.0, onMesh = 0.0;
    const std::vector<GfVec3i>& triangles = mesh.triangles();
    for (size_t t = 0; t < triangles.size(); ++t)
    {
        const GfVec2d a(coordinates[3 * t]), b(coordinates[3 * t + 1]), c(coordinates[3 * t + 2]);
        const auto point = [&](int k) { return GfVec3d(mesh.points()[size_t(triangles[t][k])]); };
        const GfVec3d origin = point(0);
        const double place = std::abs((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]));
        const double area = GfCross(point(1) - origin, point(2) - origin).GetLength();
        if (!std::isfinite(place) || !std::isfinite(area))
            continue;
        onMap += place;
        onMesh += area;
    }
    if (!(onMesh > 0.0) || !(onMap > 0.0))
        return;
    part->fineness = 0.5 * std::log2(onMap * map.density() / onMesh);
    const double tooMany = std::ceil(0.5 * std::log2(0.5 * onMap * map.density()) - kMostValues);
    part->least = int(std::clamp(tooMany, 0.0, double(map.levelCount() - 1)));
}

void reportError(void*, RTCError, const char* message)
{
    TF_RUNTIME_ERROR("usdcc NPR: Embree: %s", message ? message : "unknown error");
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

bool isSameCrossing(const GfVec3d& onFirst, const GfVec3d& firstNormal, const GfVec3d& onSecond,
                    const GfVec3d& secondNormal, double rounding)
{
    // One of the two places is as good as on the other plane. Where a ray meets one of them at a flat angle its
    // place there is far off, so either will do.
    const GfVec3d apart = onSecond - onFirst;
    return std::abs(GfDot(firstNormal, apart)) <= rounding || std::abs(GfDot(secondNormal, apart)) <= rounding;
}

// Points and most translations and instancer positions are floats.
double roundingOf(const Mesh& mesh, const GfMatrix4d& transform)
{
    return roundingOf(GfRange3d(-mesh.extent(), mesh.extent()), transform);
}

double roundingOf(const GfRange3d& bounds, const GfMatrix4d& transform)
{
    GfVec3d error(0.0);
    for (int column = 0; column < 3; ++column)
    {
        for (int row = 0; row < 3; ++row)
            error[column] += std::abs(transform[row][column]) *
                             std::max(std::abs(bounds.GetMin()[row]), std::abs(bounds.GetMax()[row]));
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
        TF_RUNTIME_ERROR("usdcc NPR: no Embree device: lines are drawn without hiding any");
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

void Scene::setMirrorMaterial(const SdfPath& id, bool isMirror)
{
    std::lock_guard<std::mutex> lock(_editMutex);
    _materialEdits[id] = isMirror;
}

void Scene::setClearMaterial(const SdfPath& id, ClearMaterial material)
{
    std::lock_guard<std::mutex> lock(_editMutex);
    _clearEdits[id] = std::move(material);
}

void Scene::setColorMaterial(const SdfPath& id, ColorMaterial material)
{
    std::lock_guard<std::mutex> lock(_editMutex);
    _colorEdits[id] = std::move(material);
}

void Scene::setVolume(const SdfPath& id, std::shared_ptr<const Volume> volume, VolumePlacement placement)
{
    std::lock_guard<std::mutex> lock(_editMutex);
    _volumeEdits[id] = {std::move(volume), std::move(placement)};
}

void Scene::removeVolume(const SdfPath& id)
{
    std::lock_guard<std::mutex> lock(_editMutex);
    _volumeEdits[id] = {};
}

void Scene::setStrands(const SdfPath& id, std::shared_ptr<const Strands> strands, StrandPlacement placement)
{
    std::lock_guard<std::mutex> lock(_editMutex);
    _strandEdits[id] = {std::move(strands), std::move(placement)};
}

void Scene::removeStrands(const SdfPath& id)
{
    std::lock_guard<std::mutex> lock(_editMutex);
    _strandEdits[id] = {};
}

void Scene::applyEdits()
{
    std::lock_guard<std::mutex> lock(_editMutex);
    if (!_strandEdits.empty())
        _strandInstances.clear();  // they point into the curves
    for (auto& [id, edit] : _strandEdits)
        if (edit.strands)
            _strands[id] = std::move(edit);
        else
            _strands.erase(id);
    _strandEdits.clear();
    if (!_volumeEdits.empty())
        _volumeInstances.clear();  // they point into the volumes
    for (auto& [id, edit] : _volumeEdits)
        if (edit.volume)
            _volumes[id] = std::move(edit);
        else
            _volumes.erase(id);
    _volumeEdits.clear();
    if (!_meshEdits.empty())
        _instances.clear();  // they point into the meshes
    bool sameOrder = true;
    for (auto& [id, edit] : _meshEdits)
    {
        if (edit.mesh)
        {
            Entry& entry = _meshes[id];
            entry.id = id;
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
    for (const auto& [id, isMirror] : _materialEdits)
        if (isMirror)
            _mirrorMaterials.insert(id);
        else
            _mirrorMaterials.erase(id);
    _materialEdits.clear();
    if (!_colorEdits.empty())
    {
        for (auto& [id, material] : _colorEdits)
            if (material.load || material.ofStrands || material.color != GfVec3f(1.0f))
                _colorMaterials[id] = std::move(material);
            else
                _colorMaterials.erase(id);
        _colorEdits.clear();
        std::set<std::string> said;
        for (const auto& [id, material] : _colorMaterials)
            said.insert(material.key);
        for (auto one = _colors.begin(); one != _colors.end();)
            one = said.count(one->first) ? std::next(one) : _colors.erase(one);
        for (auto one = _colorMaps.begin(); one != _colorMaps.end();)
            one = said.count(one->first) ? std::next(one) : _colorMaps.erase(one);
    }
    if (_clearEdits.empty())
        return;
    for (auto& [id, material] : _clearEdits)
        if (material.load || material.through > 0.0f)
            _clearMaterials[id] = std::move(material);
        else
            _clearMaterials.erase(id);
    _clearEdits.clear();
    // Maps that no material has any more.
    std::set<std::string> keys;
    for (const auto& [id, material] : _clearMaterials)
        keys.insert(material.key);
    for (auto map = _maps.begin(); map != _maps.end();)
        map = keys.count(map->first) ? std::next(map) : _maps.erase(map);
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

std::vector<char> Scene::_mirrorParts(const Placement& placement) const
{
    const MirrorSource& source = placement.mirror;
    const auto isMirror = [&](const SdfPath& material) {
        return source.isMirror ? *source.isMirror : _mirrorMaterials.count(material) > 0;
    };
    std::vector<char> parts = {isMirror(source.material)};
    for (const SdfPath& material : source.partMaterials)
        parts.push_back(isMirror(material));
    if (std::none_of(parts.begin(), parts.end(), [](char part) { return part; }))
        parts.clear();
    return parts;
}

void Scene::_findMirrors(const std::vector<Entry*>& shown, const Frame& frame)
{
    // Some object may ask for it by itself.
    const auto isAsked = [&] {
        for (const Entry* const entry : shown)
            for (const StyleBinding& binding : entry->mesh->placement.styles)
                if (!binding.reflection.IsEmpty())
                    return true;
        return false;
    };
    if (frame.settings.mirrors <= 0 || (!frame.settings.styles.reflection.show.value_or(false) && !isAsked()))
        return;
    std::vector<MirrorPart> parts;
    std::vector<const Entry*> entries;  // of each part
    int count = 0;
    for (Entry* const entry : shown)
    {
        const Placement& placement = entry->mesh->placement;
        const int first = count;
        count += int(placement.instances.size());
        std::vector<char> wanted = _mirrorParts(placement);
        if (wanted.empty())
            continue;
        if (entry->flatsOf != entry->mesh || entry->flatParts != wanted)
        {
            entry->flats = findFlats(*entry->mesh, [&](int face) { return isMirrorFace(placement.mirror, wanted, face); });
            entry->flatsOf = entry->mesh;
            entry->flatParts = std::move(wanted);
        }
        GfRange3d bounds;  // the mesh itself may not be built yet
        for (const Flat& flat : entry->flats)
            for (const GfVec3f& corner : flat.corners)
                bounds.UnionWith(GfVec3d(corner));
        for (size_t i = 0; i < placement.instances.size() && !entry->flats.empty(); ++i)
        {
            const double rounding = roundingOf(bounds, placement.instances[i]);
            for (const Flat& flat : entry->flats)
            {
                parts.push_back(placeFlat(flat, first + int(i), placement.instances[i], rounding,
                                          placement.mirror.isDoubleSided));
                entries.push_back(entry);
            }
        }
    }
    const std::vector<MirrorPlane> planes = findPlanes(parts);
    const size_t most = size_t(frame.settings.mirrors);
    for (size_t i = 0; i < std::min(planes.size(), most); ++i)
        if (Mirror mirror; mirror.look(planes[i], parts, frame, kGuard))
            _mirrors.push_back(std::move(mirror));
    if (planes.size() <= most)
        return;
    const auto nameOf = [&](const MirrorPlane& plane) {
        const Entry& entry = *entries[plane.parts.front()];
        return "<" + (entry.order.empty() ? entry.id : entry.order[0]).GetString() + ">";
    };
    _leftOutMirrors = std::to_string(planes.size()) + " mirrors are more than the " + std::to_string(most) +
                      " largest that show lines. The first one left out is on " + nameOf(planes[most]);
}

void Scene::_loadMaps(const std::set<SdfPath>& materials)
{
    std::vector<std::pair<const ClearMaterial*, std::shared_ptr<const ClearMap>>> wanted;
    std::set<std::string> keys;
    for (const SdfPath& id : materials)
        if (const auto found = _clearMaterials.find(id);
            found != _clearMaterials.end() && found->second.load && !_maps.count(found->second.key) &&
            keys.insert(found->second.key).second)
            wanted.push_back({&found->second, nullptr});
    WorkParallelForN(
        wanted.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                if (const std::shared_ptr<const ClearMap> map = wanted[i].first->load(); map && map->isClear())
                    wanted[i].second = map;
        },
        1);
    for (auto& [material, map] : wanted)
        _maps[material->key] = std::move(map);
}

void Scene::_findClear(const std::vector<Entry*>& shown, const Frame& frame)
{
    _hasClear = false;
    // Some object may ask for it by itself.
    bool isAsked = frame.settings.styles.through.show.value_or(false);
    for (size_t i = 0; i < shown.size() && !isAsked; ++i)
        for (const StyleBinding& binding : shown[i]->mesh->placement.styles)
            isAsked = isAsked || !binding.through.IsEmpty();
    const bool hasMarks = std::any_of(shown.begin(), shown.end(), [](const Entry* entry) {
        const std::vector<StyleBinding>& styles = entry->mesh->placement.styles;
        return std::any_of(styles.begin(), styles.end(), [](const StyleBinding& binding) {
            return binding.marks.marks.value_or(SurfaceMarks::kNone) != SurfaceMarks::kNone || binding.fur.grows();
        });
    });
    std::set<SdfPath> materials;
    for (Entry* const entry : shown)
    {
        entry->clear.clear();
        entry->glass.clear();
        const Placement& placement = entry->mesh->placement;
        if (!(isAsked || hasMarks) || placement.transmission)
            continue;
        materials.insert(placement.mirror.material);
        materials.insert(placement.mirror.partMaterials.begin(), placement.mirror.partMaterials.end());
    }
    if (!isAsked && !hasMarks)
        return;
    _loadMaps(materials);
    for (Entry* const entry : shown)
    {
        const Mesh& mesh = *entry->mesh;
        const Placement& placement = mesh.placement;
        if (entry->finenessOf != mesh.version())
            entry->finenesses.clear();
        entry->finenessOf = mesh.version();
        const auto partOf = [&](const SdfPath& id) {
            ClearPart part;
            const auto found = _clearMaterials.find(id);
            const ClearMaterial* const material = found != _clearMaterials.end() ? &found->second : nullptr;
            const float through = placement.transmission ? *placement.transmission
                                  : material             ? material->through
                                                         : 0.0f;
            part.through = through > 0.0f ? std::min(through, 1.0f) : 0.0f;  // and for what is no number
            if (placement.transmission || !material || !material->load)
                return part;
            // Without the map or a place on it nothing is known, and what is not known hides.
            part.through = 0.0f;
            const auto map = _maps.find(material->key);
            part.coordinates = mesh.findCoordinates(material->coordinates);
            if (map == _maps.end() || !map->second)
                return part;
            // All of it is at one place of the map: a number as good as one that the material says itself. In a hole
            // of a cut-out it is as glass that holds back nothing, and keeps its lines.
            if (!part.coordinates && mesh.lacksCoordinates(material->coordinates))
            {
                const float there = map->second->at(material->fallback, 0);
                part.through = there > 0.0f ? std::min(there, 1.0f) : 0.0f;
            }
            if (!part.coordinates)
                return part;
            part.map = map->second;
            auto known = std::find_if(entry->finenesses.begin(), entry->finenesses.end(),
                                      [&](const auto& one) { return one.first == part.map; });
            if (known == entry->finenesses.end())
            {
                measure(mesh, &part);
                known = entry->finenesses.insert(known, {part.map, part});
            }
            part.fineness = known->second.fineness;
            part.least = known->second.least;
            return part;
        };
        std::vector<ClearPart> parts = {partOf(placement.mirror.material)};
        for (const SdfPath& material : placement.mirror.partMaterials)
            parts.push_back(partOf(material));
        if (std::none_of(parts.begin(), parts.end(),
                         [](const ClearPart& part) { return part.map || part.through > 0.0f; }))
            continue;
        if (isAsked)
            entry->clear = parts;
        _hasClear = isAsked;
        entry->glass = std::move(parts);
    }
}

std::optional<GfVec3f> StrandsInstance::lineColorAt(size_t strand, double along) const
{
    if (!placement->look.hasStrandColor)
        return std::nullopt;
    if (color)
        return *color * placement->look.shade;
    if (placement->colors && !placement->colors->colors.empty())
        return placement->colors->at(strand, along) * placement->look.shade;
    return std::nullopt;
}

void Scene::_findStrandColors()
{
    for (StrandsInstance& instance : _strandInstances)
    {
        instance.color.reset();
        const StrandPlacement& placement = *instance.placement;
        if (!placement.look.hasStrandColor || (placement.colors && placement.areColorsOfMaterial))
            continue;
        const auto found = _colorMaterials.find(placement.material);
        if (found == _colorMaterials.end())
            continue;
        const ColorMaterial& material = found->second;
        instance.color = material.ofStrands;
        // A texture counts with its mean, and the colors of the strands are better than that.
        if (instance.color || placement.colors || !material.hasMean)
            continue;
        const auto known = _colors.find(material.key);
        instance.color = known != _colors.end() ? known->second : material.load();
        if (instance.color)
            _colors[material.key] = *instance.color;
    }
}

void Scene::_findColors(const std::vector<Entry*>& shown)
{
    struct Part
    {
        const ColorMaterial* material = nullptr;
        bool isMapped = false;
    };
    struct Task
    {
        const ColorMaterial* material;
        bool isMapped;
        GfVec3f color{1.0f};
        std::shared_ptr<const ColorMap> map = nullptr;
    };
    struct Asked
    {
        Entry* entry;
        bool isMarked;  // whether some of its instances have lines or dots: others may have paint
        std::vector<Part> parts;
    };
    std::vector<Asked> asked;
    std::map<std::pair<std::string, bool>, const ColorMaterial*> wanted;
    for (Entry* const entry : shown)
    {
        entry->colors.clear();
        const Placement& placement = entry->mesh->placement;
        bool isPainted = false, isMarked = false;
        for (const StyleBinding& binding : placement.styles)
        {
            // Painted fur has the colors of its skin.
            isPainted = isPainted || binding.fur.fur.value_or(SurfaceFur::kNone) == SurfaceFur::kPaint;
            const SurfaceMarks marks = binding.marks.marks.value_or(SurfaceMarks::kNone);
            if (marks == SurfaceMarks::kNone || !(binding.marks.materialPart() > 0.0f))
                continue;
            (isInColor(marks) ? isPainted : isMarked) = true;
        }
        if (_colorMaterials.empty() || (!isPainted && !isMarked))
            continue;
        std::vector<Part> parts;
        const auto add = [&](const SdfPath& id) {
            const auto found = _colorMaterials.find(id);
            Part part;
            part.material = found != _colorMaterials.end() ? &found->second : nullptr;
            part.isMapped = isPainted && part.material && part.material->loadMap;
            parts.push_back(part);
            if (!part.material)
                return;
            if (part.isMapped && !_colorMaps.count(part.material->key))
                wanted[{part.material->key, true}] = part.material;
            if (part.material->load && (isMarked || !part.isMapped) && !_colors.count(part.material->key))
                wanted[{part.material->key, false}] = part.material;
        };
        add(placement.mirror.material);
        for (const SdfPath& id : placement.mirror.partMaterials)
            add(id);
        if (std::any_of(parts.begin(), parts.end(), [](const Part& one) { return one.material; }))
            asked.push_back({entry, isMarked, std::move(parts)});
    }
    // One that can't say it is white.
    const auto valid = [](const GfVec3f& color) {
        const bool isColor = color[0] >= 0.0f && color[1] >= 0.0f && color[2] >= 0.0f;
        return isColor ? GfVec3f(std::min(color[0], 1.0f), std::min(color[1], 1.0f), std::min(color[2], 1.0f))
                       : GfVec3f(1.0f);
    };
    std::vector<Task> tasks;
    for (const auto& [key, material] : wanted)
        tasks.push_back({material, key.second});
    WorkParallelForN(
        tasks.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                if (tasks[i].isMapped)
                    tasks[i].map = tasks[i].material->loadMap();
                else
                    tasks[i].color = valid(tasks[i].material->load().value_or(GfVec3f(1.0f)));
        },
        1);
    for (Task& task : tasks)
        if (task.isMapped)
            _colorMaps[task.material->key] = std::move(task.map);
        else
            _colors[task.material->key] = task.color;
    for (const Asked& one : asked)
        for (const Part& from : one.parts)
        {
            ColorPart part;
            const std::shared_ptr<const ColorMap> map = from.isMapped ? _colorMaps[from.material->key] : nullptr;
            if (map)
            {
                const Mesh& mesh = *one.entry->mesh;
                part.coordinates = mesh.findCoordinates(from.material->coordinates);
                // All of a mesh without coordinates is at one place of the map.
                const bool isAtOnePlace = !part.coordinates && mesh.lacksCoordinates(from.material->coordinates);
                part.color = isAtOnePlace ? map->at(from.material->fallback, 0.0) : map->mean();
                if (part.coordinates)
                    part.map = map;
            }
            // The one color is for lines, if there are any.
            if (from.material && (one.isMarked || !from.isMapped))
                part.color = from.material->load ? _colors[from.material->key] : valid(from.material->color);
            one.entry->colors.push_back(std::move(part));
        }
}

void Scene::_findCutLines(const std::vector<Entry*>& shown)
{
    std::map<const Mesh*, Entry*> entries;
    for (Entry* const entry : shown)
    {
        std::vector<std::pair<std::shared_ptr<const ClearMap>, const GfVec2f*>> of;
        for (const ClearPart& part : entry->clear)
            of.push_back({part.map && part.map->isCutOut() ? part.map : nullptr, part.coordinates});
        if (std::none_of(of.begin(), of.end(), [](const auto& part) { return bool(part.first); }))
        {
            entry->cuts.clear();
            continue;
        }
        if (entry->cutsOf != of || entry->cutsVersion != entry->mesh->version())
            entry->cuts.clear();
        entry->cutsOf = std::move(of);
        entry->cutsVersion = entry->mesh->version();
        entries[entry->mesh.get()] = entry;
    }
    if (entries.empty())
        return;
    // Those that an instance still needs stay.
    std::map<const Mesh*, std::map<std::vector<CutLevel>, std::shared_ptr<const CutLines>>> cuts;
    struct Task
    {
        const Instance* instance;
        std::vector<CutLevel> levels;
        std::shared_ptr<const CutLines>* lines;
    };
    std::vector<Task> tasks;
    std::vector<std::pair<Instance*, const std::shared_ptr<const CutLines>*>> users;
    for (Instance& instance : _instances)
    {
        const auto found = entries.find(instance.mesh);
        if (found == entries.end() || !(instance.pixels > -HUGE_VAL))  // not in the picture
            continue;
        std::vector<CutLevel> levels;
        for (const ClearPart& part : *instance.clear)
            levels.push_back(part.map && part.map->isCutOut() ? cutLevelOf(instance, part) : CutLevel());
        auto& of = cuts[instance.mesh];
        const auto [lines, isNew] = of.emplace(levels, nullptr);
        users.push_back({&instance, &lines->second});
        if (!isNew)
            continue;
        if (const auto known = found->second->cuts.find(levels); known != found->second->cuts.end())
            lines->second = known->second;
        else
            tasks.push_back({&instance, std::move(levels), &lines->second});
    }
    WorkParallelForN(
        tasks.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
            {
                const Instance& instance = *tasks[i].instance;
                *tasks[i].lines = std::make_shared<const CutLines>(
                    findCutLines(*instance.mesh, [&](int triangle, CutLevel* level) -> const ClearPart* {
                        const ClearPart* const part = clearPartOf(instance, triangle);
                        if (!part || !part->map || !part->map->isCutOut())
                            return nullptr;
                        *level = tasks[i].levels[size_t(part - instance.clear->data())];
                        return part;
                    }));
            }
        },
        1);
    for (const auto& [instance, lines] : users)
        instance->cut = lines->get();
    for (auto& [mesh, entry] : entries)
        entry->cuts = std::move(cuts[mesh]);
}

bool Scene::commit(const Frame& frame, const std::function<bool()>& cancelled)
{
    static std::atomic<uint64_t> commits{0};
    _commit = ++commits;
    _instances.clear();
    _volumeInstances.clear();
    const auto isShown = [&tags = frame.renderTags](const TfToken& tag) {
        return tags.empty() || std::find(tags.begin(), tags.end(), tag) != tags.end();
    };
    for (const auto& [id, entry] : _volumes)
        if (entry.volume->isValid() && isShown(entry.placement.renderTag))
            for (size_t i = 0; i < entry.placement.instances.size(); ++i)
                _volumeInstances.push_back({&id, entry.volume.get(), &entry.placement, int(i)});
    _strandInstances.clear();
    for (const auto& [id, entry] : _strands)
        if (entry.strands->count() > 0 && isShown(entry.placement.renderTag))
            for (size_t i = 0; i < entry.placement.instances.size(); ++i)
                _strandInstances.push_back({&id, entry.strands.get(), &entry.placement, int(i)});
    _mirrors.clear();
    _leftOutMirrors.clear();
    std::vector<Entry*> shown;
    std::vector<std::pair<Entry*, Fineness>> outdated;  // with what to build
    std::vector<Entry*> all = _sorted;
    for (Entry& entry : _extras)
        all.push_back(&entry);
    for (Entry* const entry : all)
    {
        const Mesh& mesh = *entry->mesh;
        if (mesh.placement.instances.empty() || !isShown(mesh.placement.renderTag))
            continue;
        shown.push_back(entry);
    }
    _findMirrors(shown, frame);
    std::vector<Fineness> fineness(shown.size());
    WorkParallelForN(
        shown.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                if (shown[i]->mesh->surface())
                    fineness[i] = finenessFor(*shown[i]->mesh, frame, _mirrors);
        },
        16);
    for (size_t i = 0; i < shown.size(); ++i)
        if (shown[i]->mesh->needsLevel(fineness[i].level, fineness[i].tolerance) ||
            shown[i]->builtVersion != shown[i]->mesh->version())
            outdated.push_back({shown[i], fineness[i]});
    // Meshes with one geometry have one tree between them. One that is there is taken, also if the mesh that has it
    // is about to get another: so each is held before any is let go. Otherwise the first of them builds it.
    std::vector<std::pair<Entry*, Fineness>> builders;
    std::vector<std::pair<Entry*, RTCScene>> taken;
    std::vector<std::pair<Entry*, const Entry*>> followers;  // with the one that builds
    if (!outdated.empty())
    {
        std::unordered_map<uint64_t, RTCScene> built;
        for (const Entry* const entry : all)
            if (entry->bvh)
                built.emplace(entry->builtVersion, entry->bvh);
        std::unordered_map<uint64_t, const Entry*> first;
        for (const auto& [entry, wanted] : outdated)
        {
            const Mesh& mesh = *entry->mesh;
            // A surface that is refined gets a geometry of its own.
            if (mesh.needsLevel(wanted.level, wanted.tolerance))
                builders.push_back({entry, wanted});
            else if (const auto found = built.find(mesh.version()); found != built.end())
            {
                rtcRetainScene(found->second);
                taken.push_back({entry, found->second});
            }
            else if (const auto [builder, isFirst] = first.emplace(mesh.version(), entry); isFirst)
                builders.push_back({entry, wanted});
            else
                followers.push_back({entry, builder->second});
        }
    }
    const auto take = [](Entry* entry, RTCScene tree) {
        if (entry->bvh)
            rtcReleaseScene(entry->bvh);
        entry->bvh = tree;
        entry->builtVersion = entry->mesh->version();
    };
    for (const auto& [entry, tree] : taken)
        take(entry, tree);
    _builtCount = builders.size();
    for (size_t round = 0; round < builders.size(); round += kMeshesPerRound)
    {
        if (cancelled())
            return false;
        WorkParallelForN(
            std::min(kMeshesPerRound, builders.size() - round),
            [&](size_t begin, size_t end) {
                for (size_t i = round + begin; i < round + end; ++i)
                {
                    const auto& [entry, wanted] = builders[i];
                    if (entry->mesh->needsLevel(wanted.level, wanted.tolerance))
                        entry->mesh->refine(wanted.level, wanted.tolerance);
                    _buildMesh(*entry);
                }
            },
            1);
    }
    for (const auto& [entry, builder] : followers)
    {
        if (builder->bvh)
            rtcRetainScene(builder->bvh);
        take(entry, builder->bvh);
    }
    _findClear(shown, frame);
    _findColors(shown);
    _findStrandColors();

    if (_top)
        rtcReleaseScene(_top);
    _top = _device ? rtcNewScene(_device) : nullptr;
    if (_top)
        rtcSetSceneFlags(_top, kSceneFlags);

    for (Entry* const entry : shown)
    {
        const Mesh& mesh = *entry->mesh;
        const Placement& placement = mesh.placement;
        const bool hasMap = std::any_of(entry->glass.begin(), entry->glass.end(),
                                        [](const ClearPart& part) { return bool(part.map); });
        for (size_t i = 0; i < placement.instances.size(); ++i)
        {
            const GfMatrix4d& instance = placement.instances[i];
            const unsigned index = unsigned(_instances.size());
            _instances.push_back({&mesh, instance, int(i), roundingOf(mesh, instance), placement.instanceStyles[i],
                                  entry->clear.empty() ? nullptr : &entry->clear,
                                  entry->glass.empty() ? nullptr : &entry->glass,
                                  placement.styles[size_t(placement.instanceStyles[i])].marks.shades.value_or(true)});
            _instances.back().id = &entry->id;
            if (!entry->colors.empty())
                _instances.back().colors = &entry->colors;
            if (hasMap)
                _instances.back().pixels = std::log2(pixelsFor(mesh.bounds(), &instance, 1, frame, _mirrors));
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
    if (cancelled())
        return false;
    _findCutLines(shown);

    std::map<const Mesh*, std::vector<char>> wanted;
    if (!_mirrors.empty())
        for (const Entry* const entry : shown)
            wanted[entry->mesh.get()] = _mirrorParts(entry->mesh->placement);
    const auto isWanted = [&](const Instance& instance, int face) {
        return isMirrorFace(instance.mesh->placement.mirror, wanted[instance.mesh], face);
    };
    _mirrors.erase(std::remove_if(_mirrors.begin(), _mirrors.end(),
                                  [&](Mirror& mirror) { return !mirror.addTriangles(_instances, isWanted); }),
                   _mirrors.end());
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
    return _trace(from, to, faces, nullptr);
}

bool Scene::shaded(const GfVec3d& from, const GfVec3d& to, const Faces& faces) const
{
    return _trace(from, to, faces, nullptr, true);
}

Sight Scene::sight(const GfVec3d& from, const GfVec3d& to, const Faces& faces) const
{
    Sight sight;
    sight.isHidden = _trace(from, to, faces, _hasClear ? &sight : nullptr);
    return sight;
}

bool Scene::_trace(const GfVec3d& from, const GfVec3d& to, const Faces& faces, Sight* sight,
                   bool isLight) const
{
    if (!_top)
        return false;
    const double rounding = std::max(_instances[size_t(faces.instance[0])].rounding,
                                     _instances[size_t(faces.instance[1])].rounding);
    thread_local LastHit last;
    // What hides a line may let light through.
    const auto isForAll = [&] {
        const Instance& hit = _instances[size_t(last.instance)];
        return !isLight || (hit.shades && !clearPartOf(hit, last.triangle, hit.glass));
    };
    if (last.commit == _commit && isForAll() && last.hides(from, to, faces, rounding))
        return true;
    RTCRay ray = rayBetween(from, to);

    thread_local std::vector<Passage> passages;
    passages.clear();
    OcclusionContext context;
    rtcInitRayQueryContext(&context.base);
    context.faces = faces;
    context.rounding = rounding;
    context.instances = &_instances;
    context.from = from;
    context.way = to - from;
    context.sight = sight;
    context.passages = &passages;
    context.isLight = isLight;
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
    // One with a map hides here, and not everywhere.
    if (const ClearPart* const part = clearPartOf(instance, context.hitTriangle); part && part->map)
        return true;
    last.commit = _commit;
    last.instance = context.hitInstance;
    last.triangle = context.hitTriangle;
    last.a = instance.point(v[0]);
    last.ab = instance.point(v[1]) - last.a;
    last.ac = instance.point(v[2]) - last.a;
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
    if (!_hasClear)
    {
        rtcIntersect1(_top, &ray);
        return ray.hit.geomID == RTC_INVALID_GEOMETRY_ID ? 1.0 : double(ray.ray.tfar);
    }
    // What is clear is no surface for this.
    OcclusionContext context;
    rtcInitRayQueryContext(&context.base);
    context.instances = &_instances;
    RTCIntersectArguments args;
    rtcInitIntersectArguments(&args);
    args.flags = RTC_RAY_QUERY_FLAG_INVOKE_ARGUMENT_FILTER;
    args.context = &context.base;
    args.filter = ignoreClear;
    rtcIntersect1(_top, &ray, &args);
    return ray.hit.geomID == RTC_INVALID_GEOMETRY_ID ? 1.0 : double(ray.ray.tfar);
}

bool Scene::isHit(const GfVec3d& from, const GfVec3d& to, double until) const
{
    if (!_top)
        return false;
    RTCRay ray = rayBetween(from, to);
    // What lies at `until` itself does not count.
    ray.tfar = float(until);
    if (double(ray.tfar) >= until)
        ray.tfar = std::nextafter(ray.tfar, 0.0f);
    OcclusionContext context;
    rtcInitRayQueryContext(&context.base);
    context.instances = &_instances;
    RTCOccludedArguments args;
    rtcInitOccludedArguments(&args);
    args.context = &context.base;
    if (_hasClear)
    {
        args.flags = RTC_RAY_QUERY_FLAG_INVOKE_ARGUMENT_FILTER;
        args.filter = ignoreClear;
    }
    rtcOccluded1(_top, &ray, &args);
    return ray.tfar < 0.0f;  // Embree's sign for a hit
}

Seen Scene::firstSeen(const GfVec3d& from, const GfVec3d& to) const
{
    Seen seen;
    if (!_top)
        return seen;
    RTCRayHit ray;
    ray.ray = rayBetween(from, to);
    ray.hit.geomID = RTC_INVALID_GEOMETRY_ID;
    ray.hit.instID[0] = RTC_INVALID_GEOMETRY_ID;
    unsigned instance = RTC_INVALID_GEOMETRY_ID, triangle = RTC_INVALID_GEOMETRY_ID;
    float at = 1.0f;
    if (!_hasClear)
    {
        rtcIntersect1(_top, &ray);
    }
    else
    {
        SeenContext context;
        rtcInitRayQueryContext(&context.base);
        context.instances = &_instances;
        RTCIntersectArguments args;
        rtcInitIntersectArguments(&args);
        args.flags = RTC_RAY_QUERY_FLAG_INVOKE_ARGUMENT_FILTER;
        args.context = &context.base;
        args.filter = notePanes;
        rtcIntersect1(_top, &ray, &args);
        instance = context.paneInstance;
        triangle = context.paneTriangle;
        at = context.paneAt;
    }
    if (ray.hit.geomID != RTC_INVALID_GEOMETRY_ID)
    {
        seen.isBehindClear = instance != RTC_INVALID_GEOMETRY_ID;
        instance = ray.hit.instID[0];
        triangle = ray.hit.primID;
        at = ray.ray.tfar;
    }
    if (instance == RTC_INVALID_GEOMETRY_ID || size_t(instance) >= _instances.size())
        return seen;
    seen.instance = int(instance);
    seen.triangle = int(triangle);
    // Where the way meets the triangle's plane: Embree's own answer is a float along all of the way, which is
    // coarse close to a camera that sees far.
    const Instance& hit = _instances[instance];
    const GfVec3i& v = hit.mesh->triangles()[triangle];
    const GfVec3d a = hit.point(v[0]), way = to - from;
    const GfVec3d normal = GfCross(hit.point(v[1]) - a, hit.point(v[2]) - a);
    const double toward = GfDot(normal, way);
    const double part = toward != 0.0 ? GfDot(normal, a - from) / toward : double(at);
    // An edge-on triangle's plane says nothing.
    seen.place = from + way * (std::abs(part - double(at)) <= 1e-3 ? part : double(at));
    return seen;
}

}  // namespace usdcc_npr
