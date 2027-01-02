#include "core/surfaceTone.h"

#include "core/noise.h"
#include "core/paint.h"
#include "core/scene.h"

#include <pxr/base/gf/bbox3d.h>
#include <pxr/base/gf/range3d.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <set>

using namespace pxr;

namespace usdcc_npr {

namespace {

// How far the rays go that say how open a place is: a part of the size of all that throws shadows.
constexpr double kReach = 0.18;
// How light a place is that faces the light, and how much an open one gets from everywhere else. Together a bit more
// than all, so that the paper stays white around the lightest place and not only there.
constexpr double kSun = 0.78, kSky = 0.34;
// Below 1 light fades later towards the side of a round shape, and quicker at its end.
constexpr double kSunFade = 0.8;
// The brightness of white paint. Common materials have it when they are not told another one.
constexpr double kPaper = 0.8;
// The angle between one ray and the next, which spreads any number of them evenly.
constexpr double kGoldenAngle = 2.399963229728653;

// Around everything that throws shadows.
GfRange3d shadingBounds(const Scene& scene)
{
    GfRange3d bounds;
    for (const Instance& instance : scene.instances())
        if (instance.shades && !instance.mesh->triangles().empty())
            bounds.UnionWith(GfBBox3d(instance.mesh->bounds(), instance.transform).ComputeAlignedRange());
    return bounds;
}

// Turns normals of a mesh into those of one of its instances, not yet of length 1. Those of a mirrored one look inside:
// who asks turns them to the side that is seen. It needs no inverse of the transform, which one that is nearly flat has
// not in good numbers.
class NormalTransform
{
public:
    explicit NormalTransform(const GfMatrix4d& transform)
    {
        const GfVec3d x = transform.GetRow3(0), y = transform.GetRow3(1), z = transform.GetRow3(2);
        _x = GfCross(y, z);
        _y = GfCross(z, x);
        _z = GfCross(x, y);
    }
    GfVec3d operator()(const GfVec3d& n) const { return _x * n[0] + _y * n[1] + _z * n[2]; }

private:
    GfVec3d _x, _y, _z;
};

// Looks at the pixels of a frame.
class Looker
{
public:
    Looker(const Scene& scene, const Frame& frame, const std::vector<char>& wanted)
        : _scene(scene), _frame(frame), _wanted(wanted), _toClip(frame.view * frame.projection),
          _toWorld(_toClip.GetInverse())
    {
    }

    bool run(const std::function<bool()>& cancelled, SurfaceTone* tone) const
    {
        tone->width = _frame.width;
        tone->height = _frame.height;
        tone->places.assign(size_t(_frame.width) * size_t(_frame.height), {});
        tone->dark = Field(_frame.width, _frame.height);
        if (std::find(_wanted.begin(), _wanted.end(), char(1)) == _wanted.end())
            return true;
        if (!forPixels(cancelled, tone, [&](int x, int y, SurfaceTone::Place* place) { *place = _look(x, y); }))
            return false;

        // Of the meshes that are seen only: there may be many more.
        std::set<int> seen;
        for (const SurfaceTone::Place& place : tone->places)
            if (isWanted(place) && (seen.empty() || *seen.rbegin() != place.instance))
                seen.insert(place.instance);
        for (const int instance : seen)
        {
            if (cancelled && cancelled())
                return false;
            _scene.instances()[size_t(instance)].mesh->cornerNormals();
        }
        return forPixels(cancelled, tone, [&](int x, int y, SurfaceTone::Place* place) {
            if (isWanted(*place))
                place->normal = GfVec3f(facingAt(x, y, *place).round);
        });
    }

protected:
    // Which way a place faces, in the world and on the side that is seen.
    struct Facing
    {
        GfVec3d here, flat, round;  // where it is, and that of the triangle and of the shape it stands for
    };

    template <class Do>
    static bool forPixels(const std::function<bool()>& cancelled, SurfaceTone* tone, Do&& run)
    {
        std::atomic<bool> isStopped{false};
        WorkParallelForN(size_t(tone->height), [&](size_t begin, size_t end) {
            for (size_t y = begin; y < end; ++y)
            {
                if (isStopped || (cancelled && cancelled()))
                {
                    isStopped = true;
                    return;
                }
                for (int x = 0; x < tone->width; ++x)
                    run(x, int(y), &tone->places[y * size_t(tone->width) + size_t(x)]);
            }
        });
        return !isStopped;
    }

    bool isWanted(const SurfaceTone::Place& place) const
    {
        return place.instance >= 0 && size_t(place.instance) < _wanted.size() && _wanted[size_t(place.instance)];
    }

