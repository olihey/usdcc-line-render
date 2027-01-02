// Classical NPR full-frame stylization kernels (Metal).
// 1. Watercolor (Montesdeoca / Bousseau): separable half4 bilateral wash smoothing, wet-in-wet
//    curl-noise pigment bleed, RGBD/normal/primId edge darkening, paper granulation & dry-brush.
// 2. Painterly (Arcane-inspired): GPU joint-bilateral LPE pre-filtering + relighting with noise-broken
//    light steps and warm/cool shadow tinting, structure-tensor flow, register-lean 8-sector
//    Anisotropic Kuwahara brushwork, canvas/bristle grain, and optional fused line compositing.
// styleKernelsAsCpp.h makes this C++ for the CPU and for CUDA, with what it needs from metalAsCpp.h.
#ifdef __METAL_VERSION__
#include <metal_stdlib>
using namespace metal;
#endif

struct StyleUniforms
{
    uint width;
    uint height;
    float brushSize;
    float granulation;
    float edgeDarkening;
    float wetness;
    float paperScale;
    int lightSteps;
    float shadowCoolness;
    int seed;
    int hasLpes;
    float lineMix;
    int hasLines;
    int _pad0;
    int _pad1;
    int _pad2;
};

// --- Color & Tone helpers ---

inline float3 acesFilmic(float3 x)
{
    x = max(x, float3(0.0f));
    const float a = 2.51f, b = 0.03f, c = 2.43f, d = 0.59f, e = 0.14f;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0f, 1.0f);
}

inline float3 linearToDisplay(float3 lin)
{
    float3 tm = acesFilmic(lin);
    return fast::powr(clamp(tm, 0.0f, 1.0f), float3(1.0f / 2.2f));
}

inline float3 displayToLinear(float3 disp)
{
    return fast::powr(clamp(disp, 0.0f, 1.0f), float3(2.2f));
}

inline float luma(float3 c)
{
    return dot(c, float3(0.2126f, 0.7152f, 0.0722f));
}

// --- Deterministic procedural noise (paper heightfield & curl turbulence) ---

inline float hash21(float2 p, int seed)
{
    float3 p3 = fract(float3(p.xyx) * 0.1031f + float(seed) * 0.0713f);
    p3 += dot(p3, p3.yzx + 33.33f);
    return fract((p3.x + p3.y) * p3.z);
}

