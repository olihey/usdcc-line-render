#include "tone.h"

#include "core/noise.h"

#include <pxr/base/work/loops.h>

#include <chrono>

using namespace pxr;

namespace {

// How much of the smoke between a place and the light counts: light also comes around it and through it.
constexpr double kShadow = 0.55;
// How much light a side gets that faces away from it.
constexpr double kAround = 0.2;
constexpr int kLightSteps = 26;
constexpr double kLightGrowth = 1.12;

}  // namespace

void extend(const Volume& volume, GfVec3d* low, GfVec3d* high)
{
    for (int corner = 0; corner < 8; ++corner)
    {
        const GfVec3d p = volume.toWorld.Transform(GfVec3d(corner & 1 ? volume.size[0] - 1 : 0, corner & 2 ? volume.size[1] - 1 : 0,
                                                           corner & 4 ? volume.size[2] - 1 : 0));
        for (int i = 0; i < 3; ++i)
        {
            (*low)[i] = std::min((*low)[i], p[i]);
            (*high)[i] = std::max((*high)[i], p[i]);
        }
    }
}

Camera cameraFor(const Volume& volume, int width, int height)
{
    GfVec3d low(1e30), high(-1e30);
    extend(volume, &low, &high);
    return cameraFor(low, high, width, height);
}

Camera cameraFor(const GfVec3d& low, const GfVec3d& high, int width, int height)
{
    const GfVec3d middle = 0.5 * (low + high), half = 0.5 * (high - low);
    Camera camera;
    camera.back = GfVec3d(0.3, 0.16, 1.0).GetNormalized();
    camera.right = GfCross(GfVec3d(0.0, 1.0, 0.0), camera.back).GetNormalized();
    camera.up = GfCross(camera.back, camera.right);
    camera.tanHalf = std::tan(0.5 * 30.0 * M_PI / 180.0);
    // Far enough for the box's corners, whichever of the picture's sides is the tight one.
    const double aspect = double(width) / double(height);
    double distance = 0.0;
    for (int corner = 0; corner < 8; ++corner)
    {
        const GfVec3d offset((corner & 1 ? half[0] : -half[0]), (corner & 2 ? half[1] : -half[1]), (corner & 4 ? half[2] : -half[2]));
        const double x = std::abs(GfDot(offset, camera.right)), y = std::abs(GfDot(offset, camera.up));
        distance = std::max(distance, std::max(x / (camera.tanHalf * aspect), y / camera.tanHalf) + GfDot(offset, camera.back));
    }
    camera.eye = middle + camera.back * distance * 1.04;
    return camera;
}