    // On the near plane at the middle of a pixel, or on the far one. Everything goes by the pixel of the whole picture,
    // so a part of it is the same by itself.
    GfVec3d _through(int x, int y, double depth) const
    {
        const double u = 2.0 * (x + 0.5 - _frame.window.GetMinX()) / _frame.window.GetWidth() - 1.0;
        const double v = 2.0 * (y + 0.5 - _frame.window.GetMinY()) / _frame.window.GetHeight() - 1.0;
        return _toWorld.Transform(GfVec3d(u, v, depth));
    }

    SurfaceTone::Place _look(int x, int y) const
    {
        SurfaceTone::Place place;
        const Seen seen = _scene.firstSeen(_through(x, y, -1.0), _through(x, y, 1.0));
        if (seen.instance < 0 || seen.isBehindClear)
            return place;
        place.instance = seen.instance;
        place.triangle = seen.triangle;
        const Mesh& mesh = *_scene.instances()[size_t(seen.instance)].mesh;
        const GfVec3d parts = _partsOf(seen);
        const GfVec3i& corners = mesh.triangles()[size_t(seen.triangle)];
        GfVec3d own(0.0);
        for (int i = 0; i < 3; ++i)
            own += GfVec3d(mesh.points()[size_t(corners[i])]) * parts[i];
        place.own = GfVec3f(own);
        const GfVec4d clip = GfVec4d(seen.place[0], seen.place[1], seen.place[2], 1.0) * _toClip;
        place.depth = clip[3] > 0.0 ? std::clamp(float(0.5 * clip[2] / clip[3] + 0.5), 0.0f, 1.0f) : 0.0f;
        return place;
    }

    // How much of each corner of its triangle a place has. They add up to 1.
    GfVec3d _partsOf(const Seen& seen) const
    {
        const Instance& instance = _scene.instances()[size_t(seen.instance)];
        const GfVec3i& corners = instance.mesh->triangles()[size_t(seen.triangle)];
        const GfVec3d a = instance.point(corners[0]);
        return _partsOf(seen.place - a, instance.point(corners[1]) - a, instance.point(corners[2]) - a);
    }
    static GfVec3d _partsOf(const GfVec3d& place, const GfVec3d& ab, const GfVec3d& ac)
    {
        const GfVec3d normal = GfCross(ab, ac);
        const double all = normal.GetLengthSq();
        if (!(all > 0.0))
            return GfVec3d(1.0, 0.0, 0.0);
        const double second = std::clamp(GfDot(GfCross(place, ac), normal) / all, 0.0, 1.0);
        const double third = std::clamp(GfDot(GfCross(ab, place), normal) / all, 0.0, 1.0 - second);
        return GfVec3d(1.0 - second - third, second, third);
    }

protected:
    Facing facingAt(int x, int y, const SurfaceTone::Place& place) const
    {
        const Instance& instance = _scene.instances()[size_t(place.instance)];
        const Mesh& mesh = *instance.mesh;
        const size_t triangle = size_t(place.triangle);
        const NormalTransform toWorld(instance.transform);
        const GfVec3d here = instance.transform.Transform(GfVec3d(place.own));
        GfVec3d flat = toWorld(mesh.triangleNormals()[triangle]);
        const GfVec3d toEye = _through(x, y, -1.0) - here;
        if (!(flat.Normalize() > 0.0))
            flat = toEye.GetNormalized();
        const double side = GfDot(flat, toEye) < 0.0 ? -1.0 : 1.0;
        flat *= side;
        const GfVec3i& corners = mesh.triangles()[triangle];
        const GfVec3d a(mesh.points()[size_t(corners[0])]);
        const GfVec3d parts = _partsOf(GfVec3d(place.own) - a, GfVec3d(mesh.points()[size_t(corners[1])]) - a,
                                       GfVec3d(mesh.points()[size_t(corners[2])]) - a);
        const GfVec3f* const normals = &mesh.cornerNormals()[triangle * 3];
        GfVec3d normal(0.0);
        for (int i = 0; i < 3; ++i)
            normal += GfVec3d(normals[i]) * parts[i];
        normal = toWorld(normal) * side;
        if (!(normal.Normalize() > 0.0))
            normal = flat;
        return {here, flat, normal};
    }

    const Scene& _scene;
    const Frame& _frame;
    const std::vector<char>& _wanted;

private:
    GfMatrix4d _toClip, _toWorld;
};

class Toner : public Looker
{
public:
    Toner(const Scene& scene, const Frame& frame, const std::vector<char>& wanted, const std::optional<GfVec3d>& light,
          int rays)
        : Looker(scene, frame, wanted), _rays(rays), _shading(shadingBounds(scene)),
          _size(_shading.IsEmpty() ? 0.0 : _shading.GetSize().GetLength())
    {
        const double length = light ? light->GetLength() : 0.0;
        _light = length > 0.0 && std::isfinite(length)
                     ? *light / length
                     : frame.view.GetInverse().TransformDir(GfVec3d(kLight)).GetNormalized();
    }

