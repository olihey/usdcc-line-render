// Noise that fills a space, the same on every machine and in every frame.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/gf/vec3d.h>

#include <cmath>
#include <cstdint>

namespace usdcc_npr {

// A number from 0 to 2^32 - 1 without any order.
inline uint32_t scramble(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    return x ^ (x >> 16);
}

// From 0 to 1, flat at both ends.
inline double fade(double t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }

// Perlin's gradient noise with a cell for every unit. Its mean is 0 and its deviation is 1 / kNoiseScale.
constexpr double kNoiseScale = 3.6;
inline double noise(const pxr::GfVec3d& p, uint32_t key)
{
    const pxr::GfVec3d base(std::floor(p[0]), std::floor(p[1]), std::floor(p[2])), offset = p - base;
    // Whole numbers that wrap, so far away places are fine too.
    const auto whole = [](double x) { return uint32_t(int64_t(std::fmod(x, 4294967296.0))); };
    const uint32_t cell[3] = {whole(base[0]), whole(base[1]), whole(base[2])};
    double sum = 0.0;
    for (uint32_t corner = 0; corner < 8; ++corner)
    {
        uint32_t hash = key;
        double weight = 1.0;
        pxr::GfVec3d from;
        for (uint32_t i = 0; i < 3; ++i)
        {
            const uint32_t side = corner >> i & 1u;
            hash = scramble(hash ^ (cell[i] + side)) + 0x9e3779b9u;
            from[int(i)] = offset[int(i)] - double(side);
            weight *= fade(1.0 - std::abs(from[int(i)]));
        }
        // One of the middles of a cube's edges.
        const uint32_t axis = hash % 3u;
        const double x = from[int((axis + 1) % 3)], y = from[int((axis + 2) % 3)];
        sum += weight * ((hash >> 8 & 1u ? x : -x) + (hash >> 9 & 1u ? y : -y));
    }
    return sum;
}

// From 0 to 1 without any order, for two whole numbers.
inline double unitOf(uint32_t a, uint32_t b, uint32_t key)
{
    return double(scramble(scramble(a ^ key) + 0x9e3779b9u + b)) / 4294967296.0;
}

// From 0 to 1, flat at both ends, and cheaper than fade().
inline double ease(double t) { return t * t * (3.0 - 2.0 * t); }

// Noise from 0 to 1 on a plane, with a cell for every unit.
inline double flatNoise(double x, double y, uint32_t key)
{
    const double wholeX = std::floor(x), wholeY = std::floor(y);
    const uint32_t cellX = uint32_t(int32_t(wholeX)), cellY = uint32_t(int32_t(wholeY));
    const double tx = ease(x - wholeX), ty = ease(y - wholeY);
    const double a = unitOf(cellX, cellY, key), b = unitOf(cellX + 1, cellY, key);
    const double c = unitOf(cellX, cellY + 1, key), d = unitOf(cellX + 1, cellY + 1, key);
    return (a + (b - a) * tx) * (1.0 - ty) + (c + (d - c) * tx) * ty;
}

}  // namespace usdcc_npr
