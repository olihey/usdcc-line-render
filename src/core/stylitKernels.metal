// Illumination-Guided Example-Based Stylization (StyLit / Fišer et al. SIGGRAPH 2016 +
// EbSynth / Jamriška et al. SIGGRAPH 2019 GPU checkerboard PatchMatch with occurrence/uniformity
// penalty, error-weighted 5x5 patch voting, and OKLab scene color preservation).
// styleKernelsAsCpp.h makes this C++ for the CPU and for CUDA, with what it needs from metalAsCpp.h.
#ifdef __METAL_VERSION__
#include <metal_stdlib>
using namespace metal;
#endif

struct StylitPrepUniforms
{
    uint width;
    uint height;
    int hasLpes;
    int seed;
    float colorPreserve;
    float lineMix;
    int hasLines;
    int _pad0;
};

struct StylitLevelUniforms
{
    uint tgtW;
    uint tgtH;
    uint srcW;
    uint srcH;
    uint prevTgtW;
    uint prevTgtH;
    uint prevSrcW;
    uint prevSrcH;
    float uniformity;
    float styleWeight;
    float expectedOcc;
    int seed;
    int iter;
    int parity;
    int isFirstIter;
    int _pad0;
};

// --- Color & tone helpers (prefixed sl_ to avoid collisions with styleKernels.metal) ---

inline float3 sl_acesFilmic(float3 x)
{
    x = max(x, float3(0.0f));
    const float a = 2.51f, b = 0.03f, c = 2.43f, d = 0.59f, e = 0.14f;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0f, 1.0f);
}

inline float sl_acesScalar(float x)
{
    x = max(x, 0.0f);
    return clamp((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f), 0.0f, 1.0f);
}

inline float sl_linToDispScalar(float x)
{
    return fast::powr(sl_acesScalar(x), 1.0f / 2.2f);
}

inline float3 sl_linToDisp(float3 lin)
{
    return fast::powr(sl_acesFilmic(lin), float3(1.0f / 2.2f));
}

inline float3 sl_dispToLin(float3 disp)
{
    return fast::powr(clamp(disp, 0.0f, 1.0f), float3(2.2f));
}

inline float sl_luma(float3 c)
{
    return dot(c, float3(0.2126f, 0.7152f, 0.0722f));
}

inline float3 sl_loadFloat3(device const float* buf, uint idx)
{
    return float3(buf[idx * 3 + 0], buf[idx * 3 + 1], buf[idx * 3 + 2]);
}

inline float4 sl_loadFloat4(device const float* buf, uint idx)
{
    return float4(buf[idx * 4 + 0], buf[idx * 4 + 1], buf[idx * 4 + 2], buf[idx * 4 + 3]);
}

inline void sl_storeFloat4(device float* buf, uint idx, float4 v)
{
    buf[idx * 4 + 0] = v.x;
    buf[idx * 4 + 1] = v.y;
    buf[idx * 4 + 2] = v.z;
    buf[idx * 4 + 3] = v.w;
}

inline uint sl_idx(int x, int y, uint w, uint h)
{
    uint cx = uint(clamp(x, 0, int(w) - 1));
    uint cy = uint(clamp(y, 0, int(h) - 1));
    return cy * w + cx;
}