    bool run(const std::vector<char>& where, const std::function<bool()>& cancelled, SurfaceTone* tone) const
    {
        return forPixels(cancelled, tone, [&](int x, int y, SurfaceTone::Place* place) {
            if (isWanted(*place) && (where.empty() || where[size_t(y) * size_t(tone->width) + size_t(x)]))
                tone->dark.set(x, y) = _darkAt(x, y, *place);
        });
    }

private:
    float _darkAt(int x, int y, const SurfaceTone::Place& place) const
    {
        const auto [here, flat, normal] = facingAt(x, y, place);
        const Faces faces{{place.instance, place.instance}, {place.triangle, -1}};
        double sun = std::max(GfDot(normal, _light), 0.0);
        if (sun > 0.0 && _size > 0.0)
        {
            // Out of all that throws shadows, from wherever this is.
            const double way = (here - _shading.GetMidpoint()).GetLength() + _size;
            if (_scene.shaded(here, here + _light * way, faces))
                sun = 0.0;
        }
        const double lit = kSun * std::pow(sun, kSunFade) + kSky * _openAt(x, y, here, normal, flat, faces);
        const Instance& instance = _scene.instances()[size_t(place.instance)];
        double seen = 1.0;
        if (instance.colors)
        {
            const MarkEdits& marks = instance.mesh->placement.styles[size_t(instance.styles)].marks;
            // Paint and paper have the color themselves.
            const double much = isInColor(marks.marks.value_or(SurfaceMarks::kNone)) ? 0.0 : double(marks.materialPart());
            seen = 1.0 - much * (1.0 - lightnessOf(double(luminanceOf(colorOf(instance, place.triangle)))));
        }
        return float(1.0 - std::clamp(lit, 0.0, 1.0) * seen);
    }

    // How much of what is around a place it sees, from 0 to 1. What is straight above it counts most.
    double _openAt(int x, int y, const GfVec3d& here, const GfVec3d& normal, const GfVec3d& flat,
                   const Faces& faces) const
    {
        if (!(_size > 0.0))
            return 1.0;
        const GfVec3d other = std::abs(normal[2]) < 0.9 ? GfVec3d(0.0, 0.0, 1.0) : GfVec3d(1.0, 0.0, 0.0);
        const GfVec3d aside = GfCross(normal, other).GetNormalized();
        const GfVec3d across = GfCross(normal, aside);
        // Each pixel turns its rays, or all would miss the same things and that would show as bands.
        const uint32_t column = uint32_t(x - _frame.window.GetMinX()), row = uint32_t(y - _frame.window.GetMinY());
        const double turn = 2.0 * M_PI * unitOf(column, row, 11u);
        int open = 0;
        for (int i = 0; i < _rays; ++i)
        {
            const double part = (i + 0.5) / _rays, out = std::sqrt(part), angle = turn + kGoldenAngle * i;
            GfVec3d way = (aside * std::cos(angle) + across * std::sin(angle)) * out + normal * std::sqrt(1.0 - part);
            // A ray into the triangle would meet the other side of a round shape, which is not in its way.
            if (const double above = GfDot(way, flat); above < 0.0)
                way -= flat * (2.0 * above);
            open += _scene.shaded(here, here + way * (kReach * _size), faces) ? 0 : 1;
        }
        return double(open) / _rays;
    }

    int _rays;
    GfRange3d _shading;
    double _size;  // of that. 0 if nothing throws shadows
    GfVec3d _light;
};

// The lightness of the CIE, from 0 to 1. The eye sees more of a difference between dark colors than between light ones.
double lightnessOfLuminance(double y)
{
    return y > 216.0 / 24389.0 ? 1.16 * std::cbrt(y) - 0.16 : y * 24389.0 / 2700.0;
}

}  // namespace

double lightnessOf(double brightness)
{
    return std::min(lightnessOfLuminance(std::max(brightness, 0.0)) / lightnessOfLuminance(kPaper), 1.0);
}

bool findSurfaces(const Scene& scene, const Frame& frame, const std::vector<char>& wanted,
                  const std::function<bool()>& cancelled, SurfaceTone* tone)
{
    return Looker(scene, frame, wanted).run(cancelled, tone);
}

bool findSurfaceTone(const Scene& scene, const Frame& frame, const std::vector<char>& wanted,
                     const std::optional<GfVec3d>& light, int rays, const std::vector<char>& where,
                     const std::function<bool()>& cancelled, SurfaceTone* tone)
{
    if (std::find(wanted.begin(), wanted.end(), char(1)) == wanted.end())
        return true;
    return Toner(scene, frame, wanted, light, rays).run(where, cancelled, tone);
}

}  // namespace usdcc_npr
