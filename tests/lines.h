// Scenes without Hydra, all of their lines, and what these are seen as.
#pragma once

#include "core/scene.h"
#include "core/surface.h"
#include "core/visibility.h"

#include "viewport.h"

#include <pxr/base/gf/rotation.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

inline std::string text(double value) { return std::to_string(value); }

inline const auto kGoOn = [] { return false; };

// `across`: how many squares each way, with a seam between any two.
inline void addQuad(usdcc_npr::MeshInput* input, const GfVec3d& a, const GfVec3d& b, const GfVec3d& c, const GfVec3d& d,
                    int across = 1)
{
    const auto at = [&](int i, int k) {
        const double u = double(i) / across, v = double(k) / across;
        return (a * (1.0 - u) + b * u) * (1.0 - v) + (d * (1.0 - u) + c * u) * v;
    };
    for (int k = 0; k < across; ++k)
        for (int i = 0; i < across; ++i)
        {
            const int first = int(input->points.size()), face = int(input->triangles.size()) / 2;
            for (const GfVec3d& p : {at(i, k), at(i + 1, k), at(i + 1, k + 1), at(i, k + 1)})
                input->points.push_back(GfVec3f(p));
            for (const GfVec3i& t : {GfVec3i(0, 1, 2), GfVec3i(0, 2, 3)})
            {
                input->triangles.push_back(t + GfVec3i(first));
                input->triangleFaces.push_back(face);
            }
        }
}

inline usdcc_npr::MeshInput box(const GfVec3d& low, const GfVec3d& high)
{
    usdcc_npr::MeshInput input;
    const auto at = [&](int x, int y, int z) {
        return GfVec3d(x ? high[0] : low[0], y ? high[1] : low[1], z ? high[2] : low[2]);
    };
    addQuad(&input, at(0, 0, 0), at(0, 1, 0), at(1, 1, 0), at(1, 0, 0));
    addQuad(&input, at(0, 0, 1), at(1, 0, 1), at(1, 1, 1), at(0, 1, 1));
    addQuad(&input, at(0, 0, 0), at(1, 0, 0), at(1, 0, 1), at(0, 0, 1));
    addQuad(&input, at(0, 1, 0), at(0, 1, 1), at(1, 1, 1), at(1, 1, 0));
    addQuad(&input, at(0, 0, 0), at(0, 0, 1), at(0, 1, 1), at(0, 1, 0));
    addQuad(&input, at(1, 0, 0), at(1, 1, 0), at(1, 1, 1), at(1, 0, 1));
    return input;
}

// A sheet that faces the camera of frameFrom(), at a distance `y`.
inline usdcc_npr::MeshInput sheet(double x0, double x1, double z0, double z1, double y, int across = 1)
{
    usdcc_npr::MeshInput input;
    addQuad(&input, GfVec3d(x0, y, z0), GfVec3d(x1, y, z0), GfVec3d(x1, y, z1), GfVec3d(x0, y, z1), across);
    return input;
}

struct Object
{
    std::string name;
    std::function<void(usdcc_npr::Mesh*)> build;
    GfMatrix4d transform{1.0};
    std::optional<float> transmission;
    usdcc_npr::StyleBinding binding;
    bool isMirror = false;
    // What says how clear it is from place to place, by its coordinates named "st".
    std::shared_ptr<const usdcc_npr::ClearMap> map;
};

inline Object object(const std::string& name, const usdcc_npr::MeshInput& input,
                     const GfMatrix4d& transform = GfMatrix4d(1.0))
{
    return {name, [input](usdcc_npr::Mesh* mesh) { mesh->build(input); }, transform};
}

inline Object ball(const std::string& name, double radius, const GfVec3d& place)
{
    return {name,
            [radius](usdcc_npr::Mesh* mesh) {
                mesh->setSurface(std::make_shared<usdcc_npr::RoundShape>(usdcc_npr::RoundShape::Kind::kSphere, 2,
                                                                         2.0 * radius, radius, radius));
            },
            GfMatrix4d().SetTranslate(place)};
}

inline Object clear(Object of, float transmission)
{
    of.transmission = transmission;
    return of;
}

inline GfMatrix4d turned(const GfVec3d& axis, double degrees, const GfVec3d& place)
{
    return GfMatrix4d().SetRotate(GfRotation(axis, degrees)) * GfMatrix4d().SetTranslate(place);
}

