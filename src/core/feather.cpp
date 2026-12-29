#include "core/feather.h"

#include "core/noise.h"

#include <algorithm>
#include <cmath>

namespace usdcc_npr {

double featherAt(const pxr::GfVec2f& border, double beyond, double reach, uint32_t key)
{
    if (beyond >= reach)
        return 0.0;
    // Wide bulges, and thin threads that run out of them. They are no thinner than a pixel can show.
    const double x = double(border[0]), y = double(border[1]);
    const double wide = std::max(1.6 * reach, 4.0), thin = std::max(0.28 * reach, 1.3);
    const double bulge = flatNoise(x / wide, y / wide, key + 31u);
    const double thread = flatNoise(x / thin, y / thin, key + 32u);
    const double runs = reach * std::min(0.12 + 0.38 * bulge + 0.6 * thread * thread * thread, 1.0);
    // The front of the ink is soft over a part of the way, but never sharper than a pixel.
    const double soft = std::max(0.35 * runs, 1.0);
    const double front = std::clamp((runs - beyond) / soft + 0.5, 0.0, 1.0);
    return front * mostFeatherAt(beyond, reach);
}

double mostFeatherAt(double beyond, double reach)
{
    // No step at the end of its reach.
    const double fades = std::clamp(reach - beyond, 0.0, 1.0);
    return fades * (1.0 - 0.6 * std::max(beyond, 0.0) / reach);
}

}  // namespace usdcc_npr