inline float valueNoise(float2 p, int seed)
{
    float2 i = floor(p);
    float2 f = fract(p);
    float2 u = f * f * (3.0f - 2.0f * f);
    float a = hash21(i + float2(0.0f, 0.0f), seed);
    float b = hash21(i + float2(1.0f, 0.0f), seed);
    float c = hash21(i + float2(0.0f, 1.0f), seed);
    float d = hash21(i + float2(1.0f, 1.0f), seed);
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

inline float fbm2(float2 p, int seed)
{
    float n0 = valueNoise(p, seed);
    float n1 = valueNoise(p * 2.03f + float2(13.7f, 7.1f), seed + 17);
    return n0 * 0.6667f + n1 * 0.3333f;
}

inline float fbm(float2 p, int seed)
{
    float sum = 0.0f;
    float amp = 0.5f;
    for (int i = 0; i < 4; ++i)
    {
        sum += amp * valueNoise(p, seed + i * 17);
        p = p * 2.03f + float2(13.7f, 7.1f);
        amp *= 0.5f;
    }
    return sum;
}

inline float2 curlNoise(float2 p, int seed)
{
    const float eps = 0.25f;
    float n1 = fbm2(p + float2(0.0f, eps), seed);
    float n2 = fbm2(p - float2(0.0f, eps), seed);
    float n3 = fbm2(p + float2(eps, 0.0f), seed);
    float n4 = fbm2(p - float2(eps, 0.0f), seed);
    return float2((n1 - n2) * (0.5f / eps), -(n3 - n4) * (0.5f / eps));
}

// Cold-press watercolor paper heightfield in [0, 1].
inline float paperHeight(float2 coord, float scale, int seed)
{
    float s = max(scale, 0.5f);
    float coarse = fbm2(coord / (s * 2.5f), seed + 101);
    float grain = valueNoise(coord / s, seed + 211);
    float fine = valueNoise(coord / max(s * 0.45f, 0.5f), seed + 307);
    return clamp(coarse * 0.50f + grain * 0.35f + fine * 0.15f, 0.0f, 1.0f);
}

// Subtractive-inspired pigment blend (avoids muddy grey midpoints when mixing complementary hues).
inline float3 mixPigment(float3 a, float3 b, float t)
{
    float3 linMix = mix(a, b, t);
    float3 subMix = fast::powr(max(a, float3(1e-4f)), float3(1.0f - t)) *
                    fast::powr(max(b, float3(1e-4f)), float3(t));
    return mix(linMix, subMix, 0.55f);
}

// Bousseau et al. 2006 pigment density modulation: d > 1 darkens & saturates, d < 1 lightens.
inline float3 applyPigmentDensity(float3 c, float density)
{
    return clamp(c - (c - c * c) * (density - 1.0f), 0.0f, 1.0f);
}

inline uint idxOf(int x, int y, uint width, uint height)
{
    uint cx = uint(clamp(x, 0, int(width) - 1));
    uint cy = uint(clamp(y, 0, int(height) - 1));
    return cy * width + cx;
}

// --- Objects and smoke in the ids (settleVolumes in styleFrame.h) ---

constant int kVolumeId = -2;

// The primId, whether or not the object is in front of smoke; negative for smoke and the background.
inline int objectOf(int id)
{
    return id <= -3 ? -3 - id : id;
}

// Whether one of two pixels is smoke. Their depths and normals say nothing of an edge then.
inline bool anySmoke(int a, int b)
{
    return a == kVolumeId || b == kVolumeId;
}

// Whether two pixels are of objects with an edge between them. Smoke has one only against what is in front of it: it
// fades into everything else.
inline bool isApart(int a, int b)
{
    if (anySmoke(a, b))
        return min(a, b) <= -3;
    return objectOf(a) != objectOf(b);
}

inline float3 loadFloat3(device const float* buf, uint idx)
{
    return float3(buf[idx * 3 + 0], buf[idx * 3 + 1], buf[idx * 3 + 2]);
}

inline float4 loadFloat4(device const float* buf, uint idx)
{
    return float4(buf[idx * 4 + 0], buf[idx * 4 + 1], buf[idx * 4 + 2], buf[idx * 4 + 3]);
}

inline void storeFloat4(device float* buf, uint idx, float4 v)
{
    buf[idx * 4 + 0] = v.x;
    buf[idx * 4 + 1] = v.y;
    buf[idx * 4 + 2] = v.z;
    buf[idx * 4 + 3] = v.w;
}

inline float4 compositeLines(float4 baseLin, device const float* inLines, uint idx, float lineMix, int hasLines)
{
    if (hasLines == 0 || lineMix <= 0.0f)
        return baseLin;
    float4 l = loadFloat4(inLines, idx);
    float la = clamp(l.w * lineMix, 0.0f, 1.0f);
    if (la <= 0.0f)
        return baseLin;
    float oneMinus = 1.0f - la;
    return float4(l.rgb * lineMix + baseLin.rgb * oneMinus, la + baseLin.w * oneMinus);
}

// ============================================================================
// WATERCOLOR PIPELINE (pre-convert -> separable bilateral H/V -> bleed -> finish)
// ============================================================================

// Pass 0: Pre-convert beauty to display-space half4 and pack unit normal + depth once per pixel.
kernel void wc_prep_display(
    device const float* inColor [[buffer(0)]],
    device const float* inDepth [[buffer(1)]],
    device const float* inNormal [[buffer(2)]],
    device half4* outDisp [[buffer(3)]],
    device half4* outGuide [[buffer(4)]],
    constant StyleUniforms& u [[buffer(5)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const uint cidx = gid.y * u.width + gid.x;
    float4 lin = loadFloat4(inColor, cidx);
    float alpha = clamp(lin.w, 0.0f, 1.0f);
    float3 disp = alpha > 1e-4f ? linearToDisplay(lin.rgb / alpha) : float3(0.0f);
    outDisp[cidx] = half4(half3(disp), half(alpha));

    float3 n = loadFloat3(inNormal, cidx);
    float nLen = length(n);
    float3 unitN = nLen > 0.1f ? (n / nLen) : float3(0.0f);
    outGuide[cidx] = half4(half3(unitN), half(inDepth[cidx]));
}

// Pass 1 (H & V): Separable edge-preserving bilateral wash smoothing in display space.
kernel void wc_wash_separable(
    device const half4* inDisp [[buffer(0)]],
    device const half4* inGuide [[buffer(1)]],
    device const int* inPrimId [[buffer(2)]],
    device half4* outWash [[buffer(3)]],
    constant StyleUniforms& u [[buffer(4)]],
    constant int& horizontal [[buffer(5)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const int cx = int(gid.x);
    const int cy = int(gid.y);
    const uint cidx = gid.y * u.width + gid.x;

    float4 center = float4(inDisp[cidx]);
    float3 centerDisp = center.rgb;
    float centerAlpha = center.w;
    float4 cGuide = float4(inGuide[cidx]);
    float3 centerN = cGuide.xyz;
    float centerDepth = cGuide.w;
    bool hasCenterN = dot(centerN, centerN) > 0.01f;
    int centerId = inPrimId[cidx];

    int r = clamp(int(round(u.brushSize)), 1, 10);
    float sigmaSpace = max(float(r) * 0.65f, 1.0f);
    float inv2Space = 1.0f / (2.0f * sigmaSpace * sigmaSpace);

    float3 sumRgb = float3(0.0f);
    float sumAlpha = 0.0f;
    float sumW = 0.0f;

    for (int d = -r; d <= r; ++d)
    {
        int sx = horizontal != 0 ? (cx + d) : cx;
        int sy = horizontal != 0 ? cy : (cy + d);
        uint nidx = idxOf(sx, sy, u.width, u.height);

        float4 nb = float4(inDisp[nidx]);
        float nAlpha = nb.w;
        float3 nDisp = nb.rgb;
        float4 nGuide = float4(inGuide[nidx]);

        float wSpace = fast::exp(-float(d * d) * inv2Space);
        float3 dCol = nDisp - centerDisp;
        float wColor = fast::exp(-dot(dCol, dCol) * (1.0f / 0.06f));
        float dd = anySmoke(inPrimId[nidx], centerId) ? 0.0f : nGuide.w - centerDepth;
        float wDepth = fast::exp(-(dd * dd) * (1.0f / 0.0004f));
        float wId = isApart(inPrimId[nidx], centerId) ? 0.15f : 1.0f;

        float wNorm = 1.0f;
        if (hasCenterN && dot(nGuide.xyz, nGuide.xyz) > 0.01f)
        {
            float nd = max(dot(centerN, nGuide.xyz), 0.0f);
            float nd2 = nd * nd;
            wNorm = nd2 * nd2;
        }

        float w = wSpace * wColor * wDepth * wId * wNorm;
        sumRgb += nDisp * (w * nAlpha);
        sumAlpha += nAlpha * w;
        sumW += w;
    }

    float outAlpha = sumW > 1e-5f ? (sumAlpha / sumW) : centerAlpha;
    float3 outRgb = sumAlpha > 1e-5f ? (sumRgb / sumAlpha) : centerDisp;

    if (horizontal == 0)
    {
        // Apply organic pigment concentration drift after vertical pass completes.
        float turb = fbm2(float2(gid) / max(u.paperScale * 10.0f, 8.0f), u.seed + 53);
        float washDensity = 1.0f + (turb - 0.5f) * 0.35f;
        outRgb = applyPigmentDensity(outRgb, washDensity);
    }

    outWash[cidx] = half4(half3(outRgb), half(outAlpha));
}

// Pass 2: Wet-in-wet curl-noise diffusion using subtractive pigment mixing.
kernel void wc_bleed(
    device const half4* inWash [[buffer(0)]],
    device const float* inDepth [[buffer(1)]],
    device half4* outBleed [[buffer(2)]],
    constant StyleUniforms& u [[buffer(3)]],
    device const int* inPrimId [[buffer(4)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const uint cidx = gid.y * u.width + gid.x;
    half4 centerH = inWash[cidx];
    if (u.wetness <= 0.001f)
    {
        outBleed[cidx] = centerH;
        return;
    }

    float4 center = float4(centerH);
    float centerDepth = inDepth[cidx];
    float2 p = float2(gid);
    float2 flow = curlNoise(p / max(u.paperScale * 6.0f, 6.0f), u.seed + 79);
    float reach = u.wetness * max(u.brushSize * 1.4f, 2.0f);

    float3 accumRgb = center.rgb;
    float accumAlpha = center.w;

    const int kTaps = 4;
    for (int i = 1; i <= kTaps; ++i)
    {
        float frac = float(i) / float(kTaps);
        float2 offset = flow * (reach * frac);
        for (int sign = -1; sign <= 1; sign += 2)
        {
            int sx = int(round(p.x + offset.x * float(sign)));
            int sy = int(round(p.y + offset.y * float(sign)));
            uint sidx = idxOf(sx, sy, u.width, u.height);
            float4 s = float4(inWash[sidx]);
            if (s.w < 0.01f)
                continue;
            float sDepth = inDepth[sidx];
            if (center.w > 0.05f && sDepth > centerDepth + 0.02f && !anySmoke(inPrimId[sidx], inPrimId[cidx]))
                continue;
            float tapW = (1.0f - 0.65f * frac) * u.wetness * 0.24f * s.w;
            if (accumAlpha < 0.01f)
            {
                accumRgb = s.rgb;
                accumAlpha = s.w * tapW;
            }
            else
            {
                accumRgb = mixPigment(accumRgb, s.rgb, clamp(tapW, 0.0f, 0.5f));
                accumAlpha = max(accumAlpha, s.w * tapW * 0.8f);
            }
        }
    }

    outBleed[cidx] = half4(half3(accumRgb), half(clamp(accumAlpha, 0.0f, 1.0f)));
}

// Pass 3: Edge darkening (pigment pooling), paper heightfield granulation, dry-brush, and fused line overlay.
kernel void wc_finish(
    device const half4* inBleed [[buffer(0)]],
    device const half4* inGuide [[buffer(1)]],
    device const int* inPrimId [[buffer(2)]],
    device const float* inLines [[buffer(3)]],
    device float* outLinear [[buffer(4)]],
    constant StyleUniforms& u [[buffer(5)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const int cx = int(gid.x);
    const int cy = int(gid.y);
    const uint cidx = gid.y * u.width + gid.x;

    float4 bleed = float4(inBleed[cidx]);
    float alpha = clamp(bleed.w, 0.0f, 1.0f);
    if (alpha <= 1e-4f)
    {
        storeFloat4(outLinear, cidx, compositeLines(float4(0.0f), inLines, cidx, u.lineMix, u.hasLines));
        return;
    }

    float3 col = bleed.rgb;
    float4 cGuide = float4(inGuide[cidx]);
    float3 centerN = cGuide.xyz;
    float centerDepth = cGuide.w;
    bool hasCenterN = dot(centerN, centerN) > 0.01f;
    int centerId = inPrimId[cidx];

    float edgeMax = 0.0f;
    const int2 offsets[8] = {
        int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1),
        int2(-2, 0), int2(2, 0), int2(0, -2), int2(0, 2)
    };
    for (int i = 0; i < 8; ++i)
    {
        uint nidx = idxOf(cx + offsets[i].x, cy + offsets[i].y, u.width, u.height);
        float falloff = (i < 4) ? 1.0f : 0.55f;

        float4 nb = float4(inBleed[nidx]);
        float4 nGuide = float4(inGuide[nidx]);
        float colorDiff = length(nb.rgb - col) * 1.4f;
        float alphaDiff = abs(nb.w - alpha) * 1.8f;
        const bool smoke = anySmoke(inPrimId[nidx], centerId);
        float depthDiff = smoke ? 0.0f : clamp(abs(nGuide.w - centerDepth) * 40.0f, 0.0f, 1.0f);
        float idDiff = isApart(inPrimId[nidx], centerId) ? 0.85f : 0.0f;

        float normDiff = (!smoke && hasCenterN && dot(nGuide.xyz, nGuide.xyz) > 0.01f)
                             ? clamp((1.0f - dot(centerN, nGuide.xyz)) * 1.5f, 0.0f, 1.0f)
                             : 0.0f;

        float e = max(max(colorDiff, alphaDiff), max(depthDiff, max(idDiff, normDiff))) * falloff;
        edgeMax = max(edgeMax, e);
    }

    float edgeFactor = smoothstep(0.12f, 0.85f, edgeMax);
    float edgeDensity = 1.0f + u.edgeDarkening * (1.25f * edgeFactor - 0.12f * (1.0f - edgeFactor));
    col = applyPigmentDensity(col, edgeDensity);

    float h = paperHeight(float2(gid), u.paperScale, u.seed);
    float granDensity = 1.0f + u.granulation * (0.5f - h) * 1.35f;
    col = applyPigmentDensity(col, granDensity);

    const float3 paperCol = float3(0.96f, 0.94f, 0.89f);
    float lum = luma(col);
    float dryReveal = smoothstep(0.62f, 0.96f, h) * smoothstep(0.45f, 0.95f, lum) * u.granulation * 0.45f;
    col = mix(col, paperCol, dryReveal);

    col *= mix(1.0f, 0.94f + 0.12f * h, u.granulation * 0.65f);

    float4 outLin = float4(displayToLinear(col) * alpha, alpha);
    storeFloat4(outLinear, cidx, compositeLines(outLin, inLines, cidx, u.lineMix, u.hasLines));
}

// ============================================================================
// PAINTERLY (ARCANE-INSPIRED) PIPELINE (half4 intermediates + register-lean Kuwahara)
// ============================================================================

// Pass 1: LPE stylized relighting with fast GPU joint-bilateral LPE pre-filtering.
kernel void paint_relight_and_tensor(
    device const float* inColor [[buffer(0)]],
    device const float* inAlbedo [[buffer(1)]],
    device const float* inNormal [[buffer(2)]],
    device const float* inDirect [[buffer(3)]],
    device const float* inIndirect [[buffer(4)]],
    device const float* inSpecular [[buffer(5)]],
    device const float* inDepth [[buffer(6)]],
    device const int* inPrimId [[buffer(7)]],
    device half4* outRelit [[buffer(8)]],
    constant StyleUniforms& u [[buffer(9)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const int cx = int(gid.x);
    const int cy = int(gid.y);
    const uint cidx = gid.y * u.width + gid.x;
    float4 beauty = loadFloat4(inColor, cidx);
    float alpha = clamp(beauty.w, 0.0f, 1.0f);

    float3 relitDisp = float3(0.0f);
    if (alpha > 1e-4f)
    {
        float3 unpremult = beauty.rgb / alpha;
        float3 baseDisp = linearToDisplay(unpremult);

        if (u.hasLpes != 0)
        {
            float3 albedo = max(loadFloat3(inAlbedo, cidx), float3(0.0f));
            float3 centerN = loadFloat3(inNormal, cidx);
            float centerNLen = length(centerN);
            float3 centerUnitN = centerNLen > 0.1f ? (centerN / centerNLen) : float3(0.0f, 0.0f, 1.0f);
            float centerDepth = inDepth[cidx];
            int centerId = inPrimId[cidx];

            // Fast 3x3 edge-preserving joint-bilateral pre-filter on raw LPEs guided by clean G-buffer.
            float3 direct = float3(0.0f);
            float3 indirect = float3(0.0f);
            float3 spec = float3(0.0f);
            float wSum = 0.0f;
            for (int dy = -1; dy <= 1; ++dy)
            {
                for (int dx = -1; dx <= 1; ++dx)
                {
                    uint nidx = idxOf(cx + dx, cy + dy, u.width, u.height);
                    float w = (dx == 0 && dy == 0) ? 1.0f : ((dx == 0 || dy == 0) ? 0.65f : 0.45f);
                    if (isApart(inPrimId[nidx], centerId))
                        w *= 0.02f;
                    float dd = anySmoke(inPrimId[nidx], centerId) ? 0.0f : inDepth[nidx] - centerDepth;
                    w *= fast::exp(-(dd * dd) * (1.0f / 0.0004f));
                    float3 nN = loadFloat3(inNormal, nidx);
                    float nNLen = length(nN);
                    if (centerNLen > 0.1f && nNLen > 0.1f)
                    {
                        float nd = max(dot(centerUnitN, nN / nNLen), 0.0f);
                        float nd2 = nd * nd;
                        w *= nd2 * nd2;
                    }
                    float3 dAlb = max(loadFloat3(inAlbedo, nidx), float3(0.0f)) - albedo;
                    w *= fast::exp(-dot(dAlb, dAlb) * (1.0f / 0.04f));

                    direct += max(loadFloat3(inDirect, nidx), float3(0.0f)) * w;
                    indirect += max(loadFloat3(inIndirect, nidx), float3(0.0f)) * w;
                    spec += max(loadFloat3(inSpecular, nidx), float3(0.0f)) * w;
                    wSum += w;
                }
            }
            float invW = 1.0f / max(wSum, 1e-5f);
            direct *= invW;
            indirect *= invW;
            spec *= invW;

            float lpeLum = luma(direct + indirect + spec);
            float beautyLum = luma(unpremult);
            if (lpeLum > 1e-4f && beautyLum > 1e-4f)
            {
                float energyScale = clamp(beautyLum / lpeLum, 0.5f, 1.8f);
                direct *= energyScale;
                indirect *= energyScale;
                spec *= energyScale;
            }

            float albedoLum = max(luma(albedo), 0.02f);
            float3 directIrrad = direct / max(albedo, float3(0.02f));
            float dirLum = luma(directIrrad);

            float3 steppedDirect = direct;
            if (u.lightSteps > 1)
            {
                float brushNoise = (fbm2(float2(gid) / max(u.brushSize * 2.2f, 3.0f), u.seed + 31) - 0.5f) * 0.28f;
                float compressed = dirLum / (1.0f + dirLum);
                float steps = float(u.lightSteps);
                float x = clamp(compressed * steps + brushNoise, 0.0f, steps);
                float band = floor(x);
                float f = fract(x);
                float smoothStep = band + smoothstep(0.28f, 0.72f, f);
                float qComp = clamp(smoothStep / steps, 0.0f, 0.98f);
                float qLum = qComp / max(1.0f - qComp, 0.02f);
                float ratio = dirLum > 1e-4f ? (qLum / dirLum) : 0.0f;
                steppedDirect = direct * clamp(ratio, 0.0f, 2.5f);
            }

            float lightTone = clamp(dirLum / (0.6f + dirLum), 0.0f, 1.0f);
            float3 shadowTint = mix(float3(1.0f), float3(0.74f, 0.84f, 1.24f), u.shadowCoolness * (1.0f - lightTone));
            float3 warmTint = mix(float3(1.0f), float3(1.10f, 1.03f, 0.91f), u.shadowCoolness * lightTone * 0.7f);

            float specLum = luma(spec);
            float dabNoise = fbm2(float2(gid) / max(u.brushSize * 1.4f, 2.0f), u.seed + 97);
            float specMask = smoothstep(0.18f, 0.52f, specLum + (dabNoise - 0.5f) * 0.25f);
            float3 paintedSpec = spec * mix(0.35f, 1.35f, specMask);

            float3 lpeSum = direct + indirect + spec;
            float3 residual = max(unpremult - lpeSum, float3(0.0f));

            float3 styledLin = (steppedDirect * warmTint + indirect * 1.15f * shadowTint) + paintedSpec + residual;
            float3 styledDisp = linearToDisplay(styledLin);
            float sl = luma(styledDisp);
            styledDisp = clamp(mix(float3(sl), styledDisp, 1.0f + 0.14f * (1.0f - albedoLum * 0.3f)), 0.0f, 1.0f);
            relitDisp = styledDisp;
        }
        else
        {
            relitDisp = baseDisp;
        }
    }

    outRelit[cidx] = half4(half3(relitDisp), half(alpha));
}

// Pass 1b: Build 2x2 structure tensor from relit luminance + camera-space normals.
kernel void paint_structure_tensor(
    device const half4* inRelit [[buffer(0)]],
    device const float* inNormal [[buffer(1)]],
    device half4* outTensor [[buffer(2)]],
    constant StyleUniforms& u [[buffer(3)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const int cx = int(gid.x);
    const int cy = int(gid.y);

    float3 gx = float3(0.0f), gy = float3(0.0f);
    float3 ngx = float3(0.0f), ngy = float3(0.0f);
    const float kx[9] = {-1.0f, 0.0f, 1.0f, -2.0f, 0.0f, 2.0f, -1.0f, 0.0f, 1.0f};
    const float ky[9] = {-1.0f, -2.0f, -1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 2.0f, 1.0f};

    int k = 0;
    for (int dy = -1; dy <= 1; ++dy)
    {
        for (int dx = -1; dx <= 1; ++dx, ++k)
        {
            uint nidx = idxOf(cx + dx, cy + dy, u.width, u.height);
            float3 c = float3(inRelit[nidx].rgb);
            float3 n = loadFloat3(inNormal, nidx);
            gx += c * kx[k];
            gy += c * ky[k];
            ngx += n * kx[k];
            ngy += n * ky[k];
        }
    }
    gx *= 0.25f;
    gy *= 0.25f;
    ngx *= 0.25f;
    ngy *= 0.25f;

    float E = dot(gx, gx) + 0.55f * dot(ngx, ngx);
    float F = dot(gx, gy) + 0.55f * dot(ngx, ngy);
    float G = dot(gy, gy) + 0.55f * dot(ngy, ngy);

    outTensor[gid.y * u.width + gid.x] = half4(half(E), half(F), half(G), half(0.0f));
}

// Pass 2: Smooth structure tensor (separable 2D Gaussian) for coherent painterly brush flow.
kernel void paint_tensor_blur(
    device const half4* inTensor [[buffer(0)]],
    device half4* outTensor [[buffer(1)]],
    constant StyleUniforms& u [[buffer(2)]],
    constant int& horizontal [[buffer(3)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const int cx = int(gid.x);
    const int cy = int(gid.y);
    const float wTab[5] = {1.0f, 0.9019f, 0.6615f, 0.3947f, 0.1915f};

    float4 sum = float4(inTensor[gid.y * u.width + gid.x]) * wTab[0];
    float sumW = wTab[0];
    for (int i = 1; i <= 4; ++i)
    {
        float w = wTab[i];
        int sx0 = horizontal != 0 ? cx - i : cx;
        int sy0 = horizontal != 0 ? cy : cy - i;
        int sx1 = horizontal != 0 ? cx + i : cx;
        int sy1 = horizontal != 0 ? cy : cy + i;
        sum += (float4(inTensor[idxOf(sx0, sy0, u.width, u.height)]) +
                float4(inTensor[idxOf(sx1, sy1, u.width, u.height)])) *
               w;
        sumW += 2.0f * w;
    }
    outTensor[gid.y * u.width + gid.x] = half4(sum / sumW);
}

// Pass 3: Register-lean 8-sector Generalized Anisotropic Kuwahara + canvas grain + fused line overlay.
kernel void paint_anisotropic_kuwahara(
    device const half4* inRelit [[buffer(0)]],
    device const half4* inTensor [[buffer(1)]],
    device const int* inPrimId [[buffer(2)]],
    device const float* inLines [[buffer(3)]],
    device float* outLinear [[buffer(4)]],
    constant StyleUniforms& u [[buffer(5)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const int cx = int(gid.x);
    const int cy = int(gid.y);
    const uint cidx = gid.y * u.width + gid.x;

    float4 center = float4(inRelit[cidx]);
    float alpha = clamp(center.w, 0.0f, 1.0f);
    if (alpha <= 1e-4f)
    {
        storeFloat4(outLinear, cidx, compositeLines(float4(0.0f), inLines, cidx, u.lineMix, u.hasLines));
        return;
    }

    float4 t = float4(inTensor[cidx]);
    float E = t.x, F = t.y, G = t.z;
    float disc = sqrt(max((E - G) * (E - G) + 4.0f * F * F, 0.0f));
    float lambda1 = 0.5f * (E + G + disc);
    float lambda2 = 0.5f * (E + G - disc);

    float2 v = float2(lambda1 - E, -F);
    float vLen = length(v);
    float phi = (vLen > 1e-6f) ? atan2(v.y, v.x) : 0.0f;
    float A = (lambda1 + lambda2 > 1e-6f) ? clamp((lambda1 - lambda2) / (lambda1 + lambda2), 0.0f, 1.0f) : 0.0f;

    const float radius = clamp(u.brushSize, 1.5f, 12.0f);
    float a = radius * clamp(1.0f + A, 0.5f, 2.0f);
    float b = radius * clamp(1.0f / (1.0f + A), 0.5f, 2.0f);
    float invA = 1.0f / a;
    float invB = 1.0f / b;

    float cosPhi = cos(phi);
    float sinPhi = sin(phi);

    int maxX = clamp(int(ceil(sqrt(a * a * cosPhi * cosPhi + b * b * sinPhi * sinPhi))), 1, 14);
    int maxY = clamp(int(ceil(sqrt(a * a * sinPhi * sinPhi + b * b * cosPhi * cosPhi))), 1, 14);
    // Adaptive stride keeps large brushes (brushSize > 6.5) 4x faster with virtually identical brushwork.
    const int step = (radius > 6.5f) ? 2 : 1;

    half4 m[8];
    half3 s[8];
    for (int k = 0; k < 8; ++k)
    {
        m[k] = half4(0.0h);
        s[k] = half3(0.0h);
    }

    const int centerId = inPrimId[cidx];
    const float zeta = 2.0f / radius;
    const float zeroCross = 0.58f;
    const float sinZeroCross = sin(zeroCross);
    const float eta = (zeta + cos(zeroCross)) / (sinZeroCross * sinZeroCross);

    for (int dy = -maxY; dy <= maxY; dy += step)
    {
        float fdy = float(dy);
        for (int dx = -maxX; dx <= maxX; dx += step)
        {
            float fdx = float(dx);
            float vx = (cosPhi * fdx + sinPhi * fdy) * invA;
            float vy = (-sinPhi * fdx + cosPhi * fdy) * invB;
            float r2 = vx * vx + vy * vy;
            if (r2 > 1.0f)
                continue;

            uint nidx = idxOf(cx + dx, cy + dy, u.width, u.height);
            half4 sample = inRelit[nidx];
            if (sample.w < 0.05h)
                continue;

            float objW = isApart(inPrimId[nidx], centerId) ? 0.05f : 1.0f;
            float gaussW = fast::exp(-3.128f * r2) * objW;

            float w[8];
            float vxx = zeta - eta * vx * vx;
            float vyy = zeta - eta * vy * vy;
            float z;
            z = max(0.0f, vy + vxx);   w[0] = z * z;
            z = max(0.0f, -vx + vyy);  w[2] = z * z;
            z = max(0.0f, -vy + vxx);  w[4] = z * z;
            z = max(0.0f, vx + vyy);   w[6] = z * z;

            float dxD = (vx - vy) * 0.70710678f;
            float dyD = (vx + vy) * 0.70710678f;
            float vxxD = zeta - eta * dxD * dxD;
            float vyyD = zeta - eta * dyD * dyD;
            z = max(0.0f, dyD + vxxD);  w[1] = z * z;
            z = max(0.0f, -dxD + vyyD); w[3] = z * z;
            z = max(0.0f, -dyD + vxxD); w[5] = z * z;
            z = max(0.0f, dxD + vyyD);  w[7] = z * z;

            float wSum = w[0] + w[1] + w[2] + w[3] + w[4] + w[5] + w[6] + w[7];
            if (wSum <= 1e-6f)
                continue;
            half invWSum = half(gaussW / wSum);

            half3 c = sample.rgb;
            half3 c2 = c * c;
            for (int k = 0; k < 8; ++k)
            {
                half wk = half(w[k]) * invWSum;
                m[k] += half4(c * wk, wk);
                s[k] += c2 * wk;
            }
        }
    }

    float4 outAcc = float4(0.0f);
    for (int k = 0; k < 8; ++k)
    {
        float mw = float(m[k].w);
        if (mw <= 1e-5f)
            continue;
        float3 mean = float3(m[k].rgb) / mw;
        float3 var = max(float3(s[k]) / mw - mean * mean, float3(0.0f));
        float sigma2 = max((var.x + var.y + var.z) * 1000.0f, 0.0f);
        // 0.5 * q = 4.0 -> exact fourth power without transcendental pow().
        float s2 = sigma2 * sigma2;
        float s4 = s2 * s2;
        float wk = 1.0f / (1.0f + s4);
        outAcc += float4(mean * wk, wk);
    }

    float3 painted = outAcc.w > 1e-6f ? (outAcc.rgb / outAcc.w) : center.rgb;

    float2 pFlow = float2(cosPhi * float(gid.x) + sinPhi * float(gid.y),
                          -sinPhi * float(gid.x) + cosPhi * float(gid.y));
    float bristle = valueNoise(float2(pFlow.x / max(u.paperScale * 5.0f, 4.0f),
                                      pFlow.y / max(u.paperScale * 0.7f, 0.7f)), u.seed + 409);
    float weaveX = sin(float(gid.x) * 3.14159f / max(u.paperScale * 0.9f, 1.0f));
    float weaveY = sin(float(gid.y) * 3.14159f / max(u.paperScale * 0.9f, 1.0f));
    float canvas = 0.5f + 0.25f * weaveX * weaveY;
    float relief = ((bristle - 0.5f) * 0.14f + (canvas - 0.5f) * 0.08f) * u.granulation;
    painted = clamp(painted * (1.0f + relief), 0.0f, 1.0f);

    float4 outLin = float4(displayToLinear(painted) * alpha, alpha);
    storeFloat4(outLinear, cidx, compositeLines(outLin, inLines, cidx, u.lineMix, u.hasLines));
}

// ============================================================================
// SHARED LPE FILTER HELPER (used by Cel, Ligne Claire, Comic, Woodblock)
// ============================================================================

struct FilteredLpes
{
    float3 albedo;
    float3 direct;
    float3 indirect;
    float3 spec;
    float3 unitN;
    bool hasN;
};

inline FilteredLpes sampleFilteredLpes(
    int cx, int cy, uint cidx, float3 unpremult,
    device const float* inAlbedo,
    device const float* inNormal,
    device const float* inDirect,
    device const float* inIndirect,
    device const float* inSpecular,
    device const float* inDepth,
    device const int* inPrimId,
    constant StyleUniforms& u)
{
    FilteredLpes out;
    out.albedo = max(loadFloat3(inAlbedo, cidx), float3(0.0f));
    float3 centerN = loadFloat3(inNormal, cidx);
    float centerNLen = length(centerN);
    out.hasN = centerNLen > 0.1f;
    out.unitN = out.hasN ? (centerN / centerNLen) : float3(0.0f, 0.0f, 1.0f);

    if (u.hasLpes == 0)
    {
        out.direct = unpremult;
        out.indirect = float3(0.0f);
        out.spec = float3(0.0f);
        return out;
    }

    float centerDepth = inDepth[cidx];
    int centerId = inPrimId[cidx];
    float3 direct = float3(0.0f);
    float3 indirect = float3(0.0f);
    float3 spec = float3(0.0f);
    float wSum = 0.0f;

    for (int dy = -1; dy <= 1; ++dy)
    {
        for (int dx = -1; dx <= 1; ++dx)
        {
            uint nidx = idxOf(cx + dx, cy + dy, u.width, u.height);
            float w = (dx == 0 && dy == 0) ? 1.0f : ((dx == 0 || dy == 0) ? 0.65f : 0.45f);
            if (isApart(inPrimId[nidx], centerId))
                w *= 0.02f;
            float dd = anySmoke(inPrimId[nidx], centerId) ? 0.0f : inDepth[nidx] - centerDepth;
            w *= fast::exp(-(dd * dd) * (1.0f / 0.0004f));
            float3 nN = loadFloat3(inNormal, nidx);
            float nNLen = length(nN);
            if (out.hasN && nNLen > 0.1f)
            {
                float nd = max(dot(out.unitN, nN / nNLen), 0.0f);
                float nd2 = nd * nd;
                w *= nd2 * nd2;
            }
            float3 dAlb = max(loadFloat3(inAlbedo, nidx), float3(0.0f)) - out.albedo;
            w *= fast::exp(-dot(dAlb, dAlb) * (1.0f / 0.04f));

            direct += max(loadFloat3(inDirect, nidx), float3(0.0f)) * w;
            indirect += max(loadFloat3(inIndirect, nidx), float3(0.0f)) * w;
            spec += max(loadFloat3(inSpecular, nidx), float3(0.0f)) * w;
            wSum += w;
        }
    }
    float invW = 1.0f / max(wSum, 1e-5f);
    direct *= invW;
    indirect *= invW;
    spec *= invW;

    float lpeLum = luma(direct + indirect + spec);
    float beautyLum = luma(unpremult);
    if (lpeLum > 1e-4f && beautyLum > 1e-4f)
    {
        float energyScale = clamp(beautyLum / lpeLum, 0.5f, 1.8f);
        direct *= energyScale;
        indirect *= energyScale;
        spec *= energyScale;
    }

    out.direct = direct;
    out.indirect = indirect;
    out.spec = spec;
    return out;
}

inline float gbufferEdge(
    int cx, int cy, uint cidx, float centerDepth, float3 centerN, bool hasCenterN, int centerId,
    device const float* inDepth, device const float* inNormal, device const int* inPrimId,
    uint width, uint height)
{
    const int2 offsets[4] = {int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1)};
    float edgeMax = 0.0f;
    for (int i = 0; i < 4; ++i)
    {
        uint nidx = idxOf(cx + offsets[i].x, cy + offsets[i].y, width, height);
        float idDiff = isApart(inPrimId[nidx], centerId) ? 1.0f : 0.0f;
        const bool smoke = anySmoke(inPrimId[nidx], centerId);
        float depthDiff = smoke ? 0.0f : clamp(abs(inDepth[nidx] - centerDepth) * 45.0f, 0.0f, 1.0f);
        float3 nN = loadFloat3(inNormal, nidx);
        float nLen = length(nN);
        float normDiff = (!smoke && hasCenterN && nLen > 0.1f)
                             ? clamp((1.0f - dot(centerN, nN / nLen)) * 1.8f, 0.0f, 1.0f)
                             : 0.0f;
        edgeMax = max(edgeMax, max(idDiff, max(depthDiff, normDiff)));
    }
    return edgeMax;
}

// ============================================================================
// 3. COMIC / HALFTONE (Spider-Verse inspired)
// ============================================================================

kernel void comic_halftone(
    device const half4* inRelit [[buffer(0)]],
    device const half4* inTensor [[buffer(1)]],
    device const float* inColor [[buffer(2)]],
    device const float* inAlbedo [[buffer(3)]],
    device const float* inNormal [[buffer(4)]],
    device const float* inDirect [[buffer(5)]],
    device const float* inIndirect [[buffer(6)]],
    device const float* inSpecular [[buffer(7)]],
    device const float* inDepth [[buffer(8)]],
    device const int* inPrimId [[buffer(9)]],
    device const float* inLines [[buffer(10)]],
    device float* outLinear [[buffer(11)]],
    constant StyleUniforms& u [[buffer(12)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const int cx = int(gid.x);
    const int cy = int(gid.y);
    const uint cidx = gid.y * u.width + gid.x;

    float4 beauty = loadFloat4(inColor, cidx);
    float alpha = clamp(beauty.w, 0.0f, 1.0f);
    if (alpha <= 1e-4f)
    {
        storeFloat4(outLinear, cidx, compositeLines(float4(0.0f), inLines, cidx, u.lineMix, u.hasLines));
        return;
    }

    float3 unpremult = beauty.rgb / alpha;
    FilteredLpes lpe = sampleFilteredLpes(cx, cy, cidx, unpremult, inAlbedo, inNormal, inDirect, inIndirect,
                                          inSpecular, inDepth, inPrimId, u);
    float centerDepth = inDepth[cidx];
    int centerId = inPrimId[cidx];

    // Subtle CMYK print misregistration along edges/background (scaled by wetness).
    float shift = u.wetness * (centerId == kVolumeId ? 4.0f : clamp(1.0f + centerDepth * 3.0f, 1.0f, 4.0f));
    int sx = int(round(shift));
    float3 relitC = float3(inRelit[cidx].rgb);
    float rShift = float(inRelit[idxOf(cx + sx, cy, u.width, u.height)].r);
    float bShift = float(inRelit[idxOf(cx - sx, cy + (sx / 2), u.width, u.height)].b);
    float3 col = float3(mix(relitC.r, rShift, 0.65f * u.wetness), relitC.g,
                        mix(relitC.b, bShift, 0.65f * u.wetness));

    // Vibrant graphic comic posterization.
    float lum = luma(col);
    col = clamp(mix(float3(lum), col, 1.28f), 0.0f, 1.0f);
    float steps = float(clamp(u.lightSteps, 2, 10));
    float qLum = floor(lum * steps + 0.5f) / steps;
    col = clamp(col * (lum > 1e-4f ? mix(1.0f, qLum / lum, 0.55f) : 1.0f), 0.0f, 1.0f);

    // Direct irradiance drives Ben-Day dots (midtones/highlights) vs cross-hatching (shadows).
    // For sky dome / smoke / emissives (primId < 0 or zero albedo), fall back to display luminance so bright skies
    // get Ben-Day dots rather than shadow cross-hatching.
    float albLum = luma(lpe.albedo);
    float lightVal;
    if (objectOf(centerId) >= 0 && albLum > 0.02f && u.hasLpes != 0)
    {
        float3 dirIrrad = lpe.direct / max(lpe.albedo, float3(0.04f));
        lightVal = clamp(luma(dirIrrad) / (0.65f + luma(dirIrrad)), 0.0f, 1.0f);
    }
    else
    {
        lightVal = clamp(lum, 0.0f, 1.0f);
    }

    // 45-degree Ben-Day halftone dots in bright/midtone regions.
    float dotScale = max(u.paperScale * 1.4f, 3.0f);
    float2 p = float2(gid);
    float2 pRot = float2(p.x * 0.7071f - p.y * 0.7071f, p.x * 0.7071f + p.y * 0.7071f) / dotScale;
    float2 cell = fract(pRot) - 0.5f;
    float dist = length(cell);
    float dotRadius = smoothstep(0.35f, 0.95f, lightVal) * 0.42f;
    float benDay = 1.0f - smoothstep(dotRadius - 0.06f, dotRadius + 0.06f, dist);
    float3 dotCol = mix(col * 1.22f + float3(0.10f, 0.08f, 0.02f), float3(1.0f, 0.97f, 0.88f), 0.30f);
    col = mix(col, clamp(dotCol, 0.0f, 1.0f), benDay * (0.24f + 0.36f * u.granulation));

    // Tangent-aligned ink hatching in shadows (using structure tensor, stabilized to 45 deg on flat areas).
    float4 t = float4(inTensor[cidx]);
    float disc = sqrt(max((t.x - t.z) * (t.x - t.z) + 4.0f * t.y * t.y, 0.0f));
    float lambda1 = 0.5f * (t.x + t.z + disc);
    float lambda2 = 0.5f * (t.x + t.z - disc);
    float aniso = (lambda1 + lambda2 > 1e-5f) ? clamp((lambda1 - lambda2) / (lambda1 + lambda2), 0.0f, 1.0f) : 0.0f;
    float2 tv = float2(lambda1 - t.x, -t.y);
    float rawPhi = (length(tv) > 1e-6f) ? atan2(tv.y, tv.x) : 0.7854f;
    float phi = mix(0.7854f, rawPhi, smoothstep(0.25f, 0.75f, aniso));
    float cPhi = cos(phi), sPhi = sin(phi);
    float uFlow = (-sPhi * p.x + cPhi * p.y) / max(u.paperScale * 1.15f, 2.5f);
    float hatchLine = 1.0f - smoothstep(0.12f, 0.28f, abs(fract(uFlow) - 0.5f));
    float shadowMask = (objectOf(centerId) >= 0) ? smoothstep(0.42f, 0.08f, lightVal) : 0.0f;
    float3 inkColor = mix(float3(0.05f, 0.05f, 0.08f), float3(0.05f, 0.06f, 0.18f), u.shadowCoolness);
    col = mix(col, inkColor, hatchLine * shadowMask * (0.45f + 0.45f * u.granulation));

    // Crisp graphic specular highlight pop.
    float specPop = smoothstep(0.32f, 0.42f, luma(lpe.spec));
    col = mix(col, float3(1.0f, 0.99f, 0.95f), specPop * 0.85f);

    // Bold comic ink rim along object/depth/normal edges.
    float edge = gbufferEdge(cx, cy, cidx, centerDepth, lpe.unitN, lpe.hasN, centerId, inDepth, inNormal, inPrimId,
                             u.width, u.height);
    col = mix(col, inkColor, smoothstep(0.35f, 0.75f, edge) * u.edgeDarkening * 0.85f);

    float4 outLin = float4(displayToLinear(col) * alpha, alpha);
    storeFloat4(outLinear, cidx, compositeLines(outLin, inLines, cidx, u.lineMix, u.hasLines));
}

// ============================================================================
// 4. CEL / ANIME / GHIBLI
// ============================================================================

kernel void cel_shade(
    device const float* inColor [[buffer(0)]],
    device const float* inAlbedo [[buffer(1)]],
    device const float* inNormal [[buffer(2)]],
    device const float* inDirect [[buffer(3)]],
    device const float* inIndirect [[buffer(4)]],
    device const float* inSpecular [[buffer(5)]],
    device const float* inDepth [[buffer(6)]],
    device const int* inPrimId [[buffer(7)]],
    device const float* inLines [[buffer(8)]],
    device float* outLinear [[buffer(9)]],
    constant StyleUniforms& u [[buffer(10)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const int cx = int(gid.x);
    const int cy = int(gid.y);
    const uint cidx = gid.y * u.width + gid.x;

    float4 beauty = loadFloat4(inColor, cidx);
    float alpha = clamp(beauty.w, 0.0f, 1.0f);
    if (alpha <= 1e-4f)
    {
        storeFloat4(outLinear, cidx, compositeLines(float4(0.0f), inLines, cidx, u.lineMix, u.hasLines));
        return;
    }

    float3 unpremult = beauty.rgb / alpha;
    FilteredLpes lpe = sampleFilteredLpes(cx, cy, cidx, unpremult, inAlbedo, inNormal, inDirect, inIndirect,
                                          inSpecular, inDepth, inPrimId, u);

    float3 directIrrad = lpe.direct / max(lpe.albedo, float3(0.03f));
    float dirLum = luma(directIrrad);
    float steps = float(clamp(u.lightSteps, 2, 8));
    float comp = dirLum / (0.85f + dirLum);
    float x = clamp(comp * steps, 0.0f, steps);
    float band = floor(x);
    float f = fract(x);
    // Razor-crisp anime cel transition with narrow saturated subsurface terminator glow.
    float stepped = band + smoothstep(0.46f, 0.54f, f);
    float terminator = exp(-((f - 0.5f) * (f - 0.5f)) / 0.015f) * (band < 1.5f ? 1.0f : 0.35f);
    float qComp = clamp(stepped / steps, 0.0f, 0.96f);
    float qLum = (qComp * 0.85f) / max(1.0f - qComp, 0.04f);
    float ratio = dirLum > 1e-4f ? clamp(qLum / dirLum, 0.0f, 2.2f) : 0.0f;

    float3 steppedDirect = lpe.direct * ratio;
    float lightTone = clamp(qComp, 0.0f, 1.0f);
    float3 shadowTint = mix(float3(1.0f), float3(0.76f, 0.84f, 1.26f), u.shadowCoolness * (1.0f - lightTone));
    float3 warmGlow = float3(1.18f, 0.88f, 0.72f);

    // Clipped graphic anime specular + Fresnel rim light.
    float specClip = smoothstep(0.22f, 0.28f, luma(lpe.spec));
    float3 celSpec = lpe.spec * mix(0.15f, 1.55f, specClip);

    float fresnel = lpe.hasN ? fast::powr(clamp(1.0f - abs(lpe.unitN.z), 0.0f, 1.0f), 3.0f) : 0.0f;
    float rim = smoothstep(0.42f, 0.54f, fresnel) * smoothstep(0.15f, 0.55f, lightTone);
    float3 rimCol = (lpe.albedo + float3(0.35f)) * rim * 0.55f;

    // Preserve emissive/glass residual energy + subtle highlight bloom (wetness).
    float3 residual = max(unpremult - (lpe.direct + lpe.indirect + lpe.spec), float3(0.0f));
    float3 styledLin = steppedDirect * mix(float3(1.0f), warmGlow, terminator * 0.35f) +
                       lpe.indirect * 1.20f * shadowTint + celSpec + rimCol + residual;

    if (u.wetness > 0.01f)
    {
        // Lightweight 4-tap highlight bloom on bright/emissive regions.
        int br = clamp(int(round(u.brushSize)), 2, 8);
        float3 bloom = float3(0.0f);
        const int2 boff[4] = {int2(-br, 0), int2(br, 0), int2(0, -br), int2(0, br)};
        for (int i = 0; i < 4; ++i)
        {
            float3 nc = loadFloat4(inColor, idxOf(cx + boff[i].x, cy + boff[i].y, u.width, u.height)).rgb;
            bloom += max(nc - float3(0.9f), float3(0.0f));
        }
        styledLin += bloom * (0.15f * u.wetness);
    }

    float3 col = linearToDisplay(styledLin);
    float sl = luma(col);
    col = clamp(mix(float3(sl), col, 1.15f), 0.0f, 1.0f);

    // Subtle Ghibli cel paper grain.
    if (u.granulation > 0.01f)
    {
        float g = valueNoise(float2(gid) / max(u.paperScale, 1.0f), u.seed + 19);
        col = clamp(col * (1.0f + (g - 0.5f) * 0.08f * u.granulation), 0.0f, 1.0f);
    }

    // Crisp subtle ink edge accent.
    float edge = gbufferEdge(cx, cy, cidx, inDepth[cidx], lpe.unitN, lpe.hasN, inPrimId[cidx], inDepth, inNormal,
                             inPrimId, u.width, u.height);
    col = mix(col, col * 0.25f, smoothstep(0.45f, 0.85f, edge) * u.edgeDarkening * 0.65f);

    float4 outLin = float4(displayToLinear(col) * alpha, alpha);
    storeFloat4(outLinear, cidx, compositeLines(outLin, inLines, cidx, u.lineMix, u.hasLines));
}

// ============================================================================
// 5. LIGNE CLAIRE (Moebius / Herge)
// ============================================================================

kernel void ligne_claire(
    device const float* inColor [[buffer(0)]],
    device const float* inAlbedo [[buffer(1)]],
    device const float* inNormal [[buffer(2)]],
    device const float* inDirect [[buffer(3)]],
    device const float* inIndirect [[buffer(4)]],
    device const float* inSpecular [[buffer(5)]],
    device const float* inDepth [[buffer(6)]],
    device const int* inPrimId [[buffer(7)]],
    device const float* inLines [[buffer(8)]],
    device float* outLinear [[buffer(9)]],
    constant StyleUniforms& u [[buffer(10)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const int cx = int(gid.x);
    const int cy = int(gid.y);
    const uint cidx = gid.y * u.width + gid.x;

    float4 beauty = loadFloat4(inColor, cidx);
    float alpha = clamp(beauty.w, 0.0f, 1.0f);
    if (alpha <= 1e-4f)
    {
        storeFloat4(outLinear, cidx, compositeLines(float4(0.0f), inLines, cidx, u.lineMix, u.hasLines));
        return;
    }

    float3 unpremult = beauty.rgb / alpha;
    FilteredLpes lpe = sampleFilteredLpes(cx, cy, cidx, unpremult, inAlbedo, inNormal, inDirect, inIndirect,
                                          inSpecular, inDepth, inPrimId, u);

    // Pure flat albedo base for diffuse surfaces; fallback to clean flat beauty for glass/emissives.
    float albLum = luma(lpe.albedo);
    const bool smoke = inPrimId[cidx] == kVolumeId;
    float3 baseFlat = (albLum > 0.02f && !smoke) ? lpe.albedo : clamp(acesFilmic(unpremult), 0.0f, 1.0f);
    float3 flatDisp = fast::powr(clamp(baseFlat, 0.0f, 1.0f), float3(1.0f / 2.2f));
    // Gentle pastel European-comic clarity.
    float fl = luma(flatDisp);
    flatDisp = clamp(mix(float3(fl), flatDisp, 1.08f), 0.0f, 1.0f);

    // Crisp binary / 2-tone cast-shadow mask from direct illumination.
    float3 dirIrrad = lpe.direct / max(lpe.albedo, float3(0.04f));
    float dirLum = luma(dirIrrad);
    float inShadow = smoke ? 0.0f : 1.0f - smoothstep(0.22f, 0.30f, dirLum);
    float3 shadowTint = mix(float3(0.76f, 0.78f, 0.84f), float3(0.62f, 0.69f, 0.90f), u.shadowCoolness);
    float3 col = flatDisp * mix(float3(1.0f), shadowTint, inShadow * 0.72f);

    // Optional clean secondary highlight band on strong specular.
    float specBand = smoothstep(0.35f, 0.42f, luma(lpe.spec));
    col = mix(col, min(col * 1.25f + 0.12f, float3(1.0f)), specBand * 0.55f);

    // Preserve bright emissive energy cleanly.
    // Without LPEs all of it is: flames alone, or the sky.
    float3 residual = u.hasLpes != 0 ? max(unpremult - (lpe.direct + lpe.indirect + lpe.spec), float3(0.0f)) : unpremult;
    if (luma(residual) > 0.35f)
        col = mix(col, linearToDisplay(unpremult), 0.75f);

    // Very subtle matte comic paper finish.
    if (u.granulation > 0.01f)
    {
        float pGrain = valueNoise(float2(gid) / max(u.paperScale * 1.5f, 1.5f), u.seed + 71);
        col = clamp(col * (0.985f + 0.03f * pGrain * u.granulation), 0.0f, 1.0f);
    }

    // Crisp uniform technical ink edge reinforcement.
    float edge = gbufferEdge(cx, cy, cidx, inDepth[cidx], lpe.unitN, lpe.hasN, inPrimId[cidx], inDepth, inNormal,
                             inPrimId, u.width, u.height);
    col = mix(col, float3(0.08f, 0.07f, 0.09f), smoothstep(0.40f, 0.75f, edge) * u.edgeDarkening * 0.70f);

    float4 outLin = float4(displayToLinear(col) * alpha, alpha);
    storeFloat4(outLinear, cidx, compositeLines(outLin, inLines, cidx, u.lineMix, u.hasLines));
}

// ============================================================================
// 6. GOUACHE / POSTER (matte opaque brushwork, dry-chalk edges)
// ============================================================================

kernel void gouache_finish(
    device const half4* inRelit [[buffer(0)]],
    device const half4* inTensor [[buffer(1)]],
    device const int* inPrimId [[buffer(2)]],
    device const float* inLines [[buffer(3)]],
    device float* outLinear [[buffer(4)]],
    constant StyleUniforms& u [[buffer(5)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const int cx = int(gid.x);
    const int cy = int(gid.y);
    const uint cidx = gid.y * u.width + gid.x;

    float4 center = float4(inRelit[cidx]);
    float alpha = clamp(center.w, 0.0f, 1.0f);
    if (alpha <= 1e-4f)
    {
        storeFloat4(outLinear, cidx, compositeLines(float4(0.0f), inLines, cidx, u.lineMix, u.hasLines));
        return;
    }

    // Tight primId-locked 4-sector matte gouache brush patch (fast & opaque!).
    float4 t = float4(inTensor[cidx]);
    float disc = sqrt(max((t.x - t.z) * (t.x - t.z) + 4.0f * t.y * t.y, 0.0f));
    float lambda1 = 0.5f * (t.x + t.z + disc);
    float2 tv = float2(lambda1 - t.x, -t.y);
    float phi = (length(tv) > 1e-6f) ? atan2(tv.y, tv.x) : 0.0f;
    float cPhi = cos(phi), sPhi = sin(phi);

    int r = clamp(int(round(u.brushSize * 0.85f)), 2, 8);
    int step = (r > 5) ? 2 : 1;
    int centerId = inPrimId[cidx];

    float4 m[4] = {float4(0.0f), float4(0.0f), float4(0.0f), float4(0.0f)};
    float3 s[4] = {float3(0.0f), float3(0.0f), float3(0.0f), float3(0.0f)};

    for (int dy = -r; dy <= r; dy += step)
    {
        for (int dx = -r; dx <= r; dx += step)
        {
            if (dx * dx + dy * dy > r * r)
                continue;
            uint nidx = idxOf(cx + dx, cy + dy, u.width, u.height);
            if (isApart(inPrimId[nidx], centerId))
                continue;
            half4 nb = inRelit[nidx];
            if (nb.w < 0.05h)
                continue;

            float rx = cPhi * float(dx) + sPhi * float(dy);
            float ry = -sPhi * float(dx) + cPhi * float(dy);
            int q = (rx >= 0.0f ? 0 : 1) + (ry >= 0.0f ? 0 : 2);
            float3 c = float3(nb.rgb);
            m[q] += float4(c, 1.0f);
            s[q] += c * c;
        }
    }

    float3 col = center.rgb;
    float bestVar = 1e9f;
    for (int q = 0; q < 4; ++q)
    {
        if (m[q].w < 0.5f)
            continue;
        float3 mean = m[q].rgb / m[q].w;
        float3 var = max(s[q] / m[q].w - mean * mean, float3(0.0f));
        float v = var.x + var.y + var.z;
        if (v < bestVar)
        {
            bestVar = v;
            col = mean;
        }
    }

    // Matte gouache lift: soft compressed blacks & chalky midtones (no harsh glossy blacks).
    col = mix(col, float3(0.11f, 0.10f, 0.13f), smoothstep(0.18f, 0.0f, luma(col)) * 0.45f);
    // Mid-century poster tonal flattening.
    float steps = float(clamp(u.lightSteps + 2, 3, 12));
    float l = luma(col);
    float ql = floor(l * steps + 0.5f) / steps;
    col = clamp(col * (l > 1e-4f ? mix(1.0f, ql / l, 0.35f) : 1.0f), 0.0f, 1.0f);

    // Chalky dry-brush gouache texture along stroke direction + paper tooth.
    float2 pFlow = float2(cPhi * float(gid.x) + sPhi * float(gid.y),
                          -sPhi * float(gid.x) + cPhi * float(gid.y));
    float dryBrush = valueNoise(float2(pFlow.x / max(u.paperScale * 4.0f, 4.0f),
                                       pFlow.y / max(u.paperScale * 0.8f, 0.8f)), u.seed + 251);
    float tooth = paperHeight(float2(gid), u.paperScale, u.seed + 13);
    col = clamp(col * (1.0f + ((dryBrush - 0.5f) * 0.12f + (tooth - 0.5f) * 0.10f) * u.granulation), 0.0f, 1.0f);
    // Slight warm matte chalk lift on paper peaks.
    col = mix(col, float3(0.95f, 0.92f, 0.86f), smoothstep(0.75f, 0.98f, tooth) * u.granulation * 0.22f);

    // Subtle gouache silhouette edge crispness.
    bool border = isApart(inPrimId[idxOf(cx + 1, cy, u.width, u.height)], centerId) ||
                  isApart(inPrimId[idxOf(cx - 1, cy, u.width, u.height)], centerId) ||
                  isApart(inPrimId[idxOf(cx, cy + 1, u.width, u.height)], centerId) ||
                  isApart(inPrimId[idxOf(cx, cy - 1, u.width, u.height)], centerId);
    if (border)
        col = mix(col, col * 0.65f, u.edgeDarkening * 0.7f);

    float4 outLin = float4(displayToLinear(col) * alpha, alpha);
    storeFloat4(outLinear, cidx, compositeLines(outLin, inLines, cidx, u.lineMix, u.hasLines));
}

// ============================================================================
// 7. IMPASTO OIL PAINTING (3D brush-ridge relief + raking light)
// ============================================================================

inline float impastoHeight(float2 gid, float cPhi, float sPhi, float paperScale, int seed)
{
    float2 pFlow = float2(cPhi * gid.x + sPhi * gid.y, -sPhi * gid.x + cPhi * gid.y);
    float bristle = valueNoise(float2(pFlow.x / max(paperScale * 8.5f, 8.0f),
                                      pFlow.y / max(paperScale * 2.2f, 2.2f)), seed + 409);
    float ridge = fbm2(float2(pFlow.x / max(paperScale * 5.0f, 5.0f),
                              pFlow.y / max(paperScale * 2.8f, 2.8f)), seed + 521);
    return bristle * 0.55f + ridge * 0.45f;
}

kernel void oil_impasto_kuwahara(
    device const half4* inRelit [[buffer(0)]],
    device const half4* inTensor [[buffer(1)]],
    device const int* inPrimId [[buffer(2)]],
    device const float* inLines [[buffer(3)]],
    device float* outLinear [[buffer(4)]],
    constant StyleUniforms& u [[buffer(5)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const int cx = int(gid.x);
    const int cy = int(gid.y);
    const uint cidx = gid.y * u.width + gid.x;

    float4 center = float4(inRelit[cidx]);
    float alpha = clamp(center.w, 0.0f, 1.0f);
    if (alpha <= 1e-4f)
    {
        storeFloat4(outLinear, cidx, compositeLines(float4(0.0f), inLines, cidx, u.lineMix, u.hasLines));
        return;
    }

    float4 t = float4(inTensor[cidx]);
    float E = t.x, F = t.y, G = t.z;
    float disc = sqrt(max((E - G) * (E - G) + 4.0f * F * F, 0.0f));
    float lambda1 = 0.5f * (E + G + disc);
    float lambda2 = 0.5f * (E + G - disc);

    float2 v = float2(lambda1 - E, -F);
    float phi = (length(v) > 1e-6f) ? atan2(v.y, v.x) : 0.0f;
    float A = (lambda1 + lambda2 > 1e-6f) ? clamp((lambda1 - lambda2) / (lambda1 + lambda2), 0.0f, 1.0f) : 0.0f;

    const float radius = clamp(u.brushSize * 1.15f, 2.0f, 12.0f);
    float a = radius * clamp(1.0f + A * 1.15f, 0.5f, 2.2f);
    float b = radius * clamp(1.0f / (1.0f + A * 1.15f), 0.45f, 2.0f);
    float invA = 1.0f / a;
    float invB = 1.0f / b;
    float cosPhi = cos(phi), sinPhi = sin(phi);

    int maxX = clamp(int(ceil(sqrt(a * a * cosPhi * cosPhi + b * b * sinPhi * sinPhi))), 1, 14);
    int maxY = clamp(int(ceil(sqrt(a * a * sinPhi * sinPhi + b * b * cosPhi * cosPhi))), 1, 14);
    const int step = (radius > 6.0f) ? 2 : 1;

    half4 m[8];
    half3 s[8];
    for (int k = 0; k < 8; ++k)
    {
        m[k] = half4(0.0h);
        s[k] = half3(0.0h);
    }

    const int centerId = inPrimId[cidx];
    const float zeta = 2.0f / radius;
    const float eta = (zeta + cos(0.58f)) / (sin(0.58f) * sin(0.58f));

    for (int dy = -maxY; dy <= maxY; dy += step)
    {
        float fdy = float(dy);
        for (int dx = -maxX; dx <= maxX; dx += step)
        {
            float fdx = float(dx);
            float vx = (cosPhi * fdx + sinPhi * fdy) * invA;
            float vy = (-sinPhi * fdx + cosPhi * fdy) * invB;
            float r2 = vx * vx + vy * vy;
            if (r2 > 1.0f)
                continue;

            uint nidx = idxOf(cx + dx, cy + dy, u.width, u.height);
            half4 sample = inRelit[nidx];
            if (sample.w < 0.05h)
                continue;

            float objW = isApart(inPrimId[nidx], centerId) ? 0.02f : 1.0f;
            float gaussW = fast::exp(-3.128f * r2) * objW;

            float w[8];
            float vxx = zeta - eta * vx * vx;
            float vyy = zeta - eta * vy * vy;
            float z;
            z = max(0.0f, vy + vxx);   w[0] = z * z;
            z = max(0.0f, -vx + vyy);  w[2] = z * z;
            z = max(0.0f, -vy + vxx);  w[4] = z * z;
            z = max(0.0f, vx + vyy);   w[6] = z * z;

            float dxD = (vx - vy) * 0.70710678f;
            float dyD = (vx + vy) * 0.70710678f;
            float vxxD = zeta - eta * dxD * dxD;
            float vyyD = zeta - eta * dyD * dyD;
            z = max(0.0f, dyD + vxxD);  w[1] = z * z;
            z = max(0.0f, -dxD + vyyD); w[3] = z * z;
            z = max(0.0f, -dyD + vxxD); w[5] = z * z;
            z = max(0.0f, dxD + vyyD);  w[7] = z * z;

            float wSum = w[0] + w[1] + w[2] + w[3] + w[4] + w[5] + w[6] + w[7];
            if (wSum <= 1e-6f)
                continue;
            half invWSum = half(gaussW / wSum);

            half3 c = sample.rgb;
            half3 c2 = c * c;
            for (int k = 0; k < 8; ++k)
            {
                half wk = half(w[k]) * invWSum;
                m[k] += half4(c * wk, wk);
                s[k] += c2 * wk;
            }
        }
    }

    float4 outAcc = float4(0.0f);
    for (int k = 0; k < 8; ++k)
    {
        float mw = float(m[k].w);
        if (mw <= 1e-5f)
            continue;
        float3 mean = float3(m[k].rgb) / mw;
        float3 var = max(float3(s[k]) / mw - mean * mean, float3(0.0f));
        float sigma2 = max((var.x + var.y + var.z) * 1400.0f, 0.0f);
        float s2 = sigma2 * sigma2;
        float wk = 1.0f / (1.0f + s2 * s2);
        outAcc += float4(mean * wk, wk);
    }

    float3 painted = outAcc.w > 1e-6f ? (outAcc.rgb / outAcc.w) : center.rgb;
    // Rich saturated oil glaze.
    float pl = luma(painted);
    painted = clamp(mix(float3(pl), painted, 1.18f), 0.0f, 1.0f);

    // 3D impasto brush-ridge relief lit by a smooth raking top-left key light!
    float2 p = float2(gid);
    float h0 = impastoHeight(p, cosPhi, sinPhi, u.paperScale, u.seed);
    float hx = impastoHeight(p + float2(1.5f, 0.0f), cosPhi, sinPhi, u.paperScale, u.seed);
    float hy = impastoHeight(p + float2(0.0f, 1.5f), cosPhi, sinPhi, u.paperScale, u.seed);
    float reliefAmp = (0.30f + 0.85f * u.granulation) * (0.45f + 0.65f * u.wetness) * (objectOf(centerId) >= 0 ? 1.0f : 0.45f);
    float3 ridgeN = normalize(float3((h0 - hx) * 2.2f * reliefAmp, (h0 - hy) * 2.2f * reliefAmp, 1.0f));
    float3 lightDir = normalize(float3(-0.55f, 0.65f, 0.52f));
    float3 halfVec = normalize(lightDir + float3(0.0f, 0.0f, 1.0f));

    float diffRelief = clamp(0.65f + 0.55f * dot(ridgeN, lightDir), 0.78f, 1.22f);
    float specRelief = fast::powr(max(dot(ridgeN, halfVec), 0.0f), 14.0f) * (0.06f + 0.16f * u.wetness) *
                       (objectOf(centerId) >= 0 ? 1.0f : 0.25f);

    painted = clamp(painted * diffRelief + float3(1.0f, 0.97f, 0.90f) * specRelief, 0.0f, 1.0f);

    // Palette-knife contrast ridge along object boundaries.
    bool border = isApart(inPrimId[idxOf(cx + 1, cy, u.width, u.height)], centerId) ||
                  isApart(inPrimId[idxOf(cx, cy + 1, u.width, u.height)], centerId);
    if (border)
        painted = clamp(painted * (1.0f - 0.28f * u.edgeDarkening), 0.0f, 1.0f);

    float4 outLin = float4(displayToLinear(painted) * alpha, alpha);
    storeFloat4(outLinear, cidx, compositeLines(outLin, inLines, cidx, u.lineMix, u.hasLines));
}

// ============================================================================
// 8. SUMI-E / EAST ASIAN INK WASH
// ============================================================================

kernel void sumie_finish(
    device const half4* inBleed [[buffer(0)]],
    device const half4* inGuide [[buffer(1)]],
    device const int* inPrimId [[buffer(2)]],
    device const float* inLines [[buffer(3)]],
    device float* outLinear [[buffer(4)]],
    constant StyleUniforms& u [[buffer(5)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const int cx = int(gid.x);
    const int cy = int(gid.y);
    const uint cidx = gid.y * u.width + gid.x;

    float4 bleed = float4(inBleed[cidx]);
    float alpha = clamp(bleed.w, 0.0f, 1.0f);
    if (alpha <= 1e-4f)
    {
        storeFloat4(outLinear, cidx, compositeLines(float4(0.0f), inLines, cidx, u.lineMix, u.hasLines));
        return;
    }

    float3 col = bleed.rgb;
    float lum = luma(col);

    // Five-tone sumi ink dilution curve (deep charcoal to luminous rice paper).
    float steps = float(clamp(u.lightSteps + 1, 3, 9));
    float inkTone = smoothstep(0.04f, 0.94f, lum);
    float band = floor(inkTone * steps);
    float frac = fract(inkTone * steps);
    float sumiVal = clamp((band + smoothstep(0.25f, 0.75f, frac)) / steps, 0.0f, 1.0f);

    const float3 sumiBlack = float3(0.07f, 0.075f, 0.085f);
    const float3 ricePaper = float3(0.95f, 0.93f, 0.87f);
    float3 inkCol = mix(sumiBlack, ricePaper, fast::powr(sumiVal, 0.82f));

    // Optional whisper of mineral accent (vermilion / indigo) controlled by shadowCoolness.
    float sat = max(max(col.r, col.g), col.b) - min(min(col.r, col.g), col.b);
    float accentAmt = smoothstep(0.28f, 0.75f, sat) * u.shadowCoolness * 0.42f;
    inkCol = mix(inkCol, mix(inkCol, col, 0.65f), accentAmt);

    // Wet ink pooling along silhouettes & creases.
    float4 cGuide = float4(inGuide[cidx]);
    float3 centerN = cGuide.xyz;
    bool hasCenterN = dot(centerN, centerN) > 0.01f;
    float centerDepth = cGuide.w;
    int centerId = inPrimId[cidx];

    float edgeMax = 0.0f;
    const int2 offsets[4] = {int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1)};
    for (int i = 0; i < 4; ++i)
    {
        uint nidx = idxOf(cx + offsets[i].x, cy + offsets[i].y, u.width, u.height);
        float4 nGuide = float4(inGuide[nidx]);
        float idDiff = isApart(inPrimId[nidx], centerId) ? 1.0f : 0.0f;
        const bool smoke = anySmoke(inPrimId[nidx], centerId);
        float depthDiff = smoke ? 0.0f : clamp(abs(nGuide.w - centerDepth) * 40.0f, 0.0f, 1.0f);
        float normDiff = (!smoke && hasCenterN && dot(nGuide.xyz, nGuide.xyz) > 0.01f)
                             ? clamp((1.0f - dot(centerN, nGuide.xyz)) * 1.6f, 0.0f, 1.0f)
                             : 0.0f;
        edgeMax = max(edgeMax, max(idDiff, max(depthDiff, normDiff)));
    }
    inkCol = mix(inkCol, sumiBlack, smoothstep(0.20f, 0.80f, edgeMax) * u.edgeDarkening * 0.78f);

    // Long-fiber rice paper grain + dry-brush "feibai" (flying white) streaks.
    float2 p = float2(gid);
    float fiber = valueNoise(float2(p.x / max(u.paperScale * 5.0f, 3.0f),
                                    p.y / max(u.paperScale * 0.7f, 0.7f)), u.seed + 331);
    float grain = paperHeight(p, u.paperScale, u.seed + 91);
    float dryWhite = smoothstep(0.58f, 0.92f, fiber * 0.6f + grain * 0.4f) * smoothstep(0.35f, 0.88f, sumiVal);
    inkCol = mix(inkCol, ricePaper, dryWhite * u.granulation * 0.55f);
    inkCol *= mix(1.0f, 0.95f + 0.10f * grain, u.granulation * 0.6f);

    float4 outLin = float4(displayToLinear(inkCol) * alpha, alpha);
    storeFloat4(outLinear, cidx, compositeLines(outLin, inLines, cidx, u.lineMix, u.hasLines));
}

// ============================================================================
// 9. ENGRAVING / CROSS-HATCHING (curvature-aligned multi-tier pen strokes)
// ============================================================================

struct HatchingUniforms
{
    float4 ink;    // as a screen shows it
    float4 paper;  // as a screen shows it
    float angle;   // radians
    float flow;
    float spacing;
    float width;
    float tint;
    float outline;
    int layers;
    int _pad0;
};

// How much of a pixel one set of parallel lines covers. `at` counts the lines, which are `width` pixels wide.
inline float hatchLine(float at, float width, float spacing)
{
    const float soft = 0.35f / spacing;
    const float halfWidth = 0.5f * width / spacing;
    return 1.0f - smoothstep(halfWidth - soft, halfWidth + soft, abs(fract(at) - 0.5f));
}

kernel void hatching_shade(
    device const half4* inRelit [[buffer(0)]],
    device const half4* inTensor [[buffer(1)]],
    device const float* inDepth [[buffer(2)]],
    device const float* inNormal [[buffer(3)]],
    device const int* inPrimId [[buffer(4)]],
    device const float* inLines [[buffer(5)]],
    device float* outLinear [[buffer(6)]],
    constant StyleUniforms& u [[buffer(7)]],
    constant HatchingUniforms& h [[buffer(8)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const int cx = int(gid.x);
    const int cy = int(gid.y);
    const uint cidx = gid.y * u.width + gid.x;

    float4 relit = float4(inRelit[cidx]);
    float alpha = clamp(relit.w, 0.0f, 1.0f);
    if (alpha <= 1e-4f)
    {
        storeFloat4(outLinear, cidx, compositeLines(float4(0.0f), inLines, cidx, u.lineMix, u.hasLines));
        return;
    }

    float lum = luma(relit.rgb);

    // Tangent flow from 3D normal + luminance structure tensor, stabilized to the angle asked for on flat planes.
    float4 t = float4(inTensor[cidx]);
    float disc = sqrt(max((t.x - t.z) * (t.x - t.z) + 4.0f * t.y * t.y, 0.0f));
    float lambda1 = 0.5f * (t.x + t.z + disc);
    float lambda2 = 0.5f * (t.x + t.z - disc);
    float aniso = (lambda1 + lambda2 > 1e-4f) ? clamp((lambda1 - lambda2) / (lambda1 + lambda2), 0.0f, 1.0f) : 0.0f;
    float2 tv = float2(lambda1 - t.x, -t.y);
    float rawPhi = (length(tv) > 1e-6f) ? atan2(tv.y, tv.x) : h.angle;
    // A line has no front: of its two directions, the one that is nearer to the angle asked for.
    rawPhi -= M_PI_F * round((rawPhi - h.angle) / M_PI_F);
    // Smoothly blend toward the angle asked for where surface curvature is weak.
    float flowWeight = smoothstep(0.35f, 0.85f, aniso) * smoothstep(0.002f, 0.025f, lambda1) * h.flow;
    float phi = mix(h.angle, rawPhi, flowWeight);
    float cPhi = cos(phi), sPhi = sin(phi);

    float2 p = float2(gid);
    float spacing = h.spacing;
    float jitter = (valueNoise(p / (spacing * 4.5f), u.seed + 419) - 0.5f) * 0.08f;

    // 4 rotated hatching coordinates aligned to local surface flow.
    float u1 = (-sPhi * p.x + cPhi * p.y) / spacing + jitter;
    float u2 = (cPhi * p.x + sPhi * p.y) / spacing + jitter;
    float u3 = ((cPhi - sPhi) * p.x + (sPhi + cPhi) * p.y) * (0.7071f / spacing) + jitter;
    float u4 = ((cPhi + sPhi) * p.x + (sPhi - cPhi) * p.y) * (0.7071f / spacing) + jitter;

    float s1 = hatchLine(u1, h.width, spacing);
    float s2 = h.layers > 1 ? hatchLine(u2, h.width, spacing) : 0.0f;
    float s3 = h.layers > 2 ? hatchLine(u3, h.width, spacing) : 0.0f;
    float s4 = h.layers > 3 ? hatchLine(u4, h.width, spacing) : 0.0f;

    // Progressive tone thresholds (copperplate engraving density).
    float ink = 0.0f;
    ink = max(ink, s1 * smoothstep(0.84f, 0.68f, lum));
    ink = max(ink, s2 * smoothstep(0.60f, 0.44f, lum));
    ink = max(ink, s3 * smoothstep(0.38f, 0.24f, lum));
    ink = max(ink, s4 * smoothstep(0.20f, 0.08f, lum));
    ink = max(ink, smoothstep(0.10f, 0.02f, lum) * 0.92f);

    // Subtle hand-drawn line weight variation along stroke.
    float penBreak = 0.72f + 0.28f * valueNoise(p / max(spacing * 1.6f, 2.0f), u.seed + 503);
    ink *= penBreak;

    float paperG = paperHeight(p, u.paperScale, u.seed + 61);
    float3 paperCol = h.paper.rgb * mix(1.0f, 0.94f + 0.12f * paperG, u.granulation * 0.7f);
    // The color of the surface, as in an etching that is tinted by hand.
    paperCol = mix(paperCol, relit.rgb, h.tint);
    float3 inkCol = h.ink.rgb;

    float3 col = mix(paperCol, inkCol, clamp(ink, 0.0f, 1.0f));

    // Contour ink reinforcement.
    float3 cN = loadFloat3(inNormal, cidx);
    float nLen = length(cN);
    float edge = gbufferEdge(cx, cy, cidx, inDepth[cidx], nLen > 0.1f ? cN / nLen : float3(0.0f), nLen > 0.1f,
                             inPrimId[cidx], inDepth, inNormal, inPrimId, u.width, u.height);
    col = mix(col, inkCol, smoothstep(0.32f, 0.72f, edge) * h.outline);

    float4 outLin = float4(displayToLinear(col) * alpha, alpha);
    storeFloat4(outLinear, cidx, compositeLines(outLin, inLines, cidx, u.lineMix, u.hasLines));
}

// ============================================================================
// 10. WOODBLOCK / UKIYO-E / RISOGRAPH
// ============================================================================

kernel void woodblock_finish(
    device const half4* inWash [[buffer(0)]],
    device const half4* inGuide [[buffer(1)]],
    device const int* inPrimId [[buffer(2)]],
    device const float* inLines [[buffer(3)]],
    device float* outLinear [[buffer(4)]],
    constant StyleUniforms& u [[buffer(5)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const int cx = int(gid.x);
    const int cy = int(gid.y);
    const uint cidx = gid.y * u.width + gid.x;

    float4 center = float4(inWash[cidx]);
    float alpha = clamp(center.w, 0.0f, 1.0f);
    if (alpha <= 1e-4f)
    {
        storeFloat4(outLinear, cidx, compositeLines(float4(0.0f), inLines, cidx, u.lineMix, u.hasLines));
        return;
    }

    int centerId = inPrimId[cidx];

    // Subtle intentional color-plate misregistration (per-channel & per-primId offset, scaled by wetness).
    const int plate = max(objectOf(centerId), -1);
    float idHash = hash21(float2(float(plate & 255), float((plate >> 8) & 255)), u.seed + 17);
    float offMag = (0.5f + u.wetness * 3.0f);
    int oxR = int(round((idHash - 0.5f) * 2.0f * offMag + offMag * 0.4f));
    int oyR = int(round(offMag * 0.35f));
    int oxB = -oxR;
    int oyB = -oyR;

    float3 col;
    col.r = float(inWash[idxOf(cx + oxR, cy + oyR, u.width, u.height)].r);
    col.g = center.g;
    col.b = float(inWash[idxOf(cx + oxB, cy + oyB, u.width, u.height)].b);

    // Limited quantized mineral-ink color plates.
    float levels = float(clamp(u.lightSteps + 1, 3, 8));
    col = floor(col * levels + 0.45f) / levels;

    // Ukiyo-e warm washi & Prussian-indigo shadow harmony.
    float lum = luma(col);
    float3 indigoTint = mix(float3(1.0f), float3(0.75f, 0.84f, 1.15f), u.shadowCoolness * (1.0f - lum));
    float3 washiWarm = mix(float3(1.0f), float3(1.04f, 1.00f, 0.90f), 0.5f * lum);
    col = clamp(col * indigoTint * washiWarm, 0.0f, 1.0f);

    // Horizontal wood-grain baren texture + carved shadow gouge marks.
    float2 p = float2(gid);
    float woodGrain = valueNoise(float2(p.x / max(u.paperScale * 14.0f, 12.0f),
                                        p.y / max(u.paperScale * 1.1f, 1.1f)), u.seed + 613);
    float gouge = valueNoise(float2(p.x / max(u.paperScale * 6.0f, 5.0f),
                                    p.y / max(u.paperScale * 0.65f, 0.65f)), u.seed + 719);
    float gougeCut = smoothstep(0.74f, 0.86f, gouge) * smoothstep(0.45f, 0.12f, lum);
    col = mix(col, float3(0.93f, 0.90f, 0.82f), gougeCut * u.granulation * 0.45f);
    col *= mix(1.0f, 0.90f + 0.20f * woodGrain, u.granulation * 0.75f);

    // Bold sumi key-block contour around shapes and depth jumps.
    float4 cGuide = float4(inGuide[cidx]);
    float3 centerN = cGuide.xyz;
    bool hasCenterN = dot(centerN, centerN) > 0.01f;
    float centerDepth = cGuide.w;
    float edgeMax = 0.0f;
    const int2 offsets[4] = {int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1)};
    for (int i = 0; i < 4; ++i)
    {
        uint nidx = idxOf(cx + offsets[i].x, cy + offsets[i].y, u.width, u.height);
        float4 nGuide = float4(inGuide[nidx]);
        float idDiff = isApart(inPrimId[nidx], centerId) ? 1.0f : 0.0f;
        const bool smoke = anySmoke(inPrimId[nidx], centerId);
        float depthDiff = smoke ? 0.0f : clamp(abs(nGuide.w - centerDepth) * 40.0f, 0.0f, 1.0f);
        float normDiff = (!smoke && hasCenterN && dot(nGuide.xyz, nGuide.xyz) > 0.01f)
                             ? clamp((1.0f - dot(centerN, nGuide.xyz)) * 1.5f, 0.0f, 1.0f)
                             : 0.0f;
        edgeMax = max(edgeMax, max(idDiff, max(depthDiff, normDiff)));
    }
    col = mix(col, float3(0.06f, 0.06f, 0.07f), smoothstep(0.28f, 0.70f, edgeMax) * u.edgeDarkening * 0.92f);

    float4 outLin = float4(displayToLinear(col) * alpha, alpha);
    storeFloat4(outLinear, cidx, compositeLines(outLin, inLines, cidx, u.lineMix, u.hasLines));
}

// ============================================================================
// 11. CHARCOAL / SOFT PASTEL
// ============================================================================

kernel void pastel_finish(
    device const half4* inWash [[buffer(0)]],
    device const half4* inGuide [[buffer(1)]],
    device const int* inPrimId [[buffer(2)]],
    device const float* inLines [[buffer(3)]],
    device float* outLinear [[buffer(4)]],
    constant StyleUniforms& u [[buffer(5)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const int cx = int(gid.x);
    const int cy = int(gid.y);
    const uint cidx = gid.y * u.width + gid.x;

    float4 center = float4(inWash[cidx]);
    float alpha = clamp(center.w, 0.0f, 1.0f);
    if (alpha <= 1e-4f)
    {
        storeFloat4(outLinear, cidx, compositeLines(float4(0.0f), inLines, cidx, u.lineMix, u.hasLines));
        return;
    }

    // Diagonal finger-smudge along paper grain (scaled by wetness).
    float2 p = float2(gid);
    float smudgeOff = u.wetness * clamp(u.brushSize * 0.8f, 1.0f, 6.0f);
    float3 sA = float3(inWash[idxOf(cx + int(round(smudgeOff)), cy + int(round(smudgeOff * 0.5f)), u.width, u.height)].rgb);
    float3 sB = float3(inWash[idxOf(cx - int(round(smudgeOff)), cy - int(round(smudgeOff * 0.5f)), u.width, u.height)].rgb);
    float3 col = mix(center.rgb, 0.5f * (sA + sB), 0.45f * u.wetness);

    // Chalky pastel tonal lift (lifted dusty shadows, rich velvety midtones).
    float lum = luma(col);
    col = mix(col, col * 0.82f + float3(0.14f, 0.13f, 0.14f), 0.35f);
    float3 coolShadow = mix(float3(1.0f), float3(0.84f, 0.88f, 1.12f), u.shadowCoolness * (1.0f - lum));
    col = clamp(col * coolShadow, 0.0f, 1.0f);

    // Heavy laid / charcoal paper tooth (ribbed directional lines + fine mineral grit).
    float ribs = 0.5f + 0.5f * sin(p.y * (3.14159f / max(u.paperScale * 0.75f, 0.75f)) +
                                   valueNoise(p / max(u.paperScale * 4.0f, 4.0f), u.seed + 811) * 1.4f);
    float grit = valueNoise(p / max(u.paperScale * 0.55f, 0.55f), u.seed + 877);
    float tooth = clamp(ribs * 0.45f + grit * 0.55f, 0.0f, 1.0f);

    const float3 tonedPaper = float3(0.90f, 0.87f, 0.80f);
    // Dry chalk catches paper peaks; toned paper peeks through valleys!
    float paperPeek = smoothstep(0.55f, 0.12f, tooth) * (0.18f + 0.52f * u.granulation);
    col = mix(col, tonedPaper, paperPeek * (0.35f + 0.65f * lum));
    // Bright chalk highlights sparkle on peaks.
    col = clamp(col + float3(0.10f) * smoothstep(0.72f, 0.96f, tooth) * smoothstep(0.5f, 0.95f, lum) * u.granulation,
                0.0f, 1.0f);

    // Soft powdery charcoal rim along silhouettes & creases.
    float4 cGuide = float4(inGuide[cidx]);
    int centerId = inPrimId[cidx];
    float edgeMax = 0.0f;
    const int2 offsets[4] = {int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1)};
    for (int i = 0; i < 4; ++i)
    {
        uint nidx = idxOf(cx + offsets[i].x, cy + offsets[i].y, u.width, u.height);
        float idDiff = isApart(inPrimId[nidx], centerId) ? 0.9f : 0.0f;
        const bool smoke = anySmoke(inPrimId[nidx], centerId);
        float depthDiff = smoke ? 0.0f : clamp(abs(float(inGuide[nidx].w) - cGuide.w) * 35.0f, 0.0f, 1.0f);
        edgeMax = max(edgeMax, max(idDiff, depthDiff));
    }
    col = mix(col, col * 0.35f, smoothstep(0.25f, 0.85f, edgeMax) * u.edgeDarkening * (0.5f + 0.5f * tooth));

    float4 outLin = float4(displayToLinear(col) * alpha, alpha);
    storeFloat4(outLinear, cidx, compositeLines(outLin, inLines, cidx, u.lineMix, u.hasLines));
}

// ============================================================================
// 12. PIXEL ART / ORDERED BAYER DITHER
// ============================================================================

struct PixelUniforms
{
    int size;
    int shades;   // of red, green and blue each, where there is no palette
    int count;    // colors of the palette, or 0
    float dither; // what it adds to a color, from the least to the most
    float outline;
    int _pad0;
    int _pad1;
    int _pad2;
};

// A color of a palette.
struct PixelColor
{
    float4 lab;     // where it is for the eye
    float4 linear;  // how it is written
};

// Oklab of a color as a screen shows it: as far apart as two colors look. paletteColors() in styleMetal.mm does the same.
inline float3 displayToOklab(float3 display)
{
    const float3 c = displayToLinear(display);
    const float3 lms = fast::powr(max(float3(dot(c, float3(0.4122214708f, 0.5363325363f, 0.0514459929f)),
                                             dot(c, float3(0.2119034982f, 0.6806995451f, 0.1073969566f)),
                                             dot(c, float3(0.0883024619f, 0.2817188376f, 0.6299787005f))),
                                      float3(0.0f)),
                                  float3(1.0f / 3.0f));
    return float3(dot(lms, float3(0.2104542553f, 0.7936177850f, -0.0040720468f)),
                  dot(lms, float3(1.9779984951f, -2.4285922050f, 0.4505937099f)),
                  dot(lms, float3(0.0259040371f, 0.7827717662f, -0.8086757660f)));
}

kernel void pixel_dither(
    device const float* inColor [[buffer(0)]],
    device const float* inDepth [[buffer(1)]],
    device const int* inPrimId [[buffer(2)]],
    device const float* inLines [[buffer(3)]],
    device float* outLinear [[buffer(4)]],
    constant StyleUniforms& u [[buffer(5)]],
    constant PixelUniforms& s [[buffer(6)]],
    device const PixelColor* palette [[buffer(7)]],
    uint2 gid [[thread_position_in_grid]])
{
    if (gid.x >= u.width || gid.y >= u.height)
        return;

    const uint cidx = gid.y * u.width + gid.x;
    const int cell = s.size;
    const int bx = (int(gid.x) / cell) * cell;
    const int by = (int(gid.y) / cell) * cell;
    const int midX = min(bx + cell / 2, int(u.width) - 1);
    const int midY = min(by + cell / 2, int(u.height) - 1);
    const uint midIdx = uint(midY) * u.width + uint(midX);

    const int centerId = inPrimId[midIdx];
    const float centerDepth = inDepth[midIdx];

    // The mean of up to 5 x 5 places in the cell that are of the same object, so that silhouettes have no halo.
    float4 sum = loadFloat4(inColor, midIdx);
    float wSum = 1.0f;
    const int step = max((cell + 3) / 4, 1);
    for (int y = by; y < min(by + cell, int(u.height)); y += step)
        for (int x = bx; x < min(bx + cell, int(u.width)); x += step)
        {
            const uint tidx = uint(y) * u.width + uint(x);
            if (isApart(inPrimId[tidx], centerId))
                continue;
            sum += loadFloat4(inColor, tidx);
            wSum += 1.0f;
        }
    float4 avg = sum / wSum;
    float alpha = clamp(avg.w, 0.0f, 1.0f);
    if (alpha <= 1e-4f)
    {
        storeFloat4(outLinear, cidx, compositeLines(float4(0.0f), inLines, cidx, u.lineMix, u.hasLines));
        return;
    }

    float3 col = linearToDisplay(avg.rgb / alpha);

    // One dark cell at the boundary of an object. It comes before the palette, so it is one of its colors too.
    float outline = 0.0f;
    if (s.outline > 0.0f)
    {
        int nIdR = inPrimId[idxOf(midX + cell, midY, u.width, u.height)];
        int nIdL = inPrimId[idxOf(midX - cell, midY, u.width, u.height)];
        int nIdU = inPrimId[idxOf(midX, midY + cell, u.width, u.height)];
        int nIdD = inPrimId[idxOf(midX, midY - cell, u.width, u.height)];
        float dR = abs(inDepth[idxOf(midX + cell, midY, u.width, u.height)] - centerDepth);
        float dU = abs(inDepth[idxOf(midX, midY + cell, u.width, u.height)] - centerDepth);
        bool edge = isApart(nIdR, centerId) || isApart(nIdL, centerId) || isApart(nIdU, centerId) ||
                    isApart(nIdD, centerId) || (dR > 0.03f && !anySmoke(nIdR, centerId)) ||
                    (dU > 0.03f && !anySmoke(nIdU, centerId));
        if (edge)
            outline = s.outline;
    }
    col = mix(col, col * 0.22f, outline);

    // 4x4 Bayer ordered dithering on the pixel-art grid. A line would be dotted by it.
    const float bayer4[16] = {
         0.0f / 16.0f,  8.0f / 16.0f,  2.0f / 16.0f, 10.0f / 16.0f,
        12.0f / 16.0f,  4.0f / 16.0f, 14.0f / 16.0f,  6.0f / 16.0f,
         3.0f / 16.0f, 11.0f / 16.0f,  1.0f / 16.0f,  9.0f / 16.0f,
        15.0f / 16.0f,  7.0f / 16.0f, 13.0f / 16.0f,  5.0f / 16.0f,
    };
    int gx = (int(gid.x) / cell) & 3;
    int gy = (int(gid.y) / cell) & 3;
    float threshold = bayer4[gy * 4 + gx] - 0.46875f;
    col = clamp(col + threshold * s.dither * (1.0f - outline), 0.0f, 1.0f);

    float3 lin;
    if (s.count > 0)
    {
        const float3 lab = displayToOklab(col);
        int best = 0;
        float least = INFINITY;
        for (int i = 0; i < s.count; ++i)
        {
            const float3 d = palette[i].lab.xyz - lab;
            const float distance = dot(d, d);
            if (distance < least)
            {
                least = distance;
                best = i;
            }
        }
        lin = palette[best].linear.rgb;
    }
    else
    {
        const float levels = float(s.shades - 1);
        lin = displayToLinear(floor(col * levels + 0.5f) / levels);
    }

    storeFloat4(outLinear, cidx, compositeLines(float4(lin * alpha, alpha), inLines, cidx, u.lineMix, u.hasLines));
}
