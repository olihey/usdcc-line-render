#include "core/styleFrame.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

using namespace pxr;

namespace usdcc_npr {

namespace {

// How many pixels to each side say what is at a pixel of smoke.
constexpr int kSettleReach = 6;

// Calls visit(value, neighbour) for the pixels up to kSettleReach away along one axis, and does it for every pixel.
template <class T, class Visit>
std::vector<T> gatherAlong(const std::vector<T>& from, int width, int height, bool rows, T start, const Visit& visit)
{
    std::vector<T> to(from.size());
    WorkParallelForN(size_t(height), [&](size_t begin, size_t end) {
        for (int y = int(begin); y < int(end); ++y)
            for (int x = 0; x < width; ++x)
            {
                const int at = rows ? x : y;
                const int last = std::min(at + kSettleReach, (rows ? width : height) - 1);
                T value = start;
                for (int i = std::max(at - kSettleReach, 0); i <= last; ++i)
                    visit(value, from[rows ? size_t(y) * width + i : size_t(i) * width + x]);
                to[size_t(y) * width + x] = value;
            }
    });
    return to;
}

template <class T, class Visit>
std::vector<T> gather(const std::vector<T>& from, int width, int height, T start, const Visit& visit)
{
    return gatherAlong(gatherAlong(from, width, height, true, start, visit), width, height, false, start, visit);
}

}  // namespace

void settleVolumes(const StyleBuffers& buffers, std::vector<int32_t>* primId, std::vector<float>* depth,
                   std::vector<int32_t>* from)
{
    const int width = buffers.width, height = buffers.height;
    const size_t pixels = size_t(width) * size_t(height);
    std::vector<int32_t>& ids = *primId;
    ids = buffers.primId;
    *depth = buffers.depth;
    if (from)
    {
        from->resize(pixels);
        std::iota(from->begin(), from->end(), 0);
    }
    if (buffers.volumeIds.empty() || ids.size() != pixels || buffers.depth.size() != pixels)
        return;

    enum : uint8_t { kOther, kFront, kVolume };
    std::vector<uint8_t> kind(pixels, kOther);
    // How near the smoke around a pixel is.
    std::vector<float> nearest(pixels, std::numeric_limits<float>::max());
    WorkParallelForN(pixels, [&](size_t begin, size_t end) {
        for (size_t p = begin; p < end; ++p)
            if (std::binary_search(buffers.volumeIds.begin(), buffers.volumeIds.end(), buffers.primId[p]))
            {
                kind[p] = kVolume;
                nearest[p] = buffers.depth[p];
            }
    });
    if (std::find(kind.begin(), kind.end(), kVolume) == kind.end())
        return;
    nearest = gather(nearest, width, height, std::numeric_limits<float>::max(),
                     [](float& value, float other) { value = std::min(value, other); });

    // In front is what all the smoke around is well behind of, not just the ground that the smoke stands on. With a
    // perspective, 1 - depth is about one over the distance.
    WorkParallelForN(pixels, [&](size_t begin, size_t end) {
        for (size_t p = begin; p < end; ++p)
            if (kind[p] == kOther && ids[p] >= 0 && nearest[p] <= 1.0f &&
                1.0f - nearest[p] < 0.95f * (1.0f - buffers.depth[p]))
                kind[p] = kFront;
    });

    // Pixels around: of smoke in the lower half of the number, and in the upper half those that are neither smoke nor
    // in front of it.
    std::vector<uint32_t> counts(pixels);
    WorkParallelForN(pixels, [&](size_t begin, size_t end) {
        for (size_t p = begin; p < end; ++p)
            counts[p] = kind[p] == kVolume ? 1u : kind[p] == kOther ? 1u << 16 : 0u;
    });
    counts = gather(counts, width, height, 0u, [](uint32_t& value, uint32_t other) { value += other; });

    constexpr uint32_t kWindow = (2 * kSettleReach + 1) * (2 * kSettleReach + 1);
    WorkParallelForN(size_t(height), [&](size_t begin, size_t end) {
        for (int y = int(begin); y < int(end); ++y)
            for (int x = 0; x < width; ++x)
            {
                const size_t p = size_t(y) * width + x;
                if (kind[p] == kFront)
                {
                    ids[p] = -3 - ids[p];
                    continue;
                }
                // The nearest pixel around whose ray met something of one kind, or -1.
                const auto findNearest = [&](uint8_t wanted) {
                    int64_t found = -1;
                    int best = std::numeric_limits<int>::max();
                    for (int v = std::max(y - kSettleReach, 0); v <= std::min(y + kSettleReach, height - 1); ++v)
                        for (int u = std::max(x - kSettleReach, 0); u <= std::min(x + kSettleReach, width - 1); ++u)
                        {
                            const size_t q = size_t(v) * width + u;
                            const int distance = (u - x) * (u - x) + (v - y) * (v - y);
                            if (kind[q] == wanted && distance < best)
                            {
                                best = distance;
                                found = int64_t(q);
                            }
                        }
                    return found;
                };
                const uint32_t smoke = counts[p] & 0xffffu, others = counts[p] >> 16;
                // Beside something in front, a few rays that met smoke are not yet an area of it.
                if (smoke > others && smoke * 4 >= kWindow)
                {
                    ids[p] = kVolumeId;
                    if (from && kind[p] != kVolume)
                        (*from)[p] = int32_t(findNearest(kVolume));
                    continue;
                }
                if (kind[p] != kVolume)
                    continue;
                // Thin smoke: what is behind it, as the nearest ray that went through says. Next to something in
                // front that is not what the ray would have met.
                const int64_t behind = findNearest(kOther);
                ids[p] = behind < 0 ? kVolumeId : buffers.primId[size_t(behind)];
                if (behind < 0)
                    continue;
                (*depth)[p] = buffers.depth[size_t(behind)];
                if (from)
                    (*from)[p] = int32_t(behind);
            }
    });
}

void compositeLinesOver(const std::vector<float>& linesColor, float lineMix, std::vector<float>* rgba)
{
    if (!rgba || linesColor.size() != rgba->size() || lineMix <= 0.0f)
        return;
    const float mix = std::clamp(lineMix, 0.0f, 1.0f);
    const size_t pixels = rgba->size() / 4;
    WorkParallelForN(pixels, [&](size_t begin, size_t end) {
        for (size_t p = begin; p < end; ++p)
        {
            const float* l = linesColor.data() + p * 4;
            float* dst = rgba->data() + p * 4;
            const float la = std::clamp(l[3] * mix, 0.0f, 1.0f);
            if (la <= 0.0f)
                continue;
            const float oneMinus = 1.0f - la;
            dst[0] = l[0] * mix + dst[0] * oneMinus;
            dst[1] = l[1] * mix + dst[1] * oneMinus;
            dst[2] = l[2] * mix + dst[2] * oneMinus;
            dst[3] = la + dst[3] * oneMinus;
        }
    });
}

void upsampleRgbaBilinear(const std::vector<float>& src, int srcW, int srcH, int dstW, int dstH,
                          std::vector<float>* dst)
{
    if (!dst || srcW <= 0 || srcH <= 0 || dstW <= 0 || dstH <= 0)
        return;
    if (srcW == dstW && srcH == dstH)
    {
        *dst = src;
        return;
    }
    dst->resize(size_t(dstW) * size_t(dstH) * 4);
    const float sxScale = float(srcW) / float(dstW);
    const float syScale = float(srcH) / float(dstH);
    WorkParallelForN(size_t(dstH), [&](size_t yBegin, size_t yEnd) {
        for (size_t y = yBegin; y < yEnd; ++y)
        {
            const float fy = (float(y) + 0.5f) * syScale - 0.5f;
            const int y0 = std::clamp(int(std::floor(fy)), 0, srcH - 1);
            const int y1 = std::min(y0 + 1, srcH - 1);
            const float wy = std::clamp(fy - float(y0), 0.0f, 1.0f);
            const float wy0 = 1.0f - wy;
            float* outRow = dst->data() + y * size_t(dstW) * 4;
            const float* row0 = src.data() + size_t(y0) * size_t(srcW) * 4;
            const float* row1 = src.data() + size_t(y1) * size_t(srcW) * 4;
            for (int x = 0; x < dstW; ++x)
            {
                const float fx = (float(x) + 0.5f) * sxScale - 0.5f;
                const int x0 = std::clamp(int(std::floor(fx)), 0, srcW - 1);
                const int x1 = std::min(x0 + 1, srcW - 1);
                const float wx = std::clamp(fx - float(x0), 0.0f, 1.0f);
                const float wx0 = 1.0f - wx;
                const float w00 = wx0 * wy0, w10 = wx * wy0, w01 = wx0 * wy, w11 = wx * wy;
                const float* p00 = row0 + size_t(x0) * 4;
                const float* p10 = row0 + size_t(x1) * 4;
                const float* p01 = row1 + size_t(x0) * 4;
                const float* p11 = row1 + size_t(x1) * 4;
                float* out = outRow + size_t(x) * 4;
                for (int c = 0; c < 4; ++c)
                    out[c] = p00[c] * w00 + p10[c] * w10 + p01[c] * w01 + p11[c] * w11;
            }
        }
    });
}

}  // namespace usdcc_npr
