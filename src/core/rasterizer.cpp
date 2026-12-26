#include "core/rasterizer.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>

using namespace pxr;

namespace ulr {

namespace {

constexpr int kBandRows = 32;

struct Bounds
{
    int minX, minY, maxX, maxY;  // inclusive
};

void drawSegment(const Segment& segment, float halfWidth, const Bounds& bounds, Image* image)
{
    const GfVec2f a = segment.p[0], along = segment.p[1] - segment.p[0];
    const float lengthSquared = along.GetLengthSq();
    const float reach = halfWidth + 0.5f;  // half a pixel is the filter
    const float idReach = std::max(halfWidth, 0.5f);

    const int firstRow = std::max(bounds.minY, int(std::floor(std::min(a[1], a[1] + along[1]) - reach)));
    const int lastRow = std::min(bounds.maxY, int(std::ceil(std::max(a[1], a[1] + along[1]) + reach)));
    for (int y = firstRow; y <= lastRow; ++y)
    {
        // Only the part of the line that is near this row: a long diagonal has a large box.
        const float centerY = float(y) + 0.5f;
        float t0 = 0.0f, t1 = 1.0f;
        if (std::abs(along[1]) > 1e-6f)
        {
            t0 = (centerY - reach - a[1]) / along[1];
            t1 = (centerY + reach - a[1]) / along[1];
            if (t0 > t1)
                std::swap(t0, t1);
            t0 = std::max(t0, 0.0f);
            t1 = std::min(t1, 1.0f);
            if (t0 > t1)
                continue;
        }
        const float x0 = a[0] + along[0] * t0, x1 = a[0] + along[0] * t1;
        const int firstColumn = std::max(bounds.minX, int(std::floor(std::min(x0, x1) - reach)));
        const int lastColumn = std::min(bounds.maxX, int(std::ceil(std::max(x0, x1) + reach)));
        for (int x = firstColumn; x <= lastColumn; ++x)
        {
            const GfVec2f offset = GfVec2f(float(x) + 0.5f, centerY) - a;
            const float t =
                lengthSquared > 0.0f ? std::clamp(GfDot(offset, along) / lengthSquared, 0.0f, 1.0f) : 0.0f;
            const float distance = (offset - along * t).GetLength();
            // How much of a pixel's width, across the line, lies inside it.
            const float coverage = std::min(distance + 0.5f, halfWidth) - std::max(distance - 0.5f, -halfWidth);
            if (coverage <= 0.0f)
                continue;
            const size_t pixel = size_t(y) * size_t(image->width) + size_t(x);
            image->coverage[pixel] = std::max(image->coverage[pixel], std::min(coverage, 1.0f));
            const float depth = segment.depth[0] + (segment.depth[1] - segment.depth[0]) * t;
            if (distance <= idReach && depth < image->depth[pixel])
            {
                image->depth[pixel] = depth;
                image->primId[pixel] = segment.primId;
                image->instanceId[pixel] = segment.instanceId;
                image->elementId[pixel] = segment.elementId;
            }
        }
    }
}

}  // namespace

void rasterize(const std::vector<Segment>& segments, float width, const GfRect2i& window, Image* image)
{
    const float halfWidth = 0.5f * width;
    if (!(halfWidth > 0.0f))
        return;
    const Bounds all{std::max(window.GetMinX(), 0), std::max(window.GetMinY(), 0),
                     std::min(window.GetMaxX(), image->width - 1), std::min(window.GetMaxY(), image->height - 1)};
    if (all.minX > all.maxX || all.minY > all.maxY)
        return;

    // Bands of rows, each drawn by one task, so that no two write to one pixel.
    const size_t bandCount = size_t(image->height + kBandRows - 1) / kBandRows;
    std::vector<std::vector<uint32_t>> bands(bandCount);
    const float reach = halfWidth + 1.5f;
    for (size_t i = 0; i < segments.size(); ++i)
    {
        const float low = std::min(segments[i].p[0][1], segments[i].p[1][1]) - reach;
        const float high = std::max(segments[i].p[0][1], segments[i].p[1][1]) + reach;
        if (high < float(all.minY) || low > float(all.maxY + 1))
            continue;
        const int first = std::max(int(std::floor(low)), all.minY) / kBandRows;
        const int last = std::min(int(std::ceil(high)), all.maxY) / kBandRows;
        for (int band = first; band <= last; ++band)
            bands[size_t(band)].push_back(uint32_t(i));
    }
    WorkParallelForN(
        bandCount,
        [&](size_t begin, size_t end) {
            for (size_t band = begin; band < end; ++band)
            {
                Bounds bounds = all;
                bounds.minY = std::max(bounds.minY, int(band) * kBandRows);
                bounds.maxY = std::min(bounds.maxY, int(band + 1) * kBandRows - 1);
                for (uint32_t i : bands[band])
                    drawSegment(segments[i], halfWidth, bounds, image);
            }
        },
        1);
}

}  // namespace ulr