// Fast integer hash for deterministic PatchMatch random search.
inline uint sl_hash(uint x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

inline float sl_rand01(thread uint& state)
{
    state = sl_hash(state);
    return float(state & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

inline uint sl_packCoord(int2 q)
{
    return (uint(q.x & 0xFFFF)) | (uint(q.y & 0xFFFF) << 16);
}

inline int2 sl_unpackCoord(uint packed)
{
    return int2(int(packed & 0xFFFFu), int((packed >> 16) & 0xFFFFu));
}

// OKLab color space conversion (Björn Ottosson) for perceptual scene color transfer.
inline float3 sl_linearSrgbToOklab(float3 c)
{
    c = max(c, float3(0.0f));
    float l = 0.4122214708f * c.x + 0.5363325363f * c.y + 0.0514459929f * c.z;
    float m = 0.2119034982f * c.x + 0.6806995451f * c.y + 0.1073969566f * c.z;
    float s = 0.0883024619f * c.x + 0.2817188376f * c.y + 0.6299787005f * c.z;

    float l_ = fast::powr(max(l, 0.0f), 1.0f / 3.0f);
    float m_ = fast::powr(max(m, 0.0f), 1.0f / 3.0f);
    float s_ = fast::powr(max(s, 0.0f), 1.0f / 3.0f);

    return float3(
        0.2104542553f * l_ + 0.7936177850f * m_ - 0.0040720468f * s_,
        1.9779984951f * l_ - 2.4285922050f * m_ + 0.4505937099f * s_,
        0.0259040371f * l_ + 0.7827717662f * m_ - 0.8086757660f * s_);
}

inline float3 sl_oklabToLinearSrgb(float3 lab)
{
    float l_ = lab.x + 0.3963377774f * lab.y + 0.2158037573f * lab.z;
    float m_ = lab.x - 0.1055613458f * lab.y - 0.0638541728f * lab.z;
    float s_ = lab.x - 0.0894841775f * lab.y - 1.2914855480f * lab.z;

    float l = l_ * l_ * l_;
    float m = m_ * m_ * m_;
    float s = s_ * s_ * s_;

    return float3(
        +4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s,
        -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s,
        -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s);
}

// ============================================================================
// 1. Canonical Exemplar Sphere Guides (matches exemplars/template_sphere.png)
// ============================================================================

kernel void stylit_canonical_sphere_guides(
    device half4* outG0 [[buffer(0)]],
    device half4* outG1 [[buffer(1)]],
    constant uint2& srcSize [[buffer(2)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= srcSize.x || gid.y >= srcSize.y)
        return;

    const float R = 0.45f;
    float u = (float(gid.x) + 0.5f) / float(srcSize.x);
    float v = (float(gid.y) + 0.5f) / float(srcSize.y);
    float nx = (u - 0.5f) / R;
    float ny = (v - 0.5f) / R;
    float r2 = nx * nx + ny * ny;

    const uint idx = gid.y * srcSize.x + gid.x;
    if (r2 > 1.0f)
    {
        outG0[idx] = half4(0.0h, 0.0h, 0.0h, 0.0h);
        outG1[idx] = half4(0.5h, 0.5h, 1.0h, 0.0h);
        return;
    }

    float nz = sqrt(max(0.0f, 1.0f - r2));
    float3 N = float3(nx, ny, nz);

    // Exact match to exemplars/template_sphere.png lighting
    float3 L = normalize(float3(-0.68f, 0.58f, 0.45f));
    float3 G = normalize(float3(0.40f, -0.82f, 0.41f));
    float3 Hvec = normalize(L + float3(0.0f, 0.0f, 1.0f));

    float direct = max(dot(N, L), 0.0f) * 0.95f;
    float sky = 0.10f * (0.5f + 0.5f * ny);
    float ground = 0.11f * max(dot(N, G), 0.0f);
    float rim = 0.05f * fast::powr(max(0.0f, 1.0f - nz), 2.2f) * max(0.0f, nx);
    float indirect = sky + ground + rim;
    float spec = 0.48f * fast::powr(max(dot(N, Hvec), 0.0f), 44.0f) +
                 0.04f * fast::powr(max(0.0f, 1.0f - nz), 3.0f);
    float fullLum = 0.78f * (direct + indirect) + spec;

    // Slight interior inset so 5x5 patches never sample the flat background rim
    float margin = 2.5f / max(float(min(srcSize.x, srcSize.y)) * R, 8.0f);
    float validMask = (sqrt(r2) <= (0.975f - margin)) ? 1.0f : 0.0f;

    outG0[idx] = half4(
        half(sl_linToDispScalar(fullLum)),
        half(sl_linToDispScalar(direct)),
        half(sl_linToDispScalar(indirect * 2.5f)),
        half(sl_linToDispScalar(spec * 1.5f)));
    outG1[idx] = half4(half3(N * 0.5f + 0.5f), half(validMask));
}

// Optional custom guide PNG (when user supplies npr:style:exemplarGuide).
kernel void stylit_custom_guides(
    device const half4* inGuideStyle [[buffer(0)]],
    device half4* outG0 [[buffer(1)]],
    device half4* outG1 [[buffer(2)]],
    constant uint2& srcSize [[buffer(3)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= srcSize.x || gid.y >= srcSize.y)
        return;

    const uint idx = gid.y * srcSize.x + gid.x;
    float4 g = float4(inGuideStyle[idx]);
    float lum = sl_luma(g.rgb);
    // Estimate soft direct / indirect / specular separation from a single grayscale/RGB guide image.
    float dirEst = clamp((lum - 0.12f) / 0.78f, 0.0f, 1.0f);
    float indEst = clamp(lum * 1.6f, 0.0f, 1.0f) * (1.0f - dirEst * 0.5f);
    float specEst = clamp((lum - 0.80f) * 5.0f, 0.0f, 1.0f);

    // Finite-difference pseudo-normal from guide luminance for smooth stroke flow
    float lL = sl_luma(float3(inGuideStyle[sl_idx(int(gid.x) - 1, int(gid.y), srcSize.x, srcSize.y)].rgb));
    float lR = sl_luma(float3(inGuideStyle[sl_idx(int(gid.x) + 1, int(gid.y), srcSize.x, srcSize.y)].rgb));
    float lD = sl_luma(float3(inGuideStyle[sl_idx(int(gid.x), int(gid.y) - 1, srcSize.x, srcSize.y)].rgb));
    float lU = sl_luma(float3(inGuideStyle[sl_idx(int(gid.x), int(gid.y) + 1, srcSize.x, srcSize.y)].rgb));
    float3 N = normalize(float3((lL - lR) * 2.0f, (lD - lU) * 2.0f, 1.0f));

    bool insideBorder = (gid.x >= 2 && gid.x + 2 < srcSize.x && gid.y >= 2 && gid.y + 2 < srcSize.y);
    float valid = (insideBorder && g.a > 0.5f) ? 1.0f : 0.0f;

    outG0[idx] = half4(half(lum), half(dirEst), half(indEst), half(specEst));
    outG1[idx] = half4(half3(N * 0.5f + 0.5f), half(valid));
}

// ============================================================================
// 2. Target Frame Guide Preparation (with 3x3 joint-bilateral LPE pre-filter)
// ============================================================================

// The ids are settled ones, see settleVolumes in styleFrame.h: that of smoke, and the primId of an object also where it
// is in front of smoke.
constant int sl_kVolumeId = -2;

inline int sl_objectOf(int id)
{
    return id <= -3 ? -3 - id : id;
}

kernel void stylit_target_guides(
    device const float* inColor [[buffer(0)]],
    device const float* inAlbedo [[buffer(1)]],
    device const float* inNormal [[buffer(2)]],
    device const float* inDirect [[buffer(3)]],
    device const float* inIndirect [[buffer(4)]],
    device const float* inSpec [[buffer(5)]],
    device const int* inPrimId [[buffer(6)]],
    device half4* outG0 [[buffer(7)]],
    device half4* outG1 [[buffer(8)]],
    constant StylitPrepUniforms& u [[buffer(9)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const uint idx = gid.y * u.width + gid.x;
    float4 c = sl_loadFloat4(inColor, idx);
    float alpha = clamp(c.a, 0.0f, 1.0f);
    int pid0 = inPrimId[idx];

    if (alpha < 0.01f && sl_objectOf(pid0) < 0)
    {
        outG0[idx] = half4(0.0h);
        outG1[idx] = half4(0.5h, 0.5h, 1.0h, 0.0h);
        return;
    }

    float3 unpremul = alpha > 1e-3f ? max(c.rgb / alpha, float3(0.0f)) : max(c.rgb, float3(0.0f));
    float3 n0 = sl_loadFloat3(inNormal, idx);
    float nLen = length(n0);
    float3 N = nLen > 1e-4f ? (n0 / nLen) : float3(0.0f, 0.0f, 1.0f);
    if (N.z < 0.0f)
        N = -N;

    float3 alb = max(sl_loadFloat3(inAlbedo, idx), float3(0.0f));
    float albLum = sl_luma(alb);

    float dirLum = 0.0f;
    float indLum = 0.0f;
    float specLum = 0.0f;

    // Smoke has no light of surfaces or albedo: its color says how bright it is.
    if (u.hasLpes != 0 && pid0 != sl_kVolumeId)
    {
        // 3x3 joint-bilateral pre-filter on raw LPEs (cleans 1-spp interactive previews + Monte Carlo noise)
        float3 sumDir = float3(0.0f);
        float3 sumInd = float3(0.0f);
        float3 sumSpec = float3(0.0f);
        float sumW = 0.0f;
        for (int dy = -1; dy <= 1; ++dy)
        {
            for (int dx = -1; dx <= 1; ++dx)
            {
                uint nidx = sl_idx(int(gid.x) + dx, int(gid.y) + dy, u.width, u.height);
                int pidN = inPrimId[nidx];
                float3 nN = sl_loadFloat3(inNormal, nidx);
                float nNLen = length(nN);
                float3 NN = nNLen > 1e-4f ? (nN / nNLen) : N;
                float nd = max(dot(N, NN), 0.0f);
                float w = (sl_objectOf(pidN) == sl_objectOf(pid0) ? 1.0f : 0.05f) * (nd * nd) * ((dx == 0 && dy == 0) ? 2.0f : 1.0f);
                sumDir += max(sl_loadFloat3(inDirect, nidx), float3(0.0f)) * w;
                sumInd += max(sl_loadFloat3(inIndirect, nidx), float3(0.0f)) * w;
                sumSpec += max(sl_loadFloat3(inSpec, nidx), float3(0.0f)) * w;
                sumW += w;
            }
        }
        float invW = 1.0f / max(sumW, 1e-5f);
        float denom = max(albLum, 0.12f);
        dirLum = sl_luma(sumDir * invW) / denom;
        indLum = sl_luma(sumInd * invW) / denom;
        specLum = sl_luma(sumSpec * invW);

        // For dark/metallic surfaces where diffuse albedo is near zero, let specular + color energy drive lighting.
        float metalBlend = smoothstep(0.18f, 0.04f, albLum);
        float colLum = sl_luma(unpremul);
        dirLum = mix(dirLum, colLum * 0.72f, metalBlend);
        indLum = mix(indLum, colLum * 0.22f, metalBlend);
    }
    else
    {
        float colLum = sl_luma(unpremul);
        dirLum = colLum * 0.75f;
        indLum = colLum * 0.22f;
        specLum = max(colLum - 0.85f, 0.0f);
    }

    float fullLum = 0.78f * (dirLum + indLum) + specLum;

    outG0[idx] = half4(
        half(sl_linToDispScalar(fullLum)),
        half(sl_linToDispScalar(dirLum)),
        half(sl_linToDispScalar(indLum * 2.5f)),
        half(sl_linToDispScalar(specLum * 1.5f)));
    outG1[idx] = half4(half3(N * 0.5f + 0.5f), half(alpha > 0.01f ? 1.0f : 0.0f));
}

// ============================================================================
// 3. Pyramid Downsample & Bilinear Upsample (half4)
// ============================================================================

kernel void stylit_downsample_half4(
    device const half4* src [[buffer(0)]],
    device half4* dst [[buffer(1)]],
    constant uint4& dims [[buffer(2)]],  // (srcW, srcH, dstW, dstH)
    uint2 gid [[thread_position_in_grid]])
{
    uint srcW = dims.x, srcH = dims.y, dstW = dims.z, dstH = dims.w;
    if (gid.x >= dstW || gid.y >= dstH)
        return;

    // 2x2 area box filter mapped cleanly for arbitrary odd/even dimensions
    float fx = (float(gid.x) + 0.5f) * (float(srcW) / float(dstW)) - 0.5f;
    float fy = (float(gid.y) + 0.5f) * (float(srcH) / float(dstH)) - 0.5f;
    int x0 = int(floor(fx));
    int y0 = int(floor(fy));

    float4 s00 = float4(src[sl_idx(x0, y0, srcW, srcH)]);
    float4 s10 = float4(src[sl_idx(x0 + 1, y0, srcW, srcH)]);
    float4 s01 = float4(src[sl_idx(x0, y0 + 1, srcW, srcH)]);
    float4 s11 = float4(src[sl_idx(x0 + 1, y0 + 1, srcW, srcH)]);
    dst[gid.y * dstW + gid.x] = half4((s00 + s10 + s01 + s11) * 0.25f);
}

// Mask-aware downsample for G1 (valid mask requires all 4 children valid so source borders never bleed in).
kernel void stylit_downsample_g1(
    device const half4* src [[buffer(0)]],
    device half4* dst [[buffer(1)]],
    constant uint4& dims [[buffer(2)]],
    constant int& strictMask [[buffer(3)]],  // 1 for source (erode mask), 0 for target (any foreground)
    uint2 gid [[thread_position_in_grid]])
{
    uint srcW = dims.x, srcH = dims.y, dstW = dims.z, dstH = dims.w;
    if (gid.x >= dstW || gid.y >= dstH)
        return;

    float fx = (float(gid.x) + 0.5f) * (float(srcW) / float(dstW)) - 0.5f;
    float fy = (float(gid.y) + 0.5f) * (float(srcH) / float(dstH)) - 0.5f;
    int x0 = int(floor(fx));
    int y0 = int(floor(fy));

    float4 s00 = float4(src[sl_idx(x0, y0, srcW, srcH)]);
    float4 s10 = float4(src[sl_idx(x0 + 1, y0, srcW, srcH)]);
    float4 s01 = float4(src[sl_idx(x0, y0 + 1, srcW, srcH)]);
    float4 s11 = float4(src[sl_idx(x0 + 1, y0 + 1, srcW, srcH)]);

    float w00 = s00.w > 0.5f ? 1.0f : 0.0f;
    float w10 = s10.w > 0.5f ? 1.0f : 0.0f;
    float w01 = s01.w > 0.5f ? 1.0f : 0.0f;
    float w11 = s11.w > 0.5f ? 1.0f : 0.0f;
    float wSum = w00 + w10 + w01 + w11;

    float3 avgN = wSum > 0.0f ? (s00.xyz * w00 + s10.xyz * w10 + s01.xyz * w01 + s11.xyz * w11) / wSum
                              : float3(0.5f, 0.5f, 1.0f);
    float outMask = (strictMask != 0) ? ((wSum >= 3.5f) ? 1.0f : 0.0f) : ((wSum >= 0.5f) ? 1.0f : 0.0f);
    dst[gid.y * dstW + gid.x] = half4(half3(avgN), half(outMask));
}

kernel void stylit_upsample_half4(
    device const half4* src [[buffer(0)]],
    device half4* dst [[buffer(1)]],
    constant uint4& dims [[buffer(2)]],  // (srcW, srcH, dstW, dstH)
    uint2 gid [[thread_position_in_grid]])
{
    uint srcW = dims.x, srcH = dims.y, dstW = dims.z, dstH = dims.w;
    if (gid.x >= dstW || gid.y >= dstH)
        return;

    float fx = (float(gid.x) + 0.5f) * (float(srcW) / float(dstW)) - 0.5f;
    float fy = (float(gid.y) + 0.5f) * (float(srcH) / float(dstH)) - 0.5f;
    int x0 = clamp(int(floor(fx)), 0, int(srcW) - 1);
    int y0 = clamp(int(floor(fy)), 0, int(srcH) - 1);
    int x1 = min(x0 + 1, int(srcW) - 1);
    int y1 = min(y0 + 1, int(srcH) - 1);
    float wx = clamp(fx - float(x0), 0.0f, 1.0f);
    float wy = clamp(fy - float(y0), 0.0f, 1.0f);

    float4 s00 = float4(src[uint(y0) * srcW + uint(x0)]);
    float4 s10 = float4(src[uint(y0) * srcW + uint(x1)]);
    float4 s01 = float4(src[uint(y1) * srcW + uint(x0)]);
    float4 s11 = float4(src[uint(y1) * srcW + uint(x1)]);

    float4 top = mix(s00, s10, wx);
    float4 bot = mix(s01, s11, wx);
    dst[gid.y * dstW + gid.x] = half4(mix(top, bot, wy));
}

// ============================================================================
// 4. Patch Error Evaluation Helper
// ============================================================================

inline bool sl_isValidSource(int2 q, uint srcW, uint srcH, device const half4* srcG1)
{
    if (q.x < 2 || q.y < 2 || q.x + 2 >= int(srcW) || q.y + 2 >= int(srcH))
        return false;
    return srcG1[uint(q.y) * srcW + uint(q.x)].w > 0.5h;
}

inline int2 sl_projectToValidSource(int2 q, uint srcW, uint srcH, device const half4* srcG1)
{
    q.x = clamp(q.x, 2, max(2, int(srcW) - 3));
    q.y = clamp(q.y, 2, max(2, int(srcH) - 3));
    if (srcG1[uint(q.y) * srcW + uint(q.x)].w > 0.5h)
        return q;
    // Pull smoothly toward center until inside valid mask
    float2 c = float2(float(srcW) * 0.5f, float(srcH) * 0.5f);
    float2 d = float2(q) - c;
    for (int step = 1; step <= 6; ++step)
    {
        float t = 1.0f - float(step) * 0.15f;
        int2 p = int2(round(c + d * t));
        p.x = clamp(p.x, 2, max(2, int(srcW) - 3));
        p.y = clamp(p.y, 2, max(2, int(srcH) - 3));
        if (srcG1[uint(p.y) * srcW + uint(p.x)].w > 0.5h)
            return p;
    }
    return int2(int(srcW) / 2, int(srcH) / 2);
}

inline float sl_patchCost(
    int2 p,
    int2 q,
    device const half4* tgtG0,
    device const half4* tgtG1,
    device const half4* tgtSynth,
    device const half4* srcG0,
    device const half4* srcG1,
    device const half4* srcStyle,
    device const float* occBlur,
    constant StylitLevelUniforms& u,
    bool useStyleTerm,
    bool useUniformity)
{
    float errSum = 0.0f;
    float wSum = 0.0f;

    for (int dy = -2; dy <= 2; ++dy)
    {
        int ty = clamp(p.y + dy, 0, int(u.tgtH) - 1);
        int sy = clamp(q.y + dy, 0, int(u.srcH) - 1);
        uint tRow = uint(ty) * u.tgtW;
        uint sRow = uint(sy) * u.srcW;
        for (int dx = -2; dx <= 2; ++dx)
        {
            int tx = clamp(p.x + dx, 0, int(u.tgtW) - 1);
            int sx = clamp(q.x + dx, 0, int(u.srcW) - 1);
            uint ti = tRow + uint(tx);
            uint si = sRow + uint(sx);

            half4 tg1 = tgtG1[ti];
            float fgW = tg1.w > 0.5h ? 1.0f : 0.12f;

            float4 dg0 = float4(tgtG0[ti] - srcG0[si]);
            float3 dn = float3(tg1.xyz - srcG1[si].xyz);

            // Illumination LPEs drive lighting accuracy; style coherence term scaled comparably
            // (Fišer et al. 2016 / EbSynth) so whole brushstrokes transfer coherently without speckling.
            float gErr = dg0.x * dg0.x * 1.15f + dg0.y * dg0.y * 1.00f +
                         dg0.z * dg0.z * 0.55f + dg0.w * dg0.w * 0.90f +
                         dot(dn, dn) * 0.28f;

            float sErr = 0.0f;
            if (useStyleTerm)
            {
                float3 ds = float3(tgtSynth[ti].rgb - srcStyle[si].rgb);
                sErr = dot(ds, ds) * 5.5f;
            }

            errSum += fgW * (gErr + u.styleWeight * sErr);
            wSum += fgW;
        }
    }

    float avgErr = errSum / max(wSum, 1.0f);
    if (useUniformity)
    {
        float normOcc = occBlur[uint(q.y) * u.srcW + uint(q.x)];
        // Smooth gentle penalty above 1.0x average usage so coherent strokes aren't shattered
        float excess = max(normOcc - 1.0f, 0.0f);
        avgErr += u.uniformity * 0.08f * excess;
    }
    return avgErr;
}

// ============================================================================
// 5. Coarsest NNF Init (LitSphere normal-guided + stratified random search)
// ============================================================================

kernel void stylit_init_nnf(
    device const half4* tgtG0 [[buffer(0)]],
    device const half4* tgtG1 [[buffer(1)]],
    device const half4* srcG0 [[buffer(2)]],
    device const half4* srcG1 [[buffer(3)]],
    device const half4* srcStyle [[buffer(4)]],
    device uint2* outNnf [[buffer(5)]],
    device half4* outSynth [[buffer(6)]],
    constant StylitLevelUniforms& u [[buffer(7)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.tgtW || gid.y >= u.tgtH)
        return;

    const uint idx = gid.y * u.tgtW + gid.x;
    half4 tg1 = tgtG1[idx];
    if (tg1.w < 0.5h)
    {
        outNnf[idx] = uint2(sl_packCoord(int2(int(u.srcW) / 2, int(u.srcH) / 2)), as_type<uint>(1e6f));
        outSynth[idx] = half4(0.0h);
        return;
    }

    uint rng = sl_hash(gid.x * 1973u + gid.y * 9277u + uint(u.seed) * 26699u + 17u);

    // Candidate 0: LitSphere normal-guided projection with tiny jitter
    float3 N = float3(tg1.xyz) * 2.0f - 1.0f;
    // One after the other: which of two arguments comes first is up to the compiler.
    float2 jitter;
    jitter.x = (sl_rand01(rng) - 0.5f) * 0.08f;
    jitter.y = (sl_rand01(rng) - 0.5f) * 0.08f;
    int2 bestQ = int2(round((N.xy * 0.40f + 0.5f + jitter) * float2(float(u.srcW), float(u.srcH))));
    bestQ = sl_projectToValidSource(bestQ, u.srcW, u.srcH, srcG1);
    float bestErr = sl_patchCost(int2(gid), bestQ, tgtG0, tgtG1, srcStyle, srcG0, srcG1, srcStyle,
                                 nullptr, u, false, false);

    // Test 10 stratified random candidates inside the source sphere to catch flipped lighting angles!
    for (int k = 0; k < 10; ++k)
    {
        float ang = (float(k) + sl_rand01(rng)) * (6.2831853f / 10.0f);
        float rad = sqrt(sl_rand01(rng)) * 0.41f;
        int2 cand = int2(round((float2(0.5f) + float2(cos(ang), sin(ang)) * rad) *
                               float2(float(u.srcW), float(u.srcH))));
        cand = sl_projectToValidSource(cand, u.srcW, u.srcH, srcG1);
        float err = sl_patchCost(int2(gid), cand, tgtG0, tgtG1, srcStyle, srcG0, srcG1, srcStyle,
                                 nullptr, u, false, false);
        if (err < bestErr)
        {
            bestErr = err;
            bestQ = cand;
        }
    }

    outNnf[idx] = uint2(sl_packCoord(bestQ), as_type<uint>(bestErr));
    outSynth[idx] = srcStyle[uint(bestQ.y) * u.srcW + uint(bestQ.x)];
}

// ============================================================================
// 6. Upsample NNF between pyramid levels
// ============================================================================

kernel void stylit_upsample_nnf(
    device const uint2* prevNnf [[buffer(0)]],
    device const half4* tgtG0 [[buffer(1)]],
    device const half4* tgtG1 [[buffer(2)]],
    device const half4* tgtSynth [[buffer(3)]],
    device const half4* srcG0 [[buffer(4)]],
    device const half4* srcG1 [[buffer(5)]],
    device const half4* srcStyle [[buffer(6)]],
    device uint2* outNnf [[buffer(7)]],
    constant StylitLevelUniforms& u [[buffer(8)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.tgtW || gid.y >= u.tgtH)
        return;

    const uint idx = gid.y * u.tgtW + gid.x;
    if (tgtG1[idx].w < 0.5h)
    {
        outNnf[idx] = uint2(sl_packCoord(int2(int(u.srcW) / 2, int(u.srcH) / 2)), as_type<uint>(1e6f));
        return;
    }

    int px = min(int(gid.x) / 2, int(u.prevTgtW) - 1);
    int py = min(int(gid.y) / 2, int(u.prevTgtH) - 1);
    int2 parentQ = sl_unpackCoord(prevNnf[uint(py) * u.prevTgtW + uint(px)].x);

    float scaleX = float(u.srcW) / max(float(u.prevSrcW), 1.0f);
    float scaleY = float(u.srcH) / max(float(u.prevSrcH), 1.0f);
    int2 q = int2(round(float2(parentQ) * float2(scaleX, scaleY))) + int2(int(gid.x & 1u), int(gid.y & 1u));
    q = sl_projectToValidSource(q, u.srcW, u.srcH, srcG1);

    float err = sl_patchCost(int2(gid), q, tgtG0, tgtG1, tgtSynth, srcG0, srcG1, srcStyle,
                             nullptr, u, true, false);
    outNnf[idx] = uint2(sl_packCoord(q), as_type<uint>(err));
}

// ============================================================================
// 7. Occurrence Histogram + 3x3 Smoothing (Anti-Repetition Uniformity Penalty)
// ============================================================================

kernel void stylit_clear_occ(
    device uint* occ [[buffer(0)]],
    device uint* counts [[buffer(1)]],  // [0] = fgTargetPixels, [1] = validSrcPixels
    constant uint& totalSrc [[buffer(2)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid < totalSrc)
        occ[gid] = 0u;
    if (gid == 0u)
    {
        counts[0] = 0u;
        counts[1] = 0u;
    }
}

kernel void stylit_count_valid_src(
    device const half4* srcG1 [[buffer(0)]],
    device atomic_uint* counts [[buffer(1)]],
    constant uint2& srcSize [[buffer(2)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= srcSize.x || gid.y >= srcSize.y)
        return;
    if (srcG1[gid.y * srcSize.x + gid.x].w > 0.5h)
        atomic_fetch_add_explicit(&counts[1], 1u, memory_order_relaxed);
}

kernel void stylit_count_occ(
    device const uint2* nnf [[buffer(0)]],
    device const half4* tgtG1 [[buffer(1)]],
    device atomic_uint* occ [[buffer(2)]],
    device atomic_uint* counts [[buffer(3)]],
    constant StylitLevelUniforms& u [[buffer(4)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.tgtW || gid.y >= u.tgtH)
        return;
    const uint idx = gid.y * u.tgtW + gid.x;
    if (tgtG1[idx].w < 0.5h)
        return;
    int2 q = sl_unpackCoord(nnf[idx].x);
    if (q.x >= 0 && q.y >= 0 && q.x < int(u.srcW) && q.y < int(u.srcH))
    {
        atomic_fetch_add_explicit(&occ[uint(q.y) * u.srcW + uint(q.x)], 1u, memory_order_relaxed);
        atomic_fetch_add_explicit(&counts[0], 1u, memory_order_relaxed);
    }
}

kernel void stylit_blur_occ(
    device const uint* occ [[buffer(0)]],
    device const uint* counts [[buffer(1)]],
    device float* occBlur [[buffer(2)]],
    constant uint2& srcSize [[buffer(3)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= srcSize.x || gid.y >= srcSize.y)
        return;

    float expected = max(float(counts[0]) / max(float(counts[1]), 1.0f), 1.0f);
    float sum = 0.0f;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx)
            sum += float(occ[sl_idx(int(gid.x) + dx, int(gid.y) + dy, srcSize.x, srcSize.y)]);
    float norm = (sum / 9.0f) / expected;
    // Clamp gently so extreme outliers don't completely break lighting fidelity
    occBlur[gid.y * srcSize.x + gid.x] = min(norm, 6.0f);
}

// ============================================================================
// 8. Red-Black Checkerboard Guided PatchMatch (EbSynth-style parallel sweep)
// ============================================================================

kernel void stylit_patchmatch_step(
    device const half4* tgtG0 [[buffer(0)]],
    device const half4* tgtG1 [[buffer(1)]],
    device const half4* tgtSynth [[buffer(2)]],
    device const half4* srcG0 [[buffer(3)]],
    device const half4* srcG1 [[buffer(4)]],
    device const half4* srcStyle [[buffer(5)]],
    device const float* occBlur [[buffer(6)]],
    device uint2* nnf [[buffer(7)]],
    constant StylitLevelUniforms& u [[buffer(8)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.tgtW || gid.y >= u.tgtH)
        return;
    if (int((gid.x + gid.y) & 1u) != u.parity)
        return;

    const uint idx = gid.y * u.tgtW + gid.x;
    if (tgtG1[idx].w < 0.5h)
        return;

    const bool useStyle = (u.isFirstIter == 0);
    const bool useUnif = (u.uniformity > 1e-4f);
    const int2 p = int2(gid);

    // Re-evaluate current match with up-to-date Synth_T & OccBlur
    int2 bestQ = sl_unpackCoord(nnf[idx].x);
    bestQ = sl_projectToValidSource(bestQ, u.srcW, u.srcH, srcG1);
    float bestErr = sl_patchCost(p, bestQ, tgtG0, tgtG1, tgtSynth, srcG0, srcG1, srcStyle,
                                 occBlur, u, useStyle, useUnif);

    // 1. Coherent neighbor propagation (4 orthogonal + 4 knight-step opposite-parity neighbors — 100% race-free!)
    const int2 dirs[8] = {
        int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1),
        int2(-2, -1), int2(2, 1), int2(-1, 2), int2(1, -2)};
    for (int d = 0; d < 8; ++d)
    {
        int2 np = p + dirs[d];
        if (np.x < 0 || np.y < 0 || np.x >= int(u.tgtW) || np.y >= int(u.tgtH))
            continue;
        uint nidx = uint(np.y) * u.tgtW + uint(np.x);
        if (tgtG1[nidx].w < 0.5h)
            continue;
        int2 cand = sl_unpackCoord(nnf[nidx].x) - dirs[d];
        if (!sl_isValidSource(cand, u.srcW, u.srcH, srcG1))
            continue;
        if (cand.x == bestQ.x && cand.y == bestQ.y)
            continue;
        float err = sl_patchCost(p, cand, tgtG0, tgtG1, tgtSynth, srcG0, srcG1, srcStyle,
                                 occBlur, u, useStyle, useUnif);
        if (err < bestErr)
        {
            bestErr = err;
            bestQ = cand;
        }
    }

    // 2. Exponentially shrinking random search window around bestQ (only on early iterations so coherent strokes settle cleanly)
    uint rng = sl_hash(gid.x * 374761393u + gid.y * 668265263u +
                       uint(u.iter * 127 + u.parity * 31 + u.seed * 997 + 13));
    int rad = max(int(min(u.srcW, u.srcH)) / 3, 4);
    const int searchSteps = (u.iter == 0) ? 3 : 2;
    for (int s = 0; s < searchSteps && rad >= 2; ++s)
    {
        int rx = int(round((sl_rand01(rng) * 2.0f - 1.0f) * float(rad)));
        int ry = int(round((sl_rand01(rng) * 2.0f - 1.0f) * float(rad)));
        int2 cand = bestQ + int2(rx, ry);
        if (sl_isValidSource(cand, u.srcW, u.srcH, srcG1))
        {
            float err = sl_patchCost(p, cand, tgtG0, tgtG1, tgtSynth, srcG0, srcG1, srcStyle,
                                     occBlur, u, useStyle, useUnif);
            if (err < bestErr)
            {
                bestErr = err;
                bestQ = cand;
            }
        }
        rad /= 2;
    }

    nnf[idx] = uint2(sl_packCoord(bestQ), as_type<uint>(bestErr));
}

// ============================================================================
// 9. Error-Weighted 5x5 Patch Voting Reconstruction
// ============================================================================

kernel void stylit_vote(
    device const uint2* nnf [[buffer(0)]],
    device const half4* tgtG1 [[buffer(1)]],
    device const half4* srcStyle [[buffer(2)]],
    device half4* outSynth [[buffer(3)]],
    constant StylitLevelUniforms& u [[buffer(4)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.tgtW || gid.y >= u.tgtH)
        return;

    const uint idx = gid.y * u.tgtW + gid.x;
    if (tgtG1[idx].w < 0.5h)
    {
        outSynth[idx] = half4(0.0h);
        return;
    }

    float3 sumC = float3(0.0f);
    float sumW = 0.0f;

    // On final synthesis pass (u._pad0 == 1), use tight 3x3 sharp voting to keep brushstrokes razor crisp!
    const int voteRad = (u._pad0 != 0) ? 1 : 2;
    for (int dy = -voteRad; dy <= voteRad; ++dy)
    {
        int ny = int(gid.y) + dy;
        if (ny < 0 || ny >= int(u.tgtH))
            continue;
        uint row = uint(ny) * u.tgtW;
        for (int dx = -voteRad; dx <= voteRad; ++dx)
        {
            int nx = int(gid.x) + dx;
            if (nx < 0 || nx >= int(u.tgtW))
                continue;
            uint nidx = row + uint(nx);
            if (tgtG1[nidx].w < 0.5h)
                continue;
            uint2 entry = nnf[nidx];
            int2 q = sl_unpackCoord(entry.x) - int2(dx, dy);
            if (q.x < 0 || q.y < 0 || q.x >= int(u.srcW) || q.y >= int(u.srcH))
                continue;

            float err = max(as_type<float>(entry.y), 0.0f);
            // Sharp inverse-error weighting keeps impasto ridges, gouache planes, and pencil strokes crisp
            float spatial = (dx == 0 && dy == 0) ? 2.2f : exp(-0.35f * float(dx * dx + dy * dy));
            float w = spatial / (0.008f + err * err * 18.0f + err * 0.25f);
            sumC += float3(srcStyle[uint(q.y) * u.srcW + uint(q.x)].rgb) * w;
            sumW += w;
        }
    }

    float3 res = sumW > 1e-6f ? (sumC / sumW) : float3(0.0f);
    outSynth[idx] = half4(half3(res), 1.0h);
}

// ============================================================================
// 10. Finalize: OKLab Scene Color Transfer + Fused Line Compositing
// ============================================================================

kernel void stylit_finalize(
    device const half4* synthDisp [[buffer(0)]],
    device const half4* tgtG0 [[buffer(1)]],
    device const float* inColor [[buffer(2)]],
    device const float* inAlbedo [[buffer(3)]],
    device const float* inLines [[buffer(4)]],
    device float* outColor [[buffer(5)]],
    constant StylitPrepUniforms& u [[buffer(6)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const uint idx = gid.y * u.width + gid.x;
    float4 orig = sl_loadFloat4(inColor, idx);
    float alpha = clamp(orig.a, 0.0f, 1.0f);

    float4 baseLin = orig;
    if (alpha >= 0.01f)
    {
        float3 synthSrgb = clamp(float3(synthDisp[idx].rgb), 0.0f, 1.0f);
        float3 finalDisp = synthSrgb;

        if (u.colorPreserve > 1e-4f)
        {
            float3 origLin = max(orig.rgb / max(alpha, 1e-3f), float3(0.0f));
            float3 origDisp = sl_linToDisp(origLin);
            float3 albLin = max(sl_loadFloat3(inAlbedo, idx), float3(0.0f));
            float3 albDisp = sl_linToDisp(albLin);

            // Convert synthesized stroke, smooth guide, and scene color to perceptual OKLab.
            float3 sLab = sl_linearSrgbToOklab(sl_dispToLin(synthSrgb));
            float3 tLab = sl_linearSrgbToOklab(sl_dispToLin(origDisp));
            float3 aLab = sl_linearSrgbToOklab(sl_dispToLin(albDisp));

            // Smooth guide luminance in OKLab space: subtracting it from sLab.x isolates pure
            // brushstroke relief, paper grain, backrun edges, and hatch texture!
            float guideSrgb = clamp(float(tgtG0[idx].x), 0.0f, 1.0f);
            float guideL = sl_linearSrgbToOklab(sl_dispToLin(float3(guideSrgb))).x;
            float brushDetail = sLab.x - guideL;

            // Preserve true scene value contrast (deep reds stay deep, shadows stay rich)
            // while superimposing 100%+ of the artist's brushstroke luminance variation!
            float L_tgt = clamp(mix(tLab.x, sLab.x, 0.20f) + brushDetail * 1.15f, 0.0f, 1.0f);

            // Preserve scene material chroma while keeping the artist's warm/cool color grading!
            float2 sceneAB = mix(tLab.yz, aLab.yz, 0.20f * (1.0f - tLab.x));
            float2 artAB = sLab.yz * 0.45f;
            float2 ab_tgt = sceneAB + artAB;

            float3 outLab = float3(
                mix(sLab.x, L_tgt, u.colorPreserve),
                mix(sLab.yz, ab_tgt, u.colorPreserve));

            float3 outLinSrgb = max(sl_oklabToLinearSrgb(outLab), float3(0.0f));
            finalDisp = fast::powr(clamp(outLinSrgb, 0.0f, 1.0f), float3(1.0f / 2.2f));
        }

        float3 styledLin = sl_dispToLin(finalDisp);
        baseLin = float4(styledLin * alpha, alpha);
    }

    // Fused line compositing (matches compositeLines in styleKernels.metal)
    if (u.hasLines != 0 && u.lineMix > 0.0f)
    {
        float4 l = sl_loadFloat4(inLines, idx);
        float la = clamp(l.a * u.lineMix, 0.0f, 1.0f);
        if (la > 0.0f)
        {
            float oneMinus = 1.0f - la;
            baseLin = float4(l.rgb * u.lineMix + baseLin.rgb * oneMinus, la + baseLin.a * oneMinus);
        }
    }

    sl_storeFloat4(outColor, idx, baseLin);
}