template <class T>
std::vector<T> operator+(std::vector<T> a, const std::vector<T>& b)
{
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

using Styles = std::map<std::string, usdcc_npr::StyleEdits>;

// All lines of a scene. An object's are those with its place in the list as their prim.
inline std::vector<usdcc_npr::Segment> linesOf(const std::vector<Object>& objects, const usdcc_npr::Frame& frame,
                                               const Styles& looks = {})
{
    usdcc_npr::Scene scene;
    for (size_t i = 0; i < objects.size(); ++i)
    {
        const auto mesh = std::make_shared<usdcc_npr::Mesh>();
        objects[i].build(mesh.get());
        usdcc_npr::Placement placement;
        placement.instances = {objects[i].transform};
        placement.styles = {objects[i].binding};
        placement.instanceStyles = {0};
        placement.primId = int(i);
        placement.transmission = objects[i].transmission;
        if (objects[i].isMirror)
            placement.mirror.isMirror = true;
        if (objects[i].map)
        {
            placement.mirror.material = SdfPath("/Look" + std::to_string(i));
            scene.setClearMaterial(placement.mirror.material, {0.0f, [map = objects[i].map] { return map; },
                                                               std::to_string(i), TfToken("st")});
        }
        scene.setMesh(SdfPath("/" + objects[i].name), mesh, placement);
    }
    for (const auto& [path, look] : looks)
        scene.setStyle(SdfPath(path), look);
    scene.applyEdits();
    std::vector<usdcc_npr::Segment> segments;
    if (!scene.commit(frame, kGoOn))
        return segments;
    usdcc_npr::StyleTable styles(frame.settings.styles, [&](const SdfPath& id) { return scene.findStyle(id); });
    std::vector<int> bases;
    for (const usdcc_npr::Instance& instance : scene.instances())
        bases.push_back(styles.add(instance.mesh->placement.styles[size_t(instance.styles)]));
    scene.intersect(std::vector<char>(bases.size(), 1), kGoOn);
    usdcc_npr::findSegments(scene, frame, styles, bases, kGoOn, &segments);
    return segments;
}

inline constexpr int kPixels = 800;

// From the front, at the height of 1, with z up: a sheet() is a rectangle in the picture.
inline usdcc_npr::Frame frameFrom(const GfVec3d& eye, const GfVec3d& center, bool isParallel)
{
    usdcc_npr::Frame frame;
    frame.width = frame.height = kPixels;
    frame.window = GfRect2i(GfVec2i(0), kPixels, kPixels);
    GfFrustum frustum;
    if (isParallel)
        frustum.SetOrthographic(-3, 3, -3, 3, 0.1, 40);
    else
        frustum.SetPerspective(40.0, 1.0, 0.1, 40.0);
    frame.projection = frustum.ComputeProjectionMatrix();
    frame.view.SetLookAt(eye, center, GfVec3d(0, 0, 1));
    frame.settings.visibility = method == "clip" ? usdcc_npr::Visibility::kClip : usdcc_npr::Visibility::kRounding;
    frame.settings.styles.through.show = true;
    return frame;
}

inline usdcc_npr::Frame front(bool isParallel) { return frameFrom(GfVec3d(0, -6, 1), GfVec3d(0, 0, 1), isParallel); }

inline GfVec2d pixelOf(const usdcc_npr::Frame& frame, const GfVec3d& point)
{
    const GfVec4d clip = GfVec4d(point[0], point[1], point[2], 1.0) * (frame.view * frame.projection);
    return GfVec2d((clip[0] / clip[3] * 0.5 + 0.5) * kPixels, (clip[1] / clip[3] * 0.5 + 0.5) * kPixels);
}

// A rectangle in the picture.
struct Box
{
    GfVec2d low, high;

    // How far inside a place is, or how far outside if negative.
    double depthOf(const GfVec2d& p) const
    {
        return std::min({p[0] - low[0], high[0] - p[0], p[1] - low[1], high[1] - p[1]});
    }
};

// Where a sheet() is in the picture.
inline Box imageOf(const usdcc_npr::Frame& frame, double x0, double x1, double z0, double z1, double y)
{
    return {pixelOf(frame, GfVec3d(x0, y, z0)), pixelOf(frame, GfVec3d(x1, y, z1))};
}

inline std::vector<usdcc_npr::Segment> of(const std::vector<usdcc_npr::Segment>& segments, int prim)
{
    std::vector<usdcc_npr::Segment> result;
    for (const usdcc_npr::Segment& segment : segments)
        if (segment.primId == prim)
            result.push_back(segment);
    return result;
}

// What a line is seen as: hidden, with nothing before it, or how much the clear surfaces before it let through.
inline constexpr int kHidden = -1, kAny = -2;

inline int levelOf(const usdcc_npr::Segment& segment)
{
    return usdcc_npr::StyleTable::isHidden(segment.style) ? kHidden : usdcc_npr::StyleTable::levelOf(segment.style);
}

inline std::string levelsOf(const std::vector<usdcc_npr::Segment>& segments)
{
    std::map<int, int> counts;
    for (const usdcc_npr::Segment& segment : segments)
        ++counts[levelOf(segment)];
    std::string all;
    for (const auto& [level, count] : counts)
        all += (all.empty() ? "" : ", ") + std::to_string(count) + " at " + std::to_string(level);
    return all.empty() ? "none" : all;
}

inline double distanceTo(const std::vector<usdcc_npr::Segment>& segments, const GfVec2d& p)
{
    double least = HUGE_VAL;
    for (const usdcc_npr::Segment& segment : segments)
    {
        const GfVec2d a(segment.p[0]), along = GfVec2d(segment.p[1]) - a;
        const double square = along.GetLengthSq();
        const double t = square > 0.0 ? std::clamp(GfDot(p - a, along) / square, 0.0, 1.0) : 0.0;
        least = std::min(least, (a + along * t - p).GetLength());
    }
    return least;
}

// Pixels a fifth apart, and both ends.
inline void walk(const std::vector<usdcc_npr::Segment>& segments,
                 const std::function<void(const GfVec2d&, const usdcc_npr::Segment&)>& use)
{
    for (const usdcc_npr::Segment& segment : segments)
    {
        const GfVec2d a(segment.p[0]), b(segment.p[1]);
        const int count = int((b - a).GetLength() * 5.0) + 1;
        for (int i = 0; i <= count; ++i)
            use(a + (b - a) * (double(i) / count), segment);
    }
}

// Whether two sets of lines cover each other.
inline void checkSame(const std::string& what, const std::vector<usdcc_npr::Segment>& a,
                      const std::vector<usdcc_npr::Segment>& b, double tolerance)
{
    size_t total = 0, off = 0;
    double worst = 0.0;
    for (const bool isBack : {false, true})
        walk(isBack ? b : a, [&](const GfVec2d& p, const usdcc_npr::Segment&) {
            const double distance = distanceTo(isBack ? a : b, p);
            ++total;
            off += distance > tolerance ? 1 : 0;
            worst = std::max(worst, distance);
        });
    check(total > 1000 && off == 0, what + ": " + text(double(total) / 5.0) + " pixels, " + std::to_string(off) +
                                        " places off, at worst " + text(worst));
}

// Whether each place of some lines is seen as `expected` says, which may say kAny.
inline void checkLevels(const std::string& what, const std::vector<usdcc_npr::Segment>& segments,
                        const std::function<int(const GfVec2d&)>& expected, size_t least = 200)
{
    size_t total = 0, wrong = 0;
    std::set<int> found;
    walk(segments, [&](const GfVec2d& p, const usdcc_npr::Segment& segment) {
        const int level = expected(p);
        if (level == kAny)
            return;
        ++total;
        wrong += levelOf(segment) != level ? 1 : 0;
        found.insert(levelOf(segment));
    });
    check(total >= least && wrong == 0,
          what + ": " + std::to_string(wrong) + " of " + std::to_string(total) + " places are wrong; " + levelsOf(segments));
}

// A border is found to a part of a pixel, and what is that close to one may be on either side.
inline constexpr double kBorder = 0.3;

// What a place is seen as if it is `inside` of a rectangle, and `outside` if not.
inline std::function<int(const GfVec2d&)> within(const Box& box, int inside, int outside)
{
    return [=](const GfVec2d& p) {
        const double depth = box.depthOf(p);
        return std::abs(depth) < kBorder ? kAny : depth > 0.0 ? inside : outside;
    };
}
