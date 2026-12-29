#include "core/toneMap.h"

#include "core/noise.h"
#include "core/paint.h"
#include "core/scene.h"

#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <vector>

using namespace pxr;

namespace ulr {

namespace {

// How much smoke a ray through the body of a volume meets that has no strength of its own: this hides all but 2 % of
// what is behind it.
constexpr double kThick = 4.0;
// How much of the smoke between a place and the light counts: light also comes around it and through it.
constexpr double kShadow = 0.55;
// How much light a side gets that faces away from it.
constexpr double kAround = 0.2;
// The steps to the light grow: what is far away needs no detail.
constexpr int kLightSteps = 26;
constexpr double kLightGrowth = 1.12;
// Of a voxel, between two places on a ray.
constexpr double kStep = 0.7;
// A ray ends where less than this is left to see.
constexpr double kLeast = 0.003;
// Rays along a side of the square that finds how much smoke there is.
constexpr int kProbes = 64;

class Smoke
{
public:
    Smoke(const Volume& volume, const GfMatrix4d& toWorld)
        : _volume(volume), _toWorld(volume.toObject * toWorld), _toGrid(_toWorld.GetInverse())
    {
        _voxel = std::min({_toWorld.GetRow3(0).GetLength(), _toWorld.GetRow3(1).GetLength(), _toWorld.GetRow3(2).GetLength()});
    }

    // Finds how much smoke lies between each voxel and the light, which is `light` away. False if cancelled.
    bool light(const GfVec3d& light, const std::function<bool()>& cancelled)
    {
        _light = light;
        _shade.assign(_volume.density.size(), 0.0f);
        const GfVec3d way = _toGrid.TransformDir(light);
        std::atomic<bool> isStopped{false};
        WorkParallelForN(size_t(_volume.size[2]), [&](size_t begin, size_t end) {
            for (int z = int(begin); z < int(end); ++z)
            {
                if (isStopped || (cancelled && cancelled()))
                {
                    isStopped = true;
                    return;
                }
                for (int y = 0; y < _volume.size[1]; ++y)
                    for (int x = 0; x < _volume.size[0]; ++x)
                        if (_isNearSmoke(x, y, z))
                            _shade[_volume.index(x, y, z)] = _smokeTo(GfVec3d(x, y, z), way);
            }
        });
        return !isStopped;
    }

    // How much smoke lies on the way through the body of the volume, for one who looks along `way`: of the rays that
    // meet more than a wisp, the one in the middle. 0 if there is none.
    double usual(const GfVec3d& way) const
    {
        // Rays through a square around the ball that the box is in.
        const GfVec3d middle = this->middle();
        double radius = 0.0;
        for (int corner = 0; corner < 8; ++corner)
            radius = std::max(radius, (_corner(corner) - middle).GetLength());
        GfVec3d right, up;
        way.BuildOrthonormalFrame(&right, &up);
        std::vector<double> sums;
        for (int row = 0; row < kProbes; ++row)
            for (int column = 0; column < kProbes; ++column)
            {
                const GfVec3d place = middle + right * (radius * (2.0 * (column + 0.5) / kProbes - 1.0)) +
                                      up * (radius * (2.0 * (row + 0.5) / kProbes - 1.0));
                const Ray ray(*this, place - way * radius, place + way * radius);
                double from, to, sum = 0.0;
                if (!span(ray, &from, &to))
                    continue;
                const double step = 2.0 * kStep * _voxel / ray.length;
                for (double t = from; t < to; t += step)
                {
                    const double part = std::min(step, to - t);
                    sum += densityAt(ray.at(t + 0.5 * part)) * part * ray.length;
                }
                if (sum > 0.0)
                    sums.push_back(sum);
            }
        if (sums.empty())
            return 0.0;
        std::sort(sums.begin(), sums.end());
        const auto first = std::upper_bound(sums.begin(), sums.end(), 0.05 * sums.back());
        return *(first + (sums.end() - first) / 2);
    }

