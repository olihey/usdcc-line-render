#include "core/toneMap.h"

#include "core/noise.h"
#include "core/paint.h"
#include "core/scene.h"

#include <pxr/base/gf/vec4d.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <atomic>
#include <cmath>

using namespace pxr;

namespace usdcc_npr {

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
// The same where only how much smoke there is counts.
constexpr double kCoarseStep = 1.4;
// A ray ends where less than this is left to see.
constexpr double kLeast = 0.003;
// Rays along a side of the square that finds how much smoke there is.
constexpr int kProbes = 64;
// Places along a side of the box that say where its smoke is.
constexpr int kSpreadPlaces = 64;

}  // namespace

Smoke::Smoke(const Volume& volume, const GfMatrix4d& toWorld, const Frame& frame, double strength, double hottest)
    : _volume(volume), _toWorld(volume.toObject * toWorld)
{
    const double size = _toWorld.GetDeterminant3();
    if (!volume.isValid() || !std::isfinite(size) || size == 0.0)
        return;
    _toGrid = _toWorld.GetInverse();
    _voxel = std::min({_toWorld.GetRow3(0).GetLength(), _toWorld.GetRow3(1).GetLength(), _toWorld.GetRow3(2).GetLength()});
    if (!volume.heat.empty())
        _hottest = hottest > 0.0 ? hottest
                                 : std::max(double(*std::max_element(volume.heat.begin(), volume.heat.end())), 0.0);
    if (strength > 0.0)
    {
        _strength = strength;
        return;
    }
    // As the camera looks at the middle of it, or straight ahead if that is behind the camera.
    const GfMatrix4d worldToClip = frame.view * frame.projection, clipToWorld = worldToClip.GetInverse();
    const GfVec3d at = middle();
    const GfVec4d clip = GfVec4d(at[0], at[1], at[2], 1.0) * worldToClip;
    const double u = clip[3] > 0.0 ? clip[0] / clip[3] : 0.0, v = clip[3] > 0.0 ? clip[1] / clip[3] : 0.0;
    const double usual = _usual(
        (clipToWorld.Transform(GfVec3d(u, v, 1.0)) - clipToWorld.Transform(GfVec3d(u, v, -1.0))).GetNormalized());
    _strength = usual > 0.0 ? kThick / usual : 0.0;
}

GfVec3d Smoke::_corner(int corner) const
{
    return _toWorld.Transform(GfVec3d(corner & 1 ? _volume.size[0] - 1 : 0, corner & 2 ? _volume.size[1] - 1 : 0,
                                      corner & 4 ? _volume.size[2] - 1 : 0));
}

Smoke::Ray Smoke::_rayOf(const GfVec3d& from, const GfVec3d& to) const
{
    return {_toGrid.Transform(from), _toGrid.TransformDir(to - from), (to - from).GetLength()};
}

bool Smoke::_span(const Ray& ray, double* from, double* to) const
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

GfVec2d Smoke::spreadOn(const GfVec3d& from, const GfVec3d& way) const
{
    if (_strength <= 0.0)
        return GfVec2d(0.0);
    int step[3];
    for (int i = 0; i < 3; ++i)
        step[i] = std::max(_volume.size[i] / kSpreadPlaces, 1);
    double all = 0.0, sum = 0.0, squares = 0.0;
    for (int z = 0; z < _volume.size[2]; z += step[2])
        for (int y = 0; y < _volume.size[1]; y += step[1])
            for (int x = 0; x < _volume.size[0]; x += step[0])
                if (const double density = double(_volume.density[_volume.index(x, y, z)]); density > 0.0)
                {
                    const double at = GfDot(_toWorld.Transform(GfVec3d(x, y, z)) - from, way);
                    all += density;
                    sum += density * at;
                    squares += density * at * at;
                }
    if (!(all > 0.0))
        return GfVec2d(0.0);
    const double middle = sum / all;
    return GfVec2d(middle, std::sqrt(std::max(squares / all - middle * middle, 0.0)));
}

double Smoke::_smokeOn(const Ray& ray, double from, double to, double voxels) const
{
    const double step = voxels * _voxel / ray.length;
    double sum = 0.0;
    for (double t = from; t < to; t += step)
    {
        const double part = std::min(step, to - t);
        sum += _densityAt(ray.at(t + 0.5 * part)) * part * ray.length;
    }
    return sum;
}

double Smoke::clearOn(const GfVec3d& from, const GfVec3d& to) const
{
    double first, last;
    if (_strength <= 0.0)
        return 1.0;
    const Ray ray = _rayOf(from, to);
    if (!(ray.length > 0.0) || !_span(ray, &first, &last))
        return 1.0;
    return std::exp(-_strength * _smokeOn(ray, first, last, kCoarseStep));
}

bool Smoke::findClear(const GfVec3d& from, const GfVec3d& to, double clear, GfVec3d* place) const
{
    double first, last;
    const Ray ray = _rayOf(from, to);
    if (_strength <= 0.0 || !(ray.length > 0.0) || !_span(ray, &first, &last))
        return false;
    // The same steps as those of clearOn().
    const double step = kCoarseStep * _voxel / ray.length, wanted = -std::log(std::max(clear, 1e-6)) / _strength;
    double sum = 0.0;
    for (double t = first; t < last; t += step)
    {
        const double part = std::min(step, last - t);
        const double more = _densityAt(ray.at(t + 0.5 * part)) * part * ray.length;
        if (more > 0.0 && sum + more >= wanted)
        {
            // Not before the middle of the step: there is smoke at that, and before it maybe not yet.
            *place = from + (to - from) * (t + part * std::max((wanted - sum) / more, 0.5));
            return true;
        }
        sum += more;
    }
    return false;
}

