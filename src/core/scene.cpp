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
        const float clear = clearOf(instance, int(triangle));
        if ((int(index) == faces.instance[0] && int(triangle) == faces.triangle[0]) ||
            (int(index) == faces.instance[1] && int(triangle) == faces.triangle[1]) ||
            (clear > 0.0f && !context->sight))
        {
            args->valid[i] = 0;
            continue;
        }
        const GfVec3i& v = instance.mesh->triangles()[triangle];
        const auto point = [&](int k) {
            return instance.transform.Transform(GfVec3d(instance.mesh->points()[size_t(v[k])]));
        };
        const GfVec3d a = point(0);
        const GfVec3d normal = GfCross(point(1) - a, point(2) - a).GetNormalized();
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
        if (args->valid[i] != 0 && clearOf((*instances)[RTCHitN_instID(args->hit, args->N, i, 0)],
                                           int(RTCHitN_primID(args->hit, args->N, i))) > 0.0f)
            args->valid[i] = 0;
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

// The most pixels on screen for a unit of a surface's space, wherever a camera shows it. `low` and `high` are what
// of the picture counts, and with a mirror it is the mirrored camera.
double pixelsFor(const Mesh& mesh, const Frame& frame, const GfVec2d& low, const GfVec2d& high, const Mirror* mirror)
{
    const GfRange3d bounds = mesh.surface()->bounds();
    const bool parallel = frame.projection[3][3] != 0.0;
    // The distance of the near plane, before which nothing is seen.
    const GfVec4d nearest = GfVec4d(0.0, 0.0, -1.0, 1.0) * frame.projection.GetInverse();
    const double toNear = parallel ? 1.0 : std::abs(nearest[2] / nearest[3]);
    const double nearDistance = mirror ? std::max(toNear, mirror->nearest()) : toNear;
    const double pixels = 0.5 * std::max(std::abs(frame.projection[0][0]) * frame.window.GetWidth(),
                                         std::abs(frame.projection[1][1]) * frame.window.GetHeight());
    double most = 0.0;
    for (const GfMatrix4d& instance : mesh.placement.instances)
    {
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

// The coarsest level of a mesh's surface that is good enough wherever the frame shows it, in a mirror too, and how
// far off the surface may be there. It depends on nothing but the frame, so a view looks the same whatever was
// seen before.
Fineness finenessFor(const Mesh& mesh, const Frame& frame, const std::vector<Mirror>& mirrors)
{
    const Surface& surface = *mesh.surface();
    double most = pixelsFor(mesh, frame, GfVec2d(-1.0), GfVec2d(1.0), nullptr);
    for (const Mirror& mirror : mirrors)
        most = std::max(most, pixelsFor(mesh, mirror.reflect(frame), mirror.low(), mirror.high(), &mirror));
    Fineness result;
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

void Scene::setMirrorMaterial(const SdfPath& id, bool isMirror)
{
    std::lock_guard<std::mutex> lock(_editMutex);
    _materialEdits[id] = isMirror;
}

void Scene::setClearMaterial(const SdfPath& id, float transmission)
{
    std::lock_guard<std::mutex> lock(_editMutex);
    _clearEdits[id] = transmission;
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
    for (const auto& [id, transmission] : _clearEdits)
        if (transmission > 0.0f)
            _clearMaterials[id] = std::min(transmission, 1.0f);
        else
            _clearMaterials.erase(id);
    _clearEdits.clear();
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

void Scene::_findClear(const std::vector<Entry*>& shown, const Frame& frame)
{
    _hasClear = false;
    // Some object may ask for it by itself.
    bool isAsked = frame.settings.styles.through.show.value_or(false);
    for (size_t i = 0; i < shown.size() && !isAsked; ++i)
        for (const StyleBinding& binding : shown[i]->mesh->placement.styles)
            isAsked = isAsked || !binding.through.IsEmpty();
    for (Entry* const entry : shown)
    {
        entry->clear.clear();
        if (!isAsked)
            continue;
        const Placement& placement = entry->mesh->placement;
        const auto clearOf = [&](const SdfPath& material) {
            const auto found = _clearMaterials.find(material);
            const float clear =
                placement.transmission ? *placement.transmission : found != _clearMaterials.end() ? found->second : 0.0f;
            return clear > 0.0f ? std::min(clear, 1.0f) : 0.0f;  // and for what is no number
        };
        std::vector<float> parts = {clearOf(placement.mirror.material)};
        for (const SdfPath& material : placement.mirror.partMaterials)
            parts.push_back(clearOf(material));
        if (std::none_of(parts.begin(), parts.end(), [](float part) { return part > 0.0f; }))
            continue;
        entry->clear = std::move(parts);
        _hasClear = true;
    }
}

bool Scene::commit(const Frame& frame, const std::function<bool()>& cancelled)
{
    static std::atomic<uint64_t> commits{0};
    _commit = ++commits;
    _instances.clear();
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
        const TfTokenVector& tags = frame.renderTags;
        if (mesh.placement.instances.empty() ||
            (!tags.empty() && std::find(tags.begin(), tags.end(), mesh.placement.renderTag) == tags.end()))
            continue;
        shown.push_back(entry);
    }
    _findMirrors(shown, frame);
    _findClear(shown, frame);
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
            _instances.push_back({&mesh, instance, int(i), roundingOf(mesh, instance), placement.instanceStyles[i],
                                  entry->clear.empty() ? nullptr : &entry->clear});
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

Sight Scene::sight(const GfVec3d& from, const GfVec3d& to, const Faces& faces) const
{
    Sight sight;
    sight.isHidden = _trace(from, to, faces, _hasClear ? &sight : nullptr);
    return sight;
}

bool Scene::_trace(const GfVec3d& from, const GfVec3d& to, const Faces& faces, Sight* sight) const
{
    if (!_top)
        return false;
    const double rounding = std::max(_instances[size_t(faces.instance[0])].rounding,
                                     _instances[size_t(faces.instance[1])].rounding);
    thread_local LastHit last;
    if (last.commit == _commit && last.hides(from, to, faces, rounding))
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

}  // namespace ulr
