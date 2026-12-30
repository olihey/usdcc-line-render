#include "plume.h"

#include "core/noise.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>

using namespace pxr;
using usdcc_npr::noise;

namespace {

constexpr int kSteps = 2, kRounds = 40;

template <class Do>
void slices(int count, Do&& each)
{
    WorkParallelForN(size_t(count), [&](size_t begin, size_t end) {
        for (size_t z = begin; z < end; ++z)
            each(int(z));
    });
}

}  // namespace

float Plume::Grid::sample(float x, float y, float z, float* low, float* high) const
{
    const float p[3] = {x - offset[0], y - offset[1], z - offset[2]};
    int cell[3];
    float t[3];
    for (int i = 0; i < 3; ++i)
    {
        const float at = std::clamp(p[i], 0.0f, float(size[i] - 1));
        cell[i] = std::min(int(at), size[i] - 2);
        t[i] = at - float(cell[i]);
    }
    const float* v = &values[index(cell[0], cell[1], cell[2])];
    const size_t row = size_t(size[0]), slab = row * size_t(size[1]);
    const float c[8] = {v[0], v[1], v[row], v[row + 1], v[slab], v[slab + 1], v[slab + row], v[slab + row + 1]};
    if (low)
    {
        *low = *std::min_element(c, c + 8);
        *high = *std::max_element(c, c + 8);
    }
    const auto mix = [](float a, float b, float s) { return a + (b - a) * s; };
    return mix(mix(mix(c[0], c[1], t[0]), mix(c[2], c[3], t[0]), t[1]),
               mix(mix(c[4], c[5], t[0]), mix(c[6], c[7], t[0]), t[1]), t[2]);
}

Plume::Grid Plume::_make(int x, int y, int z, float ox, float oy, float oz) const
{
    return {{x, y, z}, {ox, oy, oz}, std::vector<float>(size_t(x) * size_t(y) * size_t(z), 0.0f)};
}

Plume::Plume(int nx, int ny, int nz, const Kind& kind)
    : _n{nx, ny, nz}, _kind(kind), _u(_make(nx + 1, ny, nz, 0.0f, 0.5f, 0.5f)), _v(_make(nx, ny + 1, nz, 0.5f, 0.0f, 0.5f)),
      _w(_make(nx, ny, nz + 1, 0.5f, 0.5f, 0.0f)), _density(_make(nx, ny, nz, 0.5f, 0.5f, 0.5f)), _heat(_density),
      _pressure(_density.values.size(), 0.0f)
{
}

void Plume::_wayAt(float x, float y, float z, float* way) const
{
    way[0] = _u.sample(x, y, z);
    way[1] = _v.sample(x, y, z);
    way[2] = _w.sample(x, y, z);
}

void Plume::_carry(Grid* grid, float dt) const
{
    const auto back = [&](float x, float y, float z, float time, float* from) {
        float way[3];
        _wayAt(x, y, z, way);
        _wayAt(x - 0.5f * time * way[0], y - 0.5f * time * way[1], z - 0.5f * time * way[2], way);
        from[0] = x - time * way[0];
        from[1] = y - time * way[1];
        from[2] = z - time * way[2];
    };
    const Grid old = *grid;
    Grid there = old, out = old;
    const auto each = [&](Grid* to, auto&& value) {
        slices(old.size[2], [&](int z) {
            for (int y = 0; y < old.size[1]; ++y)
                for (int x = 0; x < old.size[0]; ++x)
                    to->values[old.index(x, y, z)] =
                        value(old.index(x, y, z), float(x) + old.offset[0], float(y) + old.offset[1], float(z) + old.offset[2]);
        });
    };
    each(&there, [&](size_t, float x, float y, float z) {
        float from[3];
        back(x, y, z, dt, from);
        return old.sample(from[0], from[1], from[2]);
    });
    each(&out, [&](size_t i, float x, float y, float z) {
        float from[3], to[3], low, high;
        back(x, y, z, dt, from);
        back(x, y, z, -dt, to);
        old.sample(from[0], from[1], from[2], &low, &high);
        const float again = there.sample(to[0], to[1], to[2]);
        return std::clamp(there.values[i] + 0.5f * (old.values[i] - again), low, high);
    });
    grid->values.swap(out.values);
}