double Smoke::_usual(const GfVec3d& way) const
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
            const Ray ray = _rayOf(place - way * radius, place + way * radius);
            double from, to;
            if (!_span(ray, &from, &to))
                continue;
            if (const double sum = _smokeOn(ray, from, to, kCoarseStep); sum > 0.0)
                sums.push_back(sum);
        }
    if (sums.empty())
        return 0.0;
    // Of the rays that meet more than a wisp, the one in the middle.
    std::sort(sums.begin(), sums.end());
    const auto first = std::upper_bound(sums.begin(), sums.end(), 0.05 * sums.back());
    return *(first + (sums.end() - first) / 2);
}

bool Smoke::_isNearSmoke(int x, int y, int z) const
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

bool Smoke::_findShade(const GfVec3d& light, const std::function<bool()>& cancelled, std::vector<float>* shade) const
{
    shade->assign(_volume.density.size(), 0.0f);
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
                {
                    if (!_isNearSmoke(x, y, z))
                        continue;
                    double sum = 0.0, t = 0.0, length = _voxel;
                    for (int step = 0; step < kLightSteps; ++step)
                    {
                        sum += _densityAt(GfVec3d(x, y, z) + way * (t + 0.5 * length)) * length;
                        t += length;
                        length *= kLightGrowth;
                    }
                    (*shade)[_volume.index(x, y, z)] = float(sum);
                }
        }
    });
    return !isStopped;
}

double Smoke::_litAt(const GfVec3d& place, const GfVec3d& light, const std::vector<float>& shade) const
{
    // The side of a billow that faces the light is lit, as that of something solid would be. That is what gives
    // smoke its round lobes. It faces to where the smoke gets thinner.
    GfVec3d rise;
    for (int i = 0; i < 3; ++i)
    {
        GfVec3d side(0.0);
        side[i] = 1.0;
        rise[i] = _densityAt(place + side) - _densityAt(place - side);
    }
    GfVec3d out(0.0);
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i)
            out[j] -= _toGrid[j][i] * rise[i];
    const double length = out.GetLength();
    const double facing = length > 0.0 ? 0.5 + 0.5 * GfDot(out, light) / length : 0.5;
    return std::exp(-_strength * kShadow * double(_volume.at(shade, place))) * (kAround + (1.0 - kAround) * facing);
}

bool Smoke::look(const Frame& frame, const Scene* scene, const std::function<bool()>& cancelled, ToneMap* map) const
{
    const int width = frame.width, height = frame.height;
    map->alpha = map->whole = map->lit = map->heat = Field(width, height);
    map->depth = Field(width, height, 1.0f);
    if (_strength <= 0.0)
        return true;
    const GfVec3d light = frame.view.GetInverse().TransformDir(GfVec3d(kLight)).GetNormalized();
    std::vector<float> shade;
    if (!_findShade(light, cancelled, &shade))
        return false;

    const GfMatrix4d worldToClip = frame.view * frame.projection, clipToWorld = worldToClip.GetInverse();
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
                const GfVec3d first = clipToWorld.Transform(GfVec3d(u, v, -1.0));
                const GfVec3d last = clipToWorld.Transform(GfVec3d(u, v, 1.0));
                const Ray ray = _rayOf(first, last);
                double from, whole;
                if (!_span(ray, &from, &whole))
                    continue;
                const double to = hasSurfaces ? whole * scene->firstHit(first, first + (last - first) * whole) : whole;
                const double step = kStep * _voxel / ray.length;
                double clear = 1.0, lit = 0.0, heat = 0.0, distance = 0.0, alpha = 0.0;
                // Light comes through smoke as the material of that has it, which may be less thick than the paint.
                const bool glows = _volume.glows && _hottest > 0.0;
                double through = glows ? 1.0 : 0.0;
                // Rays do not all take their steps at the same depth, or those would show as rings.
                double part = step * unitOf(uint32_t(column), uint32_t(row), 7u);
                for (double t = from; t < whole && (clear > kLeast || through > kLeast); t += part, part = step)
                {
                    // One step ends where the surface is.
                    const bool isSeen = t < to;
                    part = std::min(part, (isSeen ? to : whole) - t);
                    const double middle = t + 0.5 * part;
                    const GfVec3d here = ray.at(middle);
                    const double density = _densityAt(here);
                    if (glows)
                    {
                        const double length = part * ray.length;
                        heat += through * std::max(double(_volume.at(_volume.heat, here)), 0.0) * length;
                        through *= std::exp(-double(_volume.dims) * density * length);
                    }
                    if (density <= 0.0)
                        continue;
                    const double seen = clear * (1.0 - std::exp(-_strength * density * part * ray.length));
                    lit += seen * _litAt(here, light, shade);
                    if (_hottest > 0.0 && !glows)
                        heat += seen * std::clamp(double(_volume.at(_volume.heat, here)) / _hottest, 0.0, 1.0);
                    clear -= seen;
                    if (!isSeen)
                        continue;
                    distance += seen * middle;
                    alpha += seen;
                }
                const double all = 1.0 - clear;
                if (all < 1e-4)
                    continue;
                map->whole.set(x, y) = float(all);
                map->lit.set(x, y) = float(lit / all);
                map->heat.set(x, y) = float(glows ? heat / (1.0 + heat) : heat / all);
                if (alpha < 1e-4)
                    continue;
                map->alpha.set(x, y) = float(alpha);
                const double z = worldToClip.Transform(first + (last - first) * (distance / alpha))[2];
                map->depth.set(x, y) = float(std::clamp(z * 0.5 + 0.5, 0.0, 1.0));
            }
        }
    });
    return !isStopped;
}

}  // namespace usdcc_npr
