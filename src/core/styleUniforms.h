// What the kernels of the full-frame styles get besides buffers. Each of these has the same layout as the one of its
// name in styleKernels.metal or stylitKernels.metal.
#pragma once

#include <cstdint>

namespace usdcc_npr {

struct StyleUniforms
{
    uint32_t width;
    uint32_t height;
    float brushSize;
    float granulation;
    float edgeDarkening;
    float wetness;
    float paperScale;
    int32_t lightSteps;
    float shadowCoolness;
    int32_t seed;
    int32_t hasLpes;
    float lineMix;
    int32_t hasLines;
    int32_t _pad0;
    int32_t _pad1;
    int32_t _pad2;
};

struct HatchingUniforms
{
    float ink[4];
    float paper[4];
    float angle;
    float flow;
    float spacing;
    float width;
    float tint;
    float outline;
    int32_t layers;
    int32_t _pad0;
};

struct PixelUniforms
{
    int32_t size;
    int32_t shades;
    int32_t count;
    float dither;
    float outline;
    int32_t _pad0;
    int32_t _pad1;
    int32_t _pad2;
};

struct PixelColor
{
    float lab[4];
    float linear[4];
};

struct StylitPrepUniforms
{
    uint32_t width;
    uint32_t height;
    int32_t hasLpes;
    int32_t seed;
    float colorPreserve;
    float lineMix;
    int32_t hasLines;
    int32_t _pad0;
};

struct StylitLevelUniforms
{
    uint32_t tgtW;
    uint32_t tgtH;
    uint32_t srcW;
    uint32_t srcH;
    uint32_t prevTgtW;
    uint32_t prevTgtH;
    uint32_t prevSrcW;
    uint32_t prevSrcH;
    float uniformity;
    float styleWeight;
    float expectedOcc;
    int32_t seed;
    int32_t iter;
    int32_t parity;
    int32_t isFirstIter;
    int32_t _pad0;
};

}  // namespace usdcc_npr