void Plume::_force(float dt)
{
    const int nx = _n[0], ny = _n[1], nz = _n[2];
    // New smoke comes out of a hole in the ground that is never quite where it was, and in puffs, so the plume is not the
    // same on all sides.
    const float hole = _kind.hole * float(ny);
    const float cx = 0.5f * float(nx) + 0.9f * hole * float(noise(GfVec3d(0.043 * _time, 0.5, 0.5), 1));
    const float cz = 0.5f * float(nz) + 0.9f * hole * float(noise(GfVec3d(0.039 * _time, 0.5, 0.5), 2));
    const float puff = 1.0f + 0.9f * float(noise(GfVec3d(0.09 * _time, 0.5, 0.5), 4));
    slices(nz, [&](int z) {
        for (int y = 0; y < std::min(int(2.5f * hole), ny); ++y)
            for (int x = 0; x < nx; ++x)
            {
                const GfVec3d p(double(x) / hole, double(y) / hole - 0.12 * _time, double(z) / hole);
                const float dx = float(x) + 0.5f - cx, dy = float(y) - 0.4f * hole, dz = float(z) + 0.5f - cz;
                const float round = hole * (puff + 0.8f * float(noise(1.6 * p, 3)));
                const float inside = std::clamp(0.5f * (round - std::sqrt(dx * dx + dy * dy + dz * dz)), 0.0f, 1.0f);
                float& density = _density.values[_density.index(x, y, z)];
                float& heat = _heat.values[_heat.index(x, y, z)];
                density = std::max(density, inside);
                heat = std::max(heat, inside * puff);
            }
    });
    // Middles first: how much the smoke turns at each, and where it turns more.
    const size_t count = _density.values.size();
    std::vector<float> turn(3 * count), much(count);
    const auto middle = [&](int x, int y, int z, float* way) {
        x = std::clamp(x, 0, nx - 1), y = std::clamp(y, 0, ny - 1), z = std::clamp(z, 0, nz - 1);
        way[0] = 0.5f * (_u.values[_u.index(x, y, z)] + _u.values[_u.index(x + 1, y, z)]);
        way[1] = 0.5f * (_v.values[_v.index(x, y, z)] + _v.values[_v.index(x, y + 1, z)]);
        way[2] = 0.5f * (_w.values[_w.index(x, y, z)] + _w.values[_w.index(x, y, z + 1)]);
    };
    slices(nz, [&](int z) {
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x)
            {
                float a[3][3], b[3][3];
                middle(x - 1, y, z, a[0]), middle(x + 1, y, z, b[0]);
                middle(x, y - 1, z, a[1]), middle(x, y + 1, z, b[1]);
                middle(x, y, z - 1, a[2]), middle(x, y, z + 1, b[2]);
                const auto d = [&](int of, int along) { return 0.5f * (b[along][of] - a[along][of]); };
                const size_t i = _density.index(x, y, z);
                turn[3 * i] = d(2, 1) - d(1, 2);
                turn[3 * i + 1] = d(0, 2) - d(2, 0);
                turn[3 * i + 2] = d(1, 0) - d(0, 1);
                much[i] = std::sqrt(turn[3 * i] * turn[3 * i] + turn[3 * i + 1] * turn[3 * i + 1] + turn[3 * i + 2] * turn[3 * i + 2]);
            }
    });
    std::vector<float> push(3 * count, 0.0f);
    slices(nz, [&](int z) {
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x)
            {
                const size_t i = _density.index(x, y, z);
                push[3 * i + 1] = _kind.lift * _heat.values[i];
                if (x == 0 || y == 0 || z == 0 || x == nx - 1 || y == ny - 1 || z == nz - 1)
                    continue;
                float g[3] = {much[i + 1] - much[i - 1], much[i + size_t(nx)] - much[i - size_t(nx)],
                              much[i + size_t(nx) * size_t(ny)] - much[i - size_t(nx) * size_t(ny)]};
                const float length = std::sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]) + 1e-6f;
                const float* t = &turn[3 * i];
                push[3 * i] += _kind.swirl * (g[1] * t[2] - g[2] * t[1]) / length;
                push[3 * i + 1] += _kind.swirl * (g[2] * t[0] - g[0] * t[2]) / length;
                push[3 * i + 2] += _kind.swirl * (g[0] * t[1] - g[1] * t[0]) / length;
            }
    });
    slices(nz, [&](int z) {
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x)
            {
                const size_t i = _density.index(x, y, z);
                if (x > 0)
                    _u.values[_u.index(x, y, z)] += 0.5f * dt * (push[3 * i] + push[3 * (i - 1)]);
                if (y > 0)
                    _v.values[_v.index(x, y, z)] += 0.5f * dt * (push[3 * i + 1] + push[3 * (i - size_t(nx)) + 1]);
                if (z > 0)
                    _w.values[_w.index(x, y, z)] += 0.5f * dt * (push[3 * i + 2] + push[3 * (i - size_t(nx) * size_t(ny)) + 2]);
            }
    });
}