    // From one place in the world to another, as places in the grid. Halfway along it is 0.5 in both.
    struct Ray
    {
        Ray(const Smoke& smoke, const GfVec3d& a, const GfVec3d& b)
            : start(smoke._toGrid.Transform(a)), way(smoke._toGrid.TransformDir(b - a)), length((b - a).GetLength())
        {
        }
        GfVec3d at(double t) const { return start + way * t; }

        GfVec3d start, way;
        double length;  // in the world
    };

    // The part of a ray that is in the box. False if none is.
    bool span(const Ray& ray, double* from, double* to) const
    {
        *from = 0.0;
        *to = 1.0;
        for (int i = 0; i < 3; ++i)
        {
            const double high = double(_volume.size[i] - 1);
            if (ray.way[i] == 0.0)
            {
                if (ray.start[i] < 0.0 || ray.start[i] > high)
                    return false;
                continue;
            }
            const double a = -ray.start[i] / ray.way[i], b = (high - ray.start[i]) / ray.way[i];
            *from = std::max(*from, std::min(a, b));
            *to = std::min(*to, std::max(a, b));
        }
        return *from < *to;
    }

    double densityAt(const GfVec3d& place) const { return std::max(double(_volume.at(_volume.density, place)), 0.0); }
    double heatAt(const GfVec3d& place) const
    {
        return _volume.heat.empty() ? 0.0 : double(_volume.at(_volume.heat, place));
    }

    double litAt(const GfVec3d& place, double strength) const
    {
        // The side of a billow that faces the light is lit, as that of something solid would be. That is what gives
        // smoke its round lobes. It faces to where the smoke gets thinner.
        GfVec3d rise;
        for (int i = 0; i < 3; ++i)
        {
            GfVec3d side(0.0);
            side[i] = 1.0;
            rise[i] = densityAt(place + side) - densityAt(place - side);
        }
        GfVec3d out(0.0);
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 3; ++i)
                out[j] -= _toGrid[j][i] * rise[i];
        const double length = out.GetLength();
        const double facing = length > 0.0 ? 0.5 + 0.5 * GfDot(out, _light) / length : 0.5;
        const double shade = double(_volume.at(_shade, place));
        return std::exp(-strength * kShadow * shade) * (kAround + (1.0 - kAround) * facing);
    }

    GfVec3d middle() const { return 0.5 * (_corner(0) + _corner(7)); }
    double voxel() const { return _voxel; }

private:
    GfVec3d _corner(int corner) const
    {
        return _toWorld.Transform(GfVec3d(corner & 1 ? _volume.size[0] - 1 : 0, corner & 2 ? _volume.size[1] - 1 : 0,
                                          corner & 4 ? _volume.size[2] - 1 : 0));
    }

    // Whether a voxel or one next to it has smoke. Places between voxels need what all of those around them have.
    bool _isNearSmoke(int x, int y, int z) const
    {
        if (_volume.density[_volume.index(x, y, z)] > 0.0f)
            return true;
        for (int k = std::max(z - 1, 0); k <= std::min(z + 1, _volume.size[2] - 1); ++k)
            for (int j = std::max(y - 1, 0); j <= std::min(y + 1, _volume.size[1] - 1); ++j)
                for (int i = std::max(x - 1, 0); i <= std::min(x + 1, _volume.size[0] - 1); ++i)
                    if (_volume.density[_volume.index(i, j, k)] > 0.0f)
                        return true;
        return false;
    }

    // `way` is a length of 1 in the world.
    float _smokeTo(const GfVec3d& place, const GfVec3d& way) const
    {
        double sum = 0.0, t = 0.0, length = _voxel;
        for (int step = 0; step < kLightSteps; ++step)
        {
            sum += densityAt(place + way * (t + 0.5 * length)) * length;
            t += length;
            length *= kLightGrowth;
        }
        return float(sum);
    }

    const Volume& _volume;
    GfMatrix4d _toWorld, _toGrid;
    double _voxel;  // its shortest side in the world
    GfVec3d _light{0.0};
    std::vector<float> _shade;  // for each voxel: the smoke between it and the light
};

}  // namespace

