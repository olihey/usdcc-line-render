#include "core/styleFrame.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>

using namespace pxr;

namespace usdcc_npr {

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