void Plume::_project()
{
    const int nx = _n[0], ny = _n[1], nz = _n[2];
    const size_t row = size_t(nx), slab = row * size_t(ny);
    slices(nz, [&](int z) {
        for (int x = 0; x < nx; ++x)
            _v.values[_v.index(x, 0, z)] = 0.0f;  // the ground
    });
    std::vector<float> flow(_pressure.size());
    slices(nz, [&](int z) {
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x)
                flow[_density.index(x, y, z)] =
                    _u.values[_u.index(x + 1, y, z)] - _u.values[_u.index(x, y, z)] + _v.values[_v.index(x, y + 1, z)] -
                    _v.values[_v.index(x, y, z)] + _w.values[_w.index(x, y, z + 1)] - _w.values[_w.index(x, y, z)];
    });
    // Every second cell at a time, so the order in which threads come does not matter. Beyond the box is no pressure,
    // but for the ground.
    std::vector<float>& p = _pressure;
    for (int round = 0; round < 2 * kRounds; ++round)
        slices(nz, [&](int z) {
            for (int y = 0; y < ny; ++y)
                for (int x = (y + z + round) & 1; x < nx; x += 2)
                {
                    const size_t i = _density.index(x, y, z);
                    float sum = 0.0f;
                    if (x > 0) sum += p[i - 1];
                    if (x < nx - 1) sum += p[i + 1];
                    if (y > 0) sum += p[i - row];
                    if (y < ny - 1) sum += p[i + row];
                    if (z > 0) sum += p[i - slab];
                    if (z < nz - 1) sum += p[i + slab];
                    p[i] += 1.8f * ((sum - flow[i]) / (y > 0 ? 6.0f : 5.0f) - p[i]);
                }
        });
    slices(nz + 1, [&](int z) {
        for (int y = 0; y <= ny; ++y)
            for (int x = 0; x <= nx; ++x)
            {
                const auto at = [&](int a, int b, int c) {
                    return a < 0 || b < 0 || c < 0 || a >= nx || b >= ny || c >= nz ? 0.0f : p[_density.index(a, b, c)];
                };
                if (y < ny && z < nz)
                    _u.values[_u.index(x, y, z)] -= at(x, y, z) - at(x - 1, y, z);
                if (x < nx && z < nz && y > 0)
                    _v.values[_v.index(x, y, z)] -= at(x, y, z) - at(x, y - 1, z);
                if (x < nx && y < ny)
                    _w.values[_w.index(x, y, z)] -= at(x, y, z) - at(x, y, z - 1);
            }
    });
}

void Plume::step()
{
    const float dt = 1.0f / float(kSteps);
    for (int i = 0; i < kSteps; ++i)
    {
        _force(dt);
        _project();
        Grid u = _u, v = _v, w = _w;
        _carry(&u, dt), _carry(&v, dt), _carry(&w, dt);
        _carry(&_density, dt), _carry(&_heat, dt);
        _u.values.swap(u.values), _v.values.swap(v.values), _w.values.swap(w.values);
        _time += dt;
    }
    // Towards the lid of the box it thins away, so that it is not cut off there.
    slices(_n[2], [&](int z) {
        for (int y = 0; y < _n[1]; ++y)
        {
            const float high = std::clamp((float(y) / float(_n[1]) - 0.62f) / 0.38f, 0.0f, 1.0f);
            for (int x = 0; x < _n[0]; ++x)
            {
                _density.values[_density.index(x, y, z)] *= _kind.thinner - 0.12f * high * high;
                _heat.values[_heat.index(x, y, z)] *= _kind.cooler - 0.05f * high;
            }
        }
    });
}

usdcc_npr::Volume Plume::volume() const
{
    usdcc_npr::Volume out;
    std::copy(_n, _n + 3, out.size);
    out.density = _density.values;
    for (float& value : out.density)  // what a file has none of either
        value = value < 0.004f ? 0.0f : value;
    out.toObject = placed(_n);
    return out;
}

GfMatrix4d Plume::placed(const int* size)
{
    const double voxel = 2.0 / size[1];
    return GfMatrix4d().SetScale(voxel) *
           GfMatrix4d().SetTranslate(GfVec3d(-0.5 * size[0] * voxel, -1.0, -0.5 * size[2] * voxel));
}

double Plume::meanSpeed() const
{
    double sum = 0.0, smoke = 0.0;
    for (int z = 0; z < _n[2]; ++z)
        for (int y = 0; y < _n[1]; ++y)
            for (int x = 0; x < _n[0]; ++x)
            {
                float way[3];
                const float density = _density.values[_density.index(x, y, z)];
                _wayAt(float(x) + 0.5f, float(y) + 0.5f, float(z) + 0.5f, way);
                sum += density * std::sqrt(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
                smoke += density;
            }
    return smoke > 0.0 ? sum / smoke : 0.0;
}

double Plume::topSpeed() const
{
    float top = 0.0f;
    for (const Grid* grid : {&_u, &_v, &_w})
        for (const float value : grid->values)
            top = std::max(top, std::abs(value));
    return double(top);
}
