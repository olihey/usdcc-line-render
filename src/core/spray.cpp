#include "core/spray.h"

#include "core/noise.h"

#include <algorithm>
#include <cmath>

namespace usdcc_npr {

namespace {

// How much paint the middle of a line gets with a load of 1, where 1 hides about two thirds of the ground.
constexpr double kPaint = 2.4;
// Pixels of the reference from one drop to the next, at least, and as a part of the line's width.
constexpr double kDropSpace = 2.2, kDropPart = 0.09;

}  // namespace

double mistAt(const Spray& spray, double distance, double half)
{
    half = std::max(half, 1e-3);
    // A border is never sharper than a pixel.
    const double soft = std::clamp(double(spray.softness), std::min(1.0 / half, 1.0), 1.0);
    return 1.0 - ease(std::clamp((distance / half - (1.0 - soft)) / soft, 0.0, 1.0));
}

double hiddenAt(const Spray& spray, double mist, int x, int y, double usual, uint32_t key, double scale)
{
    if (!(mist > 0.0))
        return 0.0;
    const double speckle = double(spray.speckle), load = double(spray.load);
    double open = std::exp(-kPaint * load * mist * (1.0 - 0.6 * speckle));
    // Drops fly further to the sides than the mist does.
    const double chance = speckle * std::min(load, 1.5) * std::sqrt(mist);
    if (chance > 0.0)
    {
        const double space = std::max(kDropSpace * scale, kDropPart * usual);
        const double atX = (double(x) + 0.5) / space, atY = (double(y) + 0.5) / space;
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i)
            {
                const double cellX = std::floor(atX) + i, cellY = std::floor(atY) + j;
                const uint32_t column = uint32_t(int32_t(cellX)), row = uint32_t(int32_t(cellY));
                if (unitOf(column, row, key + 21u) >= chance)
                    continue;
                const double dx = (atX - cellX - unitOf(column, row, key + 22u)) * space;
                const double dy = (atY - cellY - unitOf(column, row, key + 23u)) * space;
                // Many small ones, and few large ones.
                const double size = unitOf(column, row, key + 24u), radius = space * (0.2 + 0.45 * size * size);
                open *= 1.0 - std::clamp(radius + 0.5 - std::sqrt(dx * dx + dy * dy), 0.0, 1.0);
            }
    }
    return 1.0 - open;
}

double sprayTone(const Spray& spray)
{
    constexpr int kSteps = 24, kPlaces = 24;
    double sum = 0.0;
    for (int i = 0; i < kSteps; ++i)
        for (int k = 0; k < kPlaces; ++k)
            sum += hiddenAt(spray, mistAt(spray, (i + 0.5) / kSteps * 20.0, 20.0), 7 * k, 11 * i + 3 * k, 40.0, 5u);
    return sum / (kSteps * kPlaces);
}

}  // namespace usdcc_npr