Marcher::Marcher(const Volume& volume, const Camera& camera, int width, int height, double thick, bool seesForm,
                 double strength)
    : _volume(volume), _camera(camera), _width(width), _height(height), _seesForm(seesForm)
{
    _toGrid = volume.toWorld.GetInverse();
    _eye = _toGrid.Transform(camera.eye);
    const GfVec3d axes[3] = {volume.toWorld.TransformDir(GfVec3d(1, 0, 0)), volume.toWorld.TransformDir(GfVec3d(0, 1, 0)),
                             volume.toWorld.TransformDir(GfVec3d(0, 0, 1))};
    const double voxel = std::min({axes[0].GetLength(), axes[1].GetLength(), axes[2].GetLength()});
    _step = 0.7 * voxel;

    // How much smoke the rays through the volume meet, on a coarse picture: the body of it is to be `thick`.
    std::vector<double> sums;
    const int coarse = 8;
    for (int y = coarse / 2; y < height; y += coarse)
        for (int x = coarse / 2; x < width; x += coarse)
        {
            const GfVec3d way = _ray(x + 0.5, y + 0.5);
            double near, far, sum = 0.0;
            if (!_span(_eye, way, &near, &far))
                continue;
            for (double t = near; t < far; t += 2.0 * _step)
                sum += double(volume.at(volume.density, _eye + way * t)) * 2.0 * _step;
            if (sum > 0.0)
                sums.push_back(sum);
        }
    if (sums.empty())
        return;
    std::sort(sums.begin(), sums.end());
    // Of the rays that meet more than a wisp, the one in the middle.
    const auto first = std::upper_bound(sums.begin(), sums.end(), 0.05 * sums.back());
    const double usual = *(first + (sums.end() - first) / 2);
    _strength = strength > 0.0 ? strength : thick / usual;

    // The smoke between each voxel and the light, with steps that grow: what is far away needs no detail.
    const auto start = std::chrono::steady_clock::now();
    _light = (camera.right * -0.55 + camera.up * 0.62 + camera.back * 0.56).GetNormalized();
    const GfVec3d way = _toGrid.TransformDir(_light);
    _shade.assign(volume.density.size(), 0.0f);
    WorkParallelForN(size_t(volume.size[2]), [&](size_t begin, size_t end) {
        for (size_t z = begin; z < end; ++z)
            for (int y = 0; y < volume.size[1]; ++y)
                for (int x = 0; x < volume.size[0]; ++x)
                {
                    const size_t i = volume.index(x, y, int(z));
                    // Around smoke too, for what is between voxels.
                    if (volume.density[i] <= 0.0f && volume.at(volume.density, GfVec3d(x - 0.5, y - 0.5, double(z) - 0.5)) <= 0.0f &&
                        volume.at(volume.density, GfVec3d(x + 0.5, y + 0.5, double(z) + 0.5)) <= 0.0f)
                        continue;
                    double sum = 0.0, t = 0.0, length = voxel;
                    for (int step = 0; step < kLightSteps; ++step)
                    {
                        sum += double(volume.at(volume.density, GfVec3d(x, y, double(z)) + way * (t + 0.5 * length))) * length;
                        t += length;
                        length *= kLightGrowth;
                    }
                    _shade[i] = float(sum);
                }
    });
    seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

GfVec3d Marcher::_ray(double x, double y) const
{
    const double aspect = double(_width) / double(_height);
    const GfVec3d way = (_camera.right * ((2.0 * x / _width - 1.0) * aspect * _camera.tanHalf) +
                         _camera.up * ((2.0 * y / _height - 1.0) * _camera.tanHalf) - _camera.back)
                            .GetNormalized();
    // A step of 1 along it is still 1 in the world.
    return _toGrid.TransformDir(way);
}

bool Marcher::_span(const GfVec3d& origin, const GfVec3d& way, double* near, double* far) const
{
    double from = 0.0, to = 1e30;
    for (int i = 0; i < 3; ++i)
    {
        const double high = double(_volume.size[i] - 1);
        if (std::abs(way[i]) < 1e-12)
        {
            if (origin[i] < 0.0 || origin[i] > high)
                return false;
            continue;
        }
        double a = -origin[i] / way[i], b = (high - origin[i]) / way[i];
        if (a > b)
            std::swap(a, b);
        from = std::max(from, a);
        to = std::min(to, b);
    }
    *near = from;
    *far = to;
    return from < to;
}

float Marcher::_litAt(const GfVec3d& place) const
{
    // Which way the smoke gets thinner here, in the world: the side of a billow that faces the light is lit, as
    // the side of a solid would be. That is what gives a puff its round lobes.
    const std::vector<float>& d = _volume.density;
    const GfVec3d rise(_volume.at(d, place + GfVec3d(1, 0, 0)) - _volume.at(d, place - GfVec3d(1, 0, 0)),
                       _volume.at(d, place + GfVec3d(0, 1, 0)) - _volume.at(d, place - GfVec3d(0, 1, 0)),
                       _volume.at(d, place + GfVec3d(0, 0, 1)) - _volume.at(d, place - GfVec3d(0, 0, 1)));
    GfVec3d out(0.0);
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i)
            out[j] -= _toGrid[j][i] * rise[i];
    const double length = out.GetLength();
    const double facing = !_seesForm ? 1.0 : length > 1e-9 ? 0.5 + 0.5 * GfDot(out, _light) / length : 0.5;
    return float(std::exp(-_strength * kShadow * double(_volume.at(_shade, place))) * (kAround + (1.0 - kAround) * facing));
}

ToneMap Marcher::toneMap() const
{
    ToneMap map;
    map.width = _width;
    map.height = _height;
    const size_t pixels = size_t(_width) * size_t(_height);
    map.alpha.assign(pixels, 0.0f);
    map.lit.assign(pixels, 0.0f);
    map.heat.assign(pixels, 0.0f);
    const bool hasHeat = !_volume.heat.empty();
    WorkParallelForN(size_t(_height), [&](size_t begin, size_t end) {
        for (size_t y = begin; y < end; ++y)
            for (int x = 0; x < _width; ++x)
            {
                const GfVec3d way = _ray(x + 0.5, double(y) + 0.5);
                double near, far;
                if (!_span(_eye, way, &near, &far))
                    continue;
                double clear = 1.0, lit = 0.0, heat = 0.0;
                // Rays do not all start at the same depth, or the steps would show as rings.
                for (double t = near + _step * usdcc_npr::unitOf(uint32_t(x), uint32_t(y), 7u); t < far && clear > 0.003; t += _step)
                {
                    const GfVec3d place = _eye + way * t;
                    const double density = double(_volume.at(_volume.density, place));
                    if (density <= 0.0)
                        continue;
                    const double seen = clear * (1.0 - std::exp(-_strength * density * _step));
                    lit += seen * double(_litAt(place));
                    if (hasHeat)
                        heat += seen * double(_volume.at(_volume.heat, place));
                    clear -= seen;
                }
                const size_t i = y * size_t(_width) + size_t(x);
                const double alpha = 1.0 - clear;
                map.alpha[i] = float(alpha);
                if (alpha > 1e-4)
                {
                    map.lit[i] = float(lit / alpha);
                    map.heat[i] = float(heat / alpha);
                }
            }
    });
    return map;
}