bool makeToneMap(const Volume& volume, const GfMatrix4d& toWorld, const Frame& frame, const Scene* scene,
                 double strength, const std::function<bool()>& cancelled, ToneMap* map)
{
    const int width = frame.width, height = frame.height;
    map->alpha = map->lit = map->heat = Field(width, height);
    map->depth = Field(width, height, 1.0f);
    map->strength = 0.0;
    const GfMatrix4d place = volume.toObject * toWorld;
    const double size = place.GetDeterminant3();
    if (!volume.isValid() || !std::isfinite(size) || size == 0.0)
        return true;

    Smoke smoke(volume, toWorld);
    const GfMatrix4d worldToClip = frame.view * frame.projection, clipToWorld = worldToClip.GetInverse();
    const auto worldOf = [&](double u, double v, double z) { return clipToWorld.Transform(GfVec3d(u, v, z)); };
    if (!(strength > 0.0))
    {
        // As the camera looks at the middle of it, or straight ahead if that is behind the camera.
        const GfVec3d middle = smoke.middle();
        const GfVec4d clip = GfVec4d(middle[0], middle[1], middle[2], 1.0) * worldToClip;
        const double u = clip[3] > 0.0 ? clip[0] / clip[3] : 0.0, v = clip[3] > 0.0 ? clip[1] / clip[3] : 0.0;
        const double usual = smoke.usual((worldOf(u, v, 1.0) - worldOf(u, v, -1.0)).GetNormalized());
        if (usual <= 0.0)
            return true;
        strength = kThick / usual;
    }
    map->strength = strength;
    if (!smoke.light(frame.view.GetInverse().TransformDir(GfVec3d(kLight)).GetNormalized(), cancelled))
        return false;

    const bool hasSurfaces = scene && frame.settings.hideOccluded;
    std::atomic<bool> isStopped{false};
    WorkParallelForN(size_t(height), [&](size_t begin, size_t end) {
        for (int y = int(begin); y < int(end); ++y)
        {
            if (isStopped || (cancelled && cancelled()))
            {
                isStopped = true;
                return;
            }
            for (int x = 0; x < width; ++x)
            {
                // Everything goes by the pixel of the whole picture, so a part of it is the same by itself.
                const int column = x - frame.window.GetMinX(), row = y - frame.window.GetMinY();
                const double u = 2.0 * (column + 0.5) / frame.window.GetWidth() - 1.0;
                const double v = 2.0 * (row + 0.5) / frame.window.GetHeight() - 1.0;
                const GfVec3d first = worldOf(u, v, -1.0), last = worldOf(u, v, 1.0);
                const Smoke::Ray ray(smoke, first, last);
                double from, to;
                if (!smoke.span(ray, &from, &to))
                    continue;
                if (hasSurfaces)
                    to *= scene->firstHit(first, first + (last - first) * to);
                const double step = kStep * smoke.voxel() / ray.length;
                double clear = 1.0, lit = 0.0, heat = 0.0, distance = 0.0;
                // Rays do not all take their steps at the same depth, or those would show as rings.
                double part = step * unitOf(uint32_t(column), uint32_t(row), 7u);
                for (double t = from; t < to && clear > kLeast; t += part, part = step)
                {
                    const double length = std::min(part, to - t), middle = t + 0.5 * length;
                    const GfVec3d here = ray.at(middle);
                    const double density = smoke.densityAt(here);
                    if (density <= 0.0)
                        continue;
                    const double seen = clear * (1.0 - std::exp(-strength * density * length * ray.length));
                    lit += seen * smoke.litAt(here, strength);
                    heat += seen * smoke.heatAt(here);
                    distance += seen * middle;
                    clear -= seen;
                }
                const double alpha = 1.0 - clear;
                if (alpha < 1e-4)
                    continue;
                map->alpha.set(x, y) = float(alpha);
                map->lit.set(x, y) = float(lit / alpha);
                map->heat.set(x, y) = float(heat / alpha);
                const double z = worldToClip.Transform(first + (last - first) * (distance / alpha))[2];
                map->depth.set(x, y) = float(std::clamp(z * 0.5 + 0.5, 0.0, 1.0));
            }
        }
    });
    return !isStopped;
}

}  // namespace ulr
