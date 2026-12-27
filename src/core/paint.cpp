#include "core/paint.h"

#include "core/noise.h"

#include <algorithm>
#include <cmath>

using namespace pxr;

namespace ulr {

namespace {

// A hair is at least this wide, in pixels, and a brush has no more of them than this: a wide one has wide streaks.
constexpr double kHairWidth = 2.6;
constexpr int kFewestHairs = 4, kMostHairs = 14;
// How gradually paint begins to touch the ground, as a part of its roughness.
constexpr double kSoft = 0.3;
// How much of a stroke's paint stands along its borders.
constexpr double kRidge = 0.55;
// A stroke of this width stands as high as its paint is thick.
constexpr double kReliefWidth = 22.0;

// From 0 to 1, for two whole numbers.
double unit(uint32_t a, uint32_t b, uint32_t key)
{
    return double(scramble(scramble(a ^ key) + 0x9e3779b9u + b)) / 4294967296.0;
}

double ease(double t) { return t * t * (3.0 - 2.0 * t); }

// Noise from 0 to 1 with a cell for every unit.
double valueNoise(double x, double y, uint32_t key)
{
    const double wholeX = std::floor(x), wholeY = std::floor(y);
    const uint32_t cellX = uint32_t(int32_t(wholeX)), cellY = uint32_t(int32_t(wholeY));
    const double tx = ease(x - wholeX), ty = ease(y - wholeY);
    const double a = unit(cellX, cellY, key), b = unit(cellX + 1, cellY, key);
    const double c = unit(cellX, cellY + 1, key), d = unit(cellX + 1, cellY + 1, key);
    return (a + (b - a) * tx) * (1.0 - ty) + (c + (d - c) * tx) * ty;
}

}  // namespace

Dab oilAt(const Oil& oil, const BrushPlace& place, const Height& ground, double coverage)
{
    const double usual = std::max(place.usual, 1e-3), half = std::max(place.half, 1e-3);
    const double across = std::clamp(place.side / half, -1.0, 1.0), along = std::max(place.along, 0.0);
    const double bristles = double(oil.bristles);

    // The two hairs next to the place. Each holds its own paint, and gives out at a place that is known before the
    // stroke begins, since its length is.
    const int hairs = std::clamp(int(usual / kHairWidth), kFewestHairs, kMostHairs);
    const double at = (0.5 * across + 0.5) * hairs - 0.5, first = std::floor(at), part = ease(at - first);
    double thick = 0.0, tint = 0.0, mix = 0.0;
    for (int j = 0; j < 2; ++j)
    {
        const uint32_t hair = uint32_t(std::clamp(int(first) + j, 0, hairs - 1));
        const double weight = j == 0 ? 1.0 - part : part;
        double held = 1.0 + 1.2 * bristles * (unit(hair, 1, place.key) - 0.5);
        if (oil.runOut > 0.0f)
        {
            const double reach = place.length * (0.35 + 1.3 * unit(hair, 2, place.key)) / double(oil.runOut);
            held *= std::pow(std::max(1.0 - along / std::max(reach, 1e-3), 0.0), 0.6);
        }
        held *= 1.0 + bristles * (valueNoise(along / (2.5 * usual) + 1.7 * hair, 0.5, place.key + 3u) - 0.5);
        thick += weight * held;
        tint += weight * (2.0 * unit(hair, 3, place.key) - 1.0);
        const double second = valueNoise(0.45 * hair, along / (4.5 * usual), place.key + 4u);
        mix += weight * ease(std::clamp((second - 0.45) / 0.2, 0.0, 1.0));
    }
    // More in the middle than at the sides, and more where the brush is set down.
    thick *= double(oil.load) * (1.0 - 0.3 * across * across) * (1.0 + 0.7 * std::exp(-along / (0.6 * usual)));
    // Thin paint stays on what stands up, and leaves the hollows of the ground open.
    const double touched = touchedPart(ground, 1.0 - 1.25 * thick, kSoft);
    // What the brush pushes aside stands as a ridge along both of its borders.
    const double fromBorder = (std::abs(across) - 0.86) / 0.09;
    const double ridge = kRidge * double(oil.load) * std::min(2.0 * thick, 1.0) * std::exp(-fromBorder * fromBorder);

    Dab dab;
    dab.thick = std::max((thick + ridge) * touched * coverage, 0.0);
    dab.cover = 1.0 - std::exp(-4.0 * dab.thick);
    dab.mix = std::clamp(double(oil.mix) * mix, 0.0, 1.0);
    dab.tint = bristles * tint;
    return dab;
}

GfVec3f oilColor(const Oil& oil, const GfVec3f& color, const Dab& dab)
{
    const GfVec3f mixed = color + (oil.mixColor - color) * float(dab.mix);
    const float light = float(1.0 + 0.2 * dab.tint);
    return GfVec3f(std::max(mixed[0] * light, 0.0f), std::max(mixed[1] * light, 0.0f),
                   std::max(mixed[2] * light, 0.0f));
}

GfVec3f oilTone(const Oil& oil, const GfVec3f& color)
{
    // About this much of a stroke is in the second color's streaks.
    return color + (oil.mixColor - color) * (0.4f * std::clamp(oil.mix, 0.0f, 1.0f));
}

double reliefOf(const Oil& oil, double thick, double usual)
{
    return double(oil.relief) * thick * usual / kReliefWidth;
}

}  // namespace ulr