bool Marcher::_project(const GfVec3d& place, GfVec2f* pixel, double* depth) const
{
    const double aspect = double(_width) / double(_height);
    const GfVec3d world = _volume.toWorld.Transform(place) - _camera.eye;
    *depth = -GfDot(world, _camera.back);
    if (*depth <= 0.0)
        return false;
    *pixel = GfVec2f(float((GfDot(world, _camera.right) / (*depth * _camera.tanHalf * aspect) + 1.0) * 0.5 * _width),
                     float((GfDot(world, _camera.up) / (*depth * _camera.tanHalf) + 1.0) * 0.5 * _height));
    return true;
}

double Marcher::_clearTo(const GfVec3d& place) const
{
    const double distance = (_volume.toWorld.Transform(place) - _camera.eye).GetLength();
    const GfVec3d way = (place - _eye) / distance;
    double near, far, sum = 0.0;
    if (!_span(_eye, way, &near, &far))
        return 1.0;
    for (double t = near; t < distance; t += _step)
        sum += double(_volume.at(_volume.density, _eye + way * t)) * _step;
    return std::exp(-_strength * sum);
}

std::vector<Seed> Marcher::seeds(int count, double clear, int key) const
{
    std::vector<Seed> found;
    const size_t voxels = _volume.density.size();
    for (uint32_t tries = 0; int(found.size()) < count && tries < uint32_t(count) * 400u; ++tries)
    {
        // A voxel, kept as often as it has smoke.
        const size_t i = size_t(usdcc_npr::unitOf(tries, 1u, uint32_t(key)) * double(voxels)) % voxels;
        if (double(_volume.density[i]) <= usdcc_npr::unitOf(tries, 2u, uint32_t(key)))
            continue;
        const int x = int(i % size_t(_volume.size[0])), y = int(i / size_t(_volume.size[0]) % size_t(_volume.size[1])),
                  z = int(i / (size_t(_volume.size[0]) * size_t(_volume.size[1])));
        const GfVec3d place(x + usdcc_npr::unitOf(tries, 3u, uint32_t(key)) - 0.5, y + usdcc_npr::unitOf(tries, 4u, uint32_t(key)) - 0.5,
                            z + usdcc_npr::unitOf(tries, 5u, uint32_t(key)) - 0.5);
        GfVec2f pixel;
        double depth;
        if (!_project(place, &pixel, &depth))
            continue;
        if (pixel[0] < 0.0f || pixel[1] < 0.0f || pixel[0] >= float(_width) || pixel[1] >= float(_height))
            continue;
        // How much smoke is in front of it.
        if (_clearTo(place) < clear)
            continue;
        found.push_back({pixel, float(depth), _litAt(place), _volume.heat.empty() ? 0.0f : _volume.at(_volume.heat, place),
                         _volume.toWorld.Transform(place), uint32_t(found.size())});
    }
    return found;
}

bool Marcher::see(const GfVec3d& world, Seed* seed, float* density, float* clear) const
{
    const GfVec3d place = _toGrid.Transform(world);
    double depth;
    if (!_project(place, &seed->pixel, &depth))
        return false;
    if (seed->pixel[0] < 0.0f || seed->pixel[1] < 0.0f || seed->pixel[0] >= float(_width) || seed->pixel[1] >= float(_height))
        return false;
    seed->depth = float(depth);
    seed->world = world;
    seed->lit = _litAt(place);
    seed->heat = _volume.heat.empty() ? 0.0f : _volume.at(_volume.heat, place);
    *density = _volume.at(_volume.density, place);
    *clear = float(_clearTo(place));
    return true;
}

GfVec3d Marcher::flow(const GfVec3d& world) const
{
    if (_volume.velocity[0].empty())
        return GfVec3d(0.0);
    const GfVec3d place = _toGrid.Transform(world);
    return GfVec3d(_volume.at(_volume.velocity[0], place), _volume.at(_volume.velocity[1], place),
                   _volume.at(_volume.velocity[2], place));
}
