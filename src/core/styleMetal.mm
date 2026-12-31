#include "core/styleMetal.h"

#include "core/pixelPalette.h"

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#import <Metal/Metal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <sys/stat.h>

namespace usdcc_npr {

namespace {

constexpr int kStylitMaxLevels = 4;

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

// These have the same layout as in styleKernels.metal.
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

struct StylitSrcPyramid
{
    std::string exemplarPath;
    int64_t exemplarMtime = 0;
    std::string guidePath;
    int64_t guideMtime = 0;
    int baseSize = 0;
    int numLevels = 0;
    std::array<uint32_t, kStylitMaxLevels> w{};
    std::array<uint32_t, kStylitMaxLevels> h{};
    std::array<id<MTLBuffer>, kStylitMaxLevels> style{};
    std::array<id<MTLBuffer>, kStylitMaxLevels> g0{};
    std::array<id<MTLBuffer>, kStylitMaxLevels> g1{};
    id<MTLBuffer> occ = nil;
    id<MTLBuffer> occBlur = nil;
    id<MTLBuffer> counts = nil;
    size_t occPixels = 0;
};

struct MetalStyleContext
{
    id<MTLDevice> device = nil;
    id<MTLCommandQueue> queue = nil;
    id<MTLLibrary> library = nil;
    id<MTLComputePipelineState> wcPrep = nil;
    id<MTLComputePipelineState> wcWashSep = nil;
    id<MTLComputePipelineState> wcBleed = nil;
    id<MTLComputePipelineState> wcFinish = nil;
    id<MTLComputePipelineState> paintRelight = nil;
    id<MTLComputePipelineState> paintTensor = nil;
    id<MTLComputePipelineState> paintTensorBlur = nil;
    id<MTLComputePipelineState> paintKuwahara = nil;
    id<MTLComputePipelineState> comicHalftone = nil;
    id<MTLComputePipelineState> celShade = nil;
    id<MTLComputePipelineState> ligneClaire = nil;
    id<MTLComputePipelineState> gouacheFinish = nil;
    id<MTLComputePipelineState> oilImpasto = nil;
    id<MTLComputePipelineState> sumieFinish = nil;
    id<MTLComputePipelineState> hatchingShade = nil;
    id<MTLComputePipelineState> woodblockFinish = nil;
    id<MTLComputePipelineState> pastelFinish = nil;
    id<MTLComputePipelineState> pixelDither = nil;

    // StyLit compute pipelines
    id<MTLComputePipelineState> slCanonGuides = nil;
    id<MTLComputePipelineState> slCustomGuides = nil;
    id<MTLComputePipelineState> slTargetGuides = nil;
    id<MTLComputePipelineState> slDownHalf4 = nil;
    id<MTLComputePipelineState> slDownG1 = nil;
    id<MTLComputePipelineState> slUpHalf4 = nil;
    id<MTLComputePipelineState> slInitNnf = nil;
    id<MTLComputePipelineState> slUpNnf = nil;
    id<MTLComputePipelineState> slClearOcc = nil;
    id<MTLComputePipelineState> slCountValidSrc = nil;
    id<MTLComputePipelineState> slCountOcc = nil;
    id<MTLComputePipelineState> slBlurOcc = nil;
    id<MTLComputePipelineState> slPatchMatch = nil;
    id<MTLComputePipelineState> slVote = nil;
    id<MTLComputePipelineState> slFinalize = nil;

    // Persistent pooled Metal buffers (resized only when pixel count grows).
    size_t poolPixels = 0;
    id<MTLBuffer> bColor = nil;
    id<MTLBuffer> bDepth = nil;
    id<MTLBuffer> bNormal = nil;
    id<MTLBuffer> bPrimId = nil;
    id<MTLBuffer> bAlbedo = nil;
    id<MTLBuffer> bDirect = nil;
    id<MTLBuffer> bIndirect = nil;
    id<MTLBuffer> bSpec = nil;
    id<MTLBuffer> bLines = nil;
    id<MTLBuffer> bOut = nil;

    // GPU-private half4 intermediate buffers (8 bytes/pixel, zero CPU coherency overhead).
    id<MTLBuffer> bHalfA = nil;
    id<MTLBuffer> bHalfB = nil;
    id<MTLBuffer> bHalfC = nil;

    // Pooled StyLit target pyramid buffers (allocated lazily when StyLit is used).
    std::array<size_t, kStylitMaxLevels> slTgtCap{};
    std::array<id<MTLBuffer>, kStylitMaxLevels> slTgtG0{};
    std::array<id<MTLBuffer>, kStylitMaxLevels> slTgtG1{};
    std::array<id<MTLBuffer>, kStylitMaxLevels> slTgtSynthA{};
    std::array<id<MTLBuffer>, kStylitMaxLevels> slTgtSynthB{};
    std::array<id<MTLBuffer>, kStylitMaxLevels> slTgtNnf{};
    StylitSrcPyramid slSrc;

    // Tracks which base generation is already uploaded in bColor..bSpec so slider tweaks skip memcpy!
    uint64_t uploadedGen = 0;
    int uploadedWidth = 0;
    int uploadedHeight = 0;
    bool uploadedHasLpes = false;

    std::string error;
    bool initialized = false;
    bool ok = false;
};

id<MTLComputePipelineState> makePipeline(id<MTLDevice> device, id<MTLLibrary> lib, NSString* name, std::string* err)
{
    id<MTLFunction> fn = [lib newFunctionWithName:name];
    if (!fn)
    {
        if (err)
            *err = std::string("Metal function not found: ") + [name UTF8String];
        return nil;
    }
    NSError* nsErr = nil;
    id<MTLComputePipelineState> pso = [device newComputePipelineStateWithFunction:fn error:&nsErr];
    if (!pso && err)
        *err = nsErr ? [[nsErr localizedDescription] UTF8String] : "Failed to create Metal pipeline";
    return pso;
}

id<MTLLibrary> loadLibrary(id<MTLDevice> device, const std::string& resourceDir, std::string* err)
{
    NSError* nsErr = nil;
    std::vector<std::string> libPaths;
    if (!resourceDir.empty())
        libPaths.push_back(resourceDir + "/usdcc_npr_style.metallib");
#ifdef USDCC_NPR_STYLE_METALLIB_PATH
    libPaths.push_back(USDCC_NPR_STYLE_METALLIB_PATH);
#endif
    for (const std::string& path : libPaths)
    {
        NSString* nsPath = [NSString stringWithUTF8String:path.c_str()];
        if ([[NSFileManager defaultManager] fileExistsAtPath:nsPath])
        {
            NSURL* url = [NSURL fileURLWithPath:nsPath];
            id<MTLLibrary> lib = [device newLibraryWithURL:url error:&nsErr];
            if (lib)
                return lib;
        }
    }

    std::vector<std::string> srcDirs;
    if (!resourceDir.empty())
        srcDirs.push_back(resourceDir);
#ifdef USDCC_NPR_STYLE_METAL_SOURCE_PATH
    {
        std::string p(USDCC_NPR_STYLE_METAL_SOURCE_PATH);
        size_t slash = p.find_last_of('/');
        if (slash != std::string::npos)
            srcDirs.push_back(p.substr(0, slash));
    }
#endif
    for (const std::string& dir : srcDirs)
    {
        std::ifstream f(dir + "/styleKernels.metal");
        if (!f)
            continue;
        std::ostringstream ss;
        ss << f.rdbuf();
        std::ifstream f2(dir + "/stylitKernels.metal");
        if (f2)
        {
            ss << "\n";
            ss << f2.rdbuf();
        }
        NSString* src = [NSString stringWithUTF8String:ss.str().c_str()];
        MTLCompileOptions* opts = [[MTLCompileOptions alloc] init];
        id<MTLLibrary> lib = [device newLibraryWithSource:src options:opts error:&nsErr];
        if (lib)
            return lib;
        if (err && nsErr)
            *err = [[nsErr localizedDescription] UTF8String];
        return nil;
    }

    if (err)
        *err = "Could not locate usdcc_npr_style.metallib or styleKernels.metal";
    return nil;
}

std::mutex& contextMutex()
{
    static std::mutex m;
    return m;
}

MetalStyleContext& getContextLocked(const std::string& resourceDir)
{
    static MetalStyleContext ctx;
    if (ctx.initialized)
        return ctx;
    ctx.initialized = true;

    @autoreleasepool
    {
        ctx.device = MTLCreateSystemDefaultDevice();
        if (!ctx.device)
        {
            ctx.error = "No Metal device available";
            return ctx;
        }
        ctx.queue = [ctx.device newCommandQueue];
        ctx.library = loadLibrary(ctx.device, resourceDir, &ctx.error);
        if (!ctx.library)
            return ctx;

        ctx.wcPrep = makePipeline(ctx.device, ctx.library, @"wc_prep_display", &ctx.error);
        ctx.wcWashSep = makePipeline(ctx.device, ctx.library, @"wc_wash_separable", &ctx.error);
        ctx.wcBleed = makePipeline(ctx.device, ctx.library, @"wc_bleed", &ctx.error);
        ctx.wcFinish = makePipeline(ctx.device, ctx.library, @"wc_finish", &ctx.error);
        ctx.paintRelight = makePipeline(ctx.device, ctx.library, @"paint_relight_and_tensor", &ctx.error);
        ctx.paintTensor = makePipeline(ctx.device, ctx.library, @"paint_structure_tensor", &ctx.error);
        ctx.paintTensorBlur = makePipeline(ctx.device, ctx.library, @"paint_tensor_blur", &ctx.error);
        ctx.paintKuwahara = makePipeline(ctx.device, ctx.library, @"paint_anisotropic_kuwahara", &ctx.error);
        ctx.comicHalftone = makePipeline(ctx.device, ctx.library, @"comic_halftone", &ctx.error);
        ctx.celShade = makePipeline(ctx.device, ctx.library, @"cel_shade", &ctx.error);
        ctx.ligneClaire = makePipeline(ctx.device, ctx.library, @"ligne_claire", &ctx.error);
        ctx.gouacheFinish = makePipeline(ctx.device, ctx.library, @"gouache_finish", &ctx.error);
        ctx.oilImpasto = makePipeline(ctx.device, ctx.library, @"oil_impasto_kuwahara", &ctx.error);
        ctx.sumieFinish = makePipeline(ctx.device, ctx.library, @"sumie_finish", &ctx.error);
        ctx.hatchingShade = makePipeline(ctx.device, ctx.library, @"hatching_shade", &ctx.error);
        ctx.woodblockFinish = makePipeline(ctx.device, ctx.library, @"woodblock_finish", &ctx.error);
        ctx.pastelFinish = makePipeline(ctx.device, ctx.library, @"pastel_finish", &ctx.error);
        ctx.pixelDither = makePipeline(ctx.device, ctx.library, @"pixel_dither", &ctx.error);

        ctx.slCanonGuides = makePipeline(ctx.device, ctx.library, @"stylit_canonical_sphere_guides", &ctx.error);
        ctx.slCustomGuides = makePipeline(ctx.device, ctx.library, @"stylit_custom_guides", &ctx.error);
        ctx.slTargetGuides = makePipeline(ctx.device, ctx.library, @"stylit_target_guides", &ctx.error);
        ctx.slDownHalf4 = makePipeline(ctx.device, ctx.library, @"stylit_downsample_half4", &ctx.error);
        ctx.slDownG1 = makePipeline(ctx.device, ctx.library, @"stylit_downsample_g1", &ctx.error);
        ctx.slUpHalf4 = makePipeline(ctx.device, ctx.library, @"stylit_upsample_half4", &ctx.error);
        ctx.slInitNnf = makePipeline(ctx.device, ctx.library, @"stylit_init_nnf", &ctx.error);
        ctx.slUpNnf = makePipeline(ctx.device, ctx.library, @"stylit_upsample_nnf", &ctx.error);
        ctx.slClearOcc = makePipeline(ctx.device, ctx.library, @"stylit_clear_occ", &ctx.error);
        ctx.slCountValidSrc = makePipeline(ctx.device, ctx.library, @"stylit_count_valid_src", &ctx.error);
        ctx.slCountOcc = makePipeline(ctx.device, ctx.library, @"stylit_count_occ", &ctx.error);
        ctx.slBlurOcc = makePipeline(ctx.device, ctx.library, @"stylit_blur_occ", &ctx.error);
        ctx.slPatchMatch = makePipeline(ctx.device, ctx.library, @"stylit_patchmatch_step", &ctx.error);
        ctx.slVote = makePipeline(ctx.device, ctx.library, @"stylit_vote", &ctx.error);
        ctx.slFinalize = makePipeline(ctx.device, ctx.library, @"stylit_finalize", &ctx.error);

        ctx.ok = ctx.wcPrep && ctx.wcWashSep && ctx.wcBleed && ctx.wcFinish && ctx.paintRelight && ctx.paintTensor &&
                 ctx.paintTensorBlur && ctx.paintKuwahara && ctx.comicHalftone && ctx.celShade && ctx.ligneClaire &&
                 ctx.gouacheFinish && ctx.oilImpasto && ctx.sumieFinish && ctx.hatchingShade && ctx.woodblockFinish &&
                 ctx.pastelFinish && ctx.pixelDither && ctx.slCanonGuides && ctx.slCustomGuides && ctx.slTargetGuides &&
                 ctx.slDownHalf4 && ctx.slDownG1 && ctx.slUpHalf4 && ctx.slInitNnf && ctx.slUpNnf && ctx.slClearOcc &&
                 ctx.slCountValidSrc && ctx.slCountOcc && ctx.slBlurOcc && ctx.slPatchMatch && ctx.slVote &&
                 ctx.slFinalize;
    }
    return ctx;
}

void ensurePool(MetalStyleContext& ctx, size_t pixels)
{
    if (pixels <= ctx.poolPixels && ctx.bColor != nil)
        return;

    const size_t rgbaBytes = std::max<size_t>(pixels * 4 * sizeof(float), 16);
    const size_t rgbBytes = std::max<size_t>(pixels * 3 * sizeof(float), 16);
    const size_t f1Bytes = std::max<size_t>(pixels * sizeof(float), 16);
    const size_t i1Bytes = std::max<size_t>(pixels * sizeof(int32_t), 16);
    const size_t half4Bytes = std::max<size_t>(pixels * 4 * sizeof(uint16_t), 16);

    const MTLResourceOptions shared = MTLResourceStorageModeShared;
    const MTLResourceOptions priv = MTLResourceStorageModePrivate;

    ctx.bColor = [ctx.device newBufferWithLength:rgbaBytes options:shared];
    ctx.bDepth = [ctx.device newBufferWithLength:f1Bytes options:shared];
    ctx.bNormal = [ctx.device newBufferWithLength:rgbBytes options:shared];
    ctx.bPrimId = [ctx.device newBufferWithLength:i1Bytes options:shared];
    ctx.bAlbedo = [ctx.device newBufferWithLength:rgbBytes options:shared];
    ctx.bDirect = [ctx.device newBufferWithLength:rgbBytes options:shared];
    ctx.bIndirect = [ctx.device newBufferWithLength:rgbBytes options:shared];
    ctx.bSpec = [ctx.device newBufferWithLength:rgbBytes options:shared];
    ctx.bLines = [ctx.device newBufferWithLength:rgbaBytes options:shared];
    ctx.bOut = [ctx.device newBufferWithLength:rgbaBytes options:shared];

    ctx.bHalfA = [ctx.device newBufferWithLength:half4Bytes options:priv];
    ctx.bHalfB = [ctx.device newBufferWithLength:half4Bytes options:priv];
    ctx.bHalfC = [ctx.device newBufferWithLength:half4Bytes options:priv];

    ctx.poolPixels = pixels;
    ctx.uploadedGen = 0;
}

float displayFromLinear(float linear)
{
    return std::pow(std::clamp(linear, 0.0f, 1.0f), 1.0f / 2.2f);
}

HatchingUniforms hatchingUniforms(const HatchingStyle& style)
{
    HatchingUniforms u{};
    for (int c = 0; c < 3; ++c)
    {
        u.ink[c] = displayFromLinear(style.inkColor[c]);
        u.paper[c] = displayFromLinear(style.paperColor[c]);
    }
    u.angle = style.angle * float(M_PI / 180.0);
    u.flow = std::clamp(style.flow, 0.0f, 1.0f);
    u.spacing = std::max(style.spacing, 1.5f);
    u.width = std::clamp(style.width, 0.0f, u.spacing);
    u.tint = std::clamp(style.tint, 0.0f, 1.0f);
    u.outline = std::clamp(style.outline, 0.0f, 1.0f);
    u.layers = std::clamp(style.layers, 1, 4);
    return u;
}

PixelUniforms pixelUniforms(const PixelStyle& style, const std::vector<pxr::GfVec3f>& palette)
{
    PixelUniforms u{};
    u.size = std::max(style.size, 1);
    u.shades = evenShades(style.colors);
    u.count = int32_t(palette.size());
    u.dither = std::clamp(style.dither, 0.0f, 1.0f) *
               (palette.empty() ? 1.0f / float(u.shades - 1) : paletteStep(palette));
    u.outline = std::clamp(style.outline, 0.0f, 1.0f);
    return u;
}

// The colors for the kernel, or one that is not used.
std::vector<PixelColor> paletteColors(const std::vector<pxr::GfVec3f>& palette)
{
    std::vector<PixelColor> colors(std::max<size_t>(palette.size(), 1));
    for (size_t i = 0; i < palette.size(); ++i)
    {
        float c[3];
        for (int k = 0; k < 3; ++k)
        {
            c[k] = std::pow(palette[i][k], 2.2f);
            // As a screen has it, so that a color of a palette is seen as it was written down.
            colors[i].linear[k] = palette[i][k] <= 0.04045f ? palette[i][k] / 12.92f
                                                            : std::pow((palette[i][k] + 0.055f) / 1.055f, 2.4f);
        }
        const float l = std::cbrt(0.4122214708f * c[0] + 0.5363325363f * c[1] + 0.0514459929f * c[2]);
        const float m = std::cbrt(0.2119034982f * c[0] + 0.6806995451f * c[1] + 0.1073969566f * c[2]);
        const float s = std::cbrt(0.0883024619f * c[0] + 0.2817188376f * c[1] + 0.6299787005f * c[2]);
        colors[i].lab[0] = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
        colors[i].lab[1] = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
        colors[i].lab[2] = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
    }
    return colors;
}

template <class T>
void uploadToPool(id<MTLBuffer> buf, const std::vector<T>& vec, size_t expectedBytes)
{
    void* dst = [buf contents];
    if (!dst)
        return;
    if (vec.size() * sizeof(T) == expectedBytes)
        std::memcpy(dst, vec.data(), expectedBytes);
    else
        std::memset(dst, 0, expectedBytes);
}

void dispatch2D(id<MTLComputeCommandEncoder> enc, id<MTLComputePipelineState> pso, uint32_t w, uint32_t h)
{
    [enc setComputePipelineState:pso];
    MTLSize grid = MTLSizeMake(w, h, 1);
    NSUInteger tw = std::min<NSUInteger>(pso.threadExecutionWidth, 16);
    NSUInteger th = std::min<NSUInteger>(pso.maxTotalThreadsPerThreadgroup / std::max<NSUInteger>(tw, 1), 16);
    MTLSize tg = MTLSizeMake(std::max<NSUInteger>(tw, 1), std::max<NSUInteger>(th, 1), 1);
    [enc dispatchThreads:grid threadsPerThreadgroup:tg];
}

void dispatch1D(id<MTLComputeCommandEncoder> enc, id<MTLComputePipelineState> pso, uint32_t count)
{
    [enc setComputePipelineState:pso];
    MTLSize grid = MTLSizeMake(count, 1, 1);
    NSUInteger tw = std::min<NSUInteger>(pso.maxTotalThreadsPerThreadgroup, 256);
    MTLSize tg = MTLSizeMake(std::max<NSUInteger>(tw, 1), 1, 1);
    [enc dispatchThreads:grid threadsPerThreadgroup:tg];
}

bool hasNonZeroEnergy(const std::vector<float>& v)
{
    const size_t step = std::max<size_t>(v.size() / 4096, 1);
    for (size_t i = 0; i < v.size(); i += step)
        if (v[i] > 1e-5f)
            return true;
    return false;
}

inline uint16_t floatToHalfBits(float f)
{
    __fp16 h = static_cast<__fp16>(f);
    uint16_t bits = 0;
    std::memcpy(&bits, &h, sizeof(bits));
    return bits;
}

int64_t fileMtime(const std::string& path)
{
    if (path.empty())
        return 0;
    struct stat st{};
    if (stat(path.c_str(), &st) != 0)
        return 0;
    return static_cast<int64_t>(st.st_mtime);
}

bool fileExists(const std::string& path)
{
    if (path.empty())
        return false;
    struct stat st{};
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

std::string resolveExemplarPath(const FrameStyleSettings& settings, const std::string& resourceDir)
{
    if (!settings.stylitExemplar.empty())
        return settings.stylitExemplar;
    std::string preset = settings.stylitPreset.empty() ? "oil_impasto" : settings.stylitPreset;
    if (preset == "custom")
        return settings.stylitExemplar;
    std::vector<std::string> candidates;
    if (!resourceDir.empty())
        candidates.push_back(resourceDir + "/exemplars/" + preset + ".png");
#ifdef USDCC_NPR_EXEMPLARS_DIR
    candidates.push_back(std::string(USDCC_NPR_EXEMPLARS_DIR) + "/" + preset + ".png");
#endif
    for (const std::string& c : candidates)
        if (fileExists(c))
            return c;
    return candidates.empty() ? std::string() : candidates.front();
}

// Loads a PNG/JPEG file via ImageIO, resizes cleanly to dstW x dstH in bottom-up RGBA half4 layout.
id<MTLBuffer> loadImageToHalf4Buffer(id<MTLDevice> device, const std::string& path, int dstW, int dstH,
                                     std::string* err)
{
    NSString* nsPath = [NSString stringWithUTF8String:path.c_str()];
    NSURL* url = [NSURL fileURLWithPath:nsPath];
    CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nullptr);
    if (!src)
    {
        if (err)
            *err = "StyLit: cannot open image '" + path + "'";
        return nil;
    }
    CGImageRef cgImg = CGImageSourceCreateImageAtIndex(src, 0, nullptr);
    CFRelease(src);
    if (!cgImg)
    {
        if (err)
            *err = "StyLit: failed to decode image '" + path + "'";
        return nil;
    }

    std::vector<uint8_t> rgba(size_t(dstW) * size_t(dstH) * 4, 0);
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef cg = CGBitmapContextCreate(rgba.data(), size_t(dstW), size_t(dstH), 8, size_t(dstW) * 4, cs,
                                            kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    CGColorSpaceRelease(cs);
    if (!cg)
    {
        CGImageRelease(cgImg);
        if (err)
            *err = "StyLit: failed to allocate bitmap context";
        return nil;
    }
    CGContextSetInterpolationQuality(cg, kCGInterpolationHigh);
    CGContextDrawImage(cg, CGRectMake(0, 0, dstW, dstH), cgImg);
    CGContextRelease(cg);
    CGImageRelease(cgImg);

    const size_t pixels = size_t(dstW) * size_t(dstH);
    id<MTLBuffer> buf = [device newBufferWithLength:pixels * 4 * sizeof(uint16_t)
                                            options:MTLResourceStorageModeShared];
    uint16_t* dst = static_cast<uint16_t*>([buf contents]);
    // Flip vertically so y=0 is bottom (matching Hydra buffers and canonical sphere Neye coordinates).
    for (int y = 0; y < dstH; ++y)
    {
        const uint8_t* srcRow = rgba.data() + size_t(dstH - 1 - y) * size_t(dstW) * 4;
        uint16_t* dstRow = dst + size_t(y) * size_t(dstW) * 4;
        for (int x = 0; x < dstW; ++x)
        {
            const float a = srcRow[x * 4 + 3] * (1.0f / 255.0f);
            const float invA = a > 1e-3f ? (1.0f / a) : 1.0f;
            const float r = std::clamp(srcRow[x * 4 + 0] * (1.0f / 255.0f) * invA, 0.0f, 1.0f);
            const float g = std::clamp(srcRow[x * 4 + 1] * (1.0f / 255.0f) * invA, 0.0f, 1.0f);
            const float b = std::clamp(srcRow[x * 4 + 2] * (1.0f / 255.0f) * invA, 0.0f, 1.0f);
            dstRow[x * 4 + 0] = floatToHalfBits(r);
            dstRow[x * 4 + 1] = floatToHalfBits(g);
            dstRow[x * 4 + 2] = floatToHalfBits(b);
            dstRow[x * 4 + 3] = floatToHalfBits(a);
        }
    }
    return buf;
}

bool ensureStylitSource(MetalStyleContext& ctx, const FrameStyleSettings& settings, const std::string& resourceDir,
                        id<MTLComputeCommandEncoder> enc, std::string* err)
{
    const std::string exPath = resolveExemplarPath(settings, resourceDir);
    if (!fileExists(exPath))
    {
        if (err)
            *err = "StyLit exemplar image not found: " + (exPath.empty() ? "(empty path)" : exPath);
        return false;
    }
    const std::string guidePath = fileExists(settings.stylitGuide) ? settings.stylitGuide : std::string();
    const int64_t exMtime = fileMtime(exPath);
    const int64_t gdMtime = fileMtime(guidePath);

    const float patchScale = std::clamp(settings.stylitPatchScale, 0.25f, 4.0f);
    int baseSize = int(std::round(256.0f / patchScale));
    baseSize = std::clamp((baseSize + 4) / 8 * 8, 64, 512);

    StylitSrcPyramid& sp = ctx.slSrc;
    const bool cacheValid = sp.baseSize == baseSize && sp.exemplarPath == exPath && sp.exemplarMtime == exMtime &&
                            sp.guidePath == guidePath && sp.guideMtime == gdMtime && sp.style[0] != nil;
    if (cacheValid)
        return true;

    id<MTLBuffer> style0 = loadImageToHalf4Buffer(ctx.device, exPath, baseSize, baseSize, err);
    if (!style0)
        return false;

    id<MTLBuffer> customGuide0 = nil;
    if (!guidePath.empty())
    {
        customGuide0 = loadImageToHalf4Buffer(ctx.device, guidePath, baseSize, baseSize, err);
        if (!customGuide0)
            return false;
    }

    const MTLResourceOptions priv = MTLResourceStorageModePrivate;
    sp.baseSize = baseSize;
    sp.exemplarPath = exPath;
    sp.exemplarMtime = exMtime;
    sp.guidePath = guidePath;
    sp.guideMtime = gdMtime;
    sp.numLevels = kStylitMaxLevels;

    uint32_t w = uint32_t(baseSize), h = uint32_t(baseSize);
    for (int l = 0; l < kStylitMaxLevels; ++l)
    {
        sp.w[size_t(l)] = w;
        sp.h[size_t(l)] = h;
        const size_t n = size_t(w) * size_t(h);
        const size_t half4Bytes = std::max<size_t>(n * 4 * sizeof(uint16_t), 16);
        sp.style[size_t(l)] = (l == 0) ? style0 : [ctx.device newBufferWithLength:half4Bytes options:priv];
        sp.g0[size_t(l)] = [ctx.device newBufferWithLength:half4Bytes options:priv];
        sp.g1[size_t(l)] = [ctx.device newBufferWithLength:half4Bytes options:priv];
        w = std::max<uint32_t>(w / 2, 24u);
        h = std::max<uint32_t>(h / 2, 24u);
    }

    const size_t occPixels = size_t(baseSize) * size_t(baseSize);
    if (occPixels > sp.occPixels || sp.occ == nil)
    {
        sp.occ = [ctx.device newBufferWithLength:occPixels * sizeof(uint32_t) options:priv];
        sp.occBlur = [ctx.device newBufferWithLength:occPixels * sizeof(float) options:priv];
        sp.counts = [ctx.device newBufferWithLength:4 * sizeof(uint32_t) options:priv];
        sp.occPixels = occPixels;
    }

    // Build level 0 guides on GPU (canonical sphere or custom guide image)
    uint32_t sz[2] = {sp.w[0], sp.h[0]};
    if (customGuide0 != nil)
    {
        [enc setBuffer:customGuide0 offset:0 atIndex:0];
        [enc setBuffer:sp.g0[0] offset:0 atIndex:1];
        [enc setBuffer:sp.g1[0] offset:0 atIndex:2];
        [enc setBytes:sz length:sizeof(sz) atIndex:3];
        dispatch2D(enc, ctx.slCustomGuides, sp.w[0], sp.h[0]);
    }
    else
    {
        [enc setBuffer:sp.g0[0] offset:0 atIndex:0];
        [enc setBuffer:sp.g1[0] offset:0 atIndex:1];
        [enc setBytes:sz length:sizeof(sz) atIndex:2];
        dispatch2D(enc, ctx.slCanonGuides, sp.w[0], sp.h[0]);
    }

    // Downsample source pyramid (levels 1..kStylitMaxLevels-1)
    for (int l = 1; l < kStylitMaxLevels; ++l)
    {
        uint32_t dims[4] = {sp.w[size_t(l - 1)], sp.h[size_t(l - 1)], sp.w[size_t(l)], sp.h[size_t(l)]};
        [enc setBuffer:sp.style[size_t(l - 1)] offset:0 atIndex:0];
        [enc setBuffer:sp.style[size_t(l)] offset:0 atIndex:1];
        [enc setBytes:dims length:sizeof(dims) atIndex:2];
        dispatch2D(enc, ctx.slDownHalf4, sp.w[size_t(l)], sp.h[size_t(l)]);

        [enc setBuffer:sp.g0[size_t(l - 1)] offset:0 atIndex:0];
        [enc setBuffer:sp.g0[size_t(l)] offset:0 atIndex:1];
        [enc setBytes:dims length:sizeof(dims) atIndex:2];
        dispatch2D(enc, ctx.slDownHalf4, sp.w[size_t(l)], sp.h[size_t(l)]);

        int32_t strictMask = 1;
        [enc setBuffer:sp.g1[size_t(l - 1)] offset:0 atIndex:0];
        [enc setBuffer:sp.g1[size_t(l)] offset:0 atIndex:1];
        [enc setBytes:dims length:sizeof(dims) atIndex:2];
        [enc setBytes:&strictMask length:sizeof(strictMask) atIndex:3];
        dispatch2D(enc, ctx.slDownG1, sp.w[size_t(l)], sp.h[size_t(l)]);
    }
    return true;
}

void ensureStylitTargetLevel(MetalStyleContext& ctx, int level, size_t pixels)
{
    if (pixels <= ctx.slTgtCap[size_t(level)] && ctx.slTgtG0[size_t(level)] != nil)
        return;
    const MTLResourceOptions priv = MTLResourceStorageModePrivate;
    const size_t half4Bytes = std::max<size_t>(pixels * 4 * sizeof(uint16_t), 16);
    const size_t nnfBytes = std::max<size_t>(pixels * 2 * sizeof(uint32_t), 16);
    ctx.slTgtG0[size_t(level)] = [ctx.device newBufferWithLength:half4Bytes options:priv];
    ctx.slTgtG1[size_t(level)] = [ctx.device newBufferWithLength:half4Bytes options:priv];
    ctx.slTgtSynthA[size_t(level)] = [ctx.device newBufferWithLength:half4Bytes options:priv];
    ctx.slTgtSynthB[size_t(level)] = [ctx.device newBufferWithLength:half4Bytes options:priv];
    ctx.slTgtNnf[size_t(level)] = [ctx.device newBufferWithLength:nnfBytes options:priv];
    ctx.slTgtCap[size_t(level)] = pixels;
}

}  // namespace

bool metalStyleAvailable()
{
    @autoreleasepool
    {
        return MTLCreateSystemDefaultDevice() != nil;
    }
}

StylizedResult stylizeFrameMetal(const StyleBuffers& buffers, const FrameStyleSettings& settings,
                                 const std::string& resourceDir, bool compositeLines)
{
    StylizedResult result;
    result.width = buffers.width;
    result.height = buffers.height;
    if (buffers.width <= 0 || buffers.height <= 0 || buffers.color.size() != size_t(buffers.width) * buffers.height * 4)
    {
        result.error = "Invalid input buffers for Metal stylizer";
        return result;
    }

    std::lock_guard<std::mutex> lock(contextMutex());
    MetalStyleContext& ctx = getContextLocked(resourceDir);
    if (!ctx.ok)
    {
        result.error = ctx.error.empty() ? "Metal stylizer failed to initialize" : ctx.error;
        return result;
    }

    @autoreleasepool
    {
        const size_t pixels = size_t(buffers.width) * size_t(buffers.height);
        const size_t rgbaBytes = pixels * 4 * sizeof(float);
        const size_t rgbBytes = pixels * 3 * sizeof(float);
        const size_t f1Bytes = pixels * sizeof(float);
        const size_t i1Bytes = pixels * sizeof(int32_t);

        ensurePool(ctx, pixels);

        const bool needLpes = frameStyleNeedsLpes(settings.mode);
        const bool sameUpload = buffers.baseGeneration != 0 && buffers.baseGeneration == ctx.uploadedGen &&
                                buffers.width == ctx.uploadedWidth && buffers.height == ctx.uploadedHeight &&
                                (!needLpes || ctx.uploadedHasLpes);

        if (!sameUpload)
        {
            uploadToPool(ctx.bColor, buffers.color, rgbaBytes);
            uploadToPool(ctx.bNormal, buffers.normal, rgbBytes);
            if (buffers.volumeIds.empty())
            {
                uploadToPool(ctx.bDepth, buffers.depth, f1Bytes);
                uploadToPool(ctx.bPrimId, buffers.primId, i1Bytes);
            }
            else
            {
                std::vector<int32_t> primId;
                std::vector<float> depth;
                settleVolumes(buffers, &primId, &depth);
                uploadToPool(ctx.bDepth, depth, f1Bytes);
                uploadToPool(ctx.bPrimId, primId, i1Bytes);
            }
            if (needLpes)
            {
                uploadToPool(ctx.bAlbedo, buffers.albedo, rgbBytes);
                uploadToPool(ctx.bDirect, buffers.directDiffuse, rgbBytes);
                uploadToPool(ctx.bIndirect, buffers.indirectDiffuse, rgbBytes);
                uploadToPool(ctx.bSpec, buffers.specular, rgbBytes);
            }
            ctx.uploadedGen = buffers.baseGeneration;
            ctx.uploadedWidth = buffers.width;
            ctx.uploadedHeight = buffers.height;
            ctx.uploadedHasLpes = needLpes;
        }

        const bool useLines =
            compositeLines && settings.lineMix > 0.0f && buffers.linesColor.size() == pixels * 4;
        if (useLines)
            uploadToPool(ctx.bLines, buffers.linesColor, rgbaBytes);

        StyleUniforms uniforms{};
        uniforms.width = uint32_t(buffers.width);
        uniforms.height = uint32_t(buffers.height);
        uniforms.brushSize = settings.brushSize;
        uniforms.granulation = settings.granulation;
        uniforms.edgeDarkening = settings.edgeDarkening;
        uniforms.wetness = settings.wetness;
        uniforms.paperScale = settings.paperScale;
        uniforms.lightSteps = settings.lightSteps;
        uniforms.shadowCoolness = settings.shadowCoolness;
        uniforms.seed = settings.seed;
        uniforms.hasLpes = (needLpes && (hasNonZeroEnergy(buffers.directDiffuse) ||
                                         hasNonZeroEnergy(buffers.indirectDiffuse)))
                               ? 1
                               : 0;
        uniforms.lineMix = useLines ? std::clamp(settings.lineMix, 0.0f, 1.0f) : 0.0f;
        uniforms.hasLines = useLines ? 1 : 0;

        id<MTLCommandBuffer> cmd = [ctx.queue commandBuffer];
        if (!cmd)
        {
            result.error = "Failed to create Metal command buffer";
            return result;
        }

        id<MTLComputeCommandEncoder> enc = [cmd computeCommandEncoder];

        const auto encodeWashPrep = [&] {
            [enc setBuffer:ctx.bColor offset:0 atIndex:0];
            [enc setBuffer:ctx.bDepth offset:0 atIndex:1];
            [enc setBuffer:ctx.bNormal offset:0 atIndex:2];
            [enc setBuffer:ctx.bHalfA offset:0 atIndex:3];
            [enc setBuffer:ctx.bHalfC offset:0 atIndex:4];
            [enc setBytes:&uniforms length:sizeof(uniforms) atIndex:5];
            dispatch2D(enc, ctx.wcPrep, uniforms.width, uniforms.height);

            int32_t horiz = 1;
            [enc setBuffer:ctx.bHalfA offset:0 atIndex:0];
            [enc setBuffer:ctx.bHalfC offset:0 atIndex:1];
            [enc setBuffer:ctx.bPrimId offset:0 atIndex:2];
            [enc setBuffer:ctx.bHalfB offset:0 atIndex:3];
            [enc setBytes:&uniforms length:sizeof(uniforms) atIndex:4];
            [enc setBytes:&horiz length:sizeof(horiz) atIndex:5];
            dispatch2D(enc, ctx.wcWashSep, uniforms.width, uniforms.height);

            horiz = 0;
            [enc setBuffer:ctx.bHalfB offset:0 atIndex:0];
            [enc setBuffer:ctx.bHalfC offset:0 atIndex:1];
            [enc setBuffer:ctx.bPrimId offset:0 atIndex:2];
            [enc setBuffer:ctx.bHalfA offset:0 atIndex:3];
            [enc setBytes:&uniforms length:sizeof(uniforms) atIndex:4];
            [enc setBytes:&horiz length:sizeof(horiz) atIndex:5];
            dispatch2D(enc, ctx.wcWashSep, uniforms.width, uniforms.height);
        };

        const auto encodeRelightAndTensor = [&] {
            [enc setBuffer:ctx.bColor offset:0 atIndex:0];
            [enc setBuffer:ctx.bAlbedo offset:0 atIndex:1];
            [enc setBuffer:ctx.bNormal offset:0 atIndex:2];
            [enc setBuffer:ctx.bDirect offset:0 atIndex:3];
            [enc setBuffer:ctx.bIndirect offset:0 atIndex:4];
            [enc setBuffer:ctx.bSpec offset:0 atIndex:5];
            [enc setBuffer:ctx.bDepth offset:0 atIndex:6];
            [enc setBuffer:ctx.bPrimId offset:0 atIndex:7];
            [enc setBuffer:ctx.bHalfA offset:0 atIndex:8];
            [enc setBytes:&uniforms length:sizeof(uniforms) atIndex:9];
            dispatch2D(enc, ctx.paintRelight, uniforms.width, uniforms.height);

            [enc setBuffer:ctx.bHalfA offset:0 atIndex:0];
            [enc setBuffer:ctx.bNormal offset:0 atIndex:1];
            [enc setBuffer:ctx.bHalfB offset:0 atIndex:2];
            [enc setBytes:&uniforms length:sizeof(uniforms) atIndex:3];
            dispatch2D(enc, ctx.paintTensor, uniforms.width, uniforms.height);

            int32_t horiz = 1;
            [enc setBuffer:ctx.bHalfB offset:0 atIndex:0];
            [enc setBuffer:ctx.bHalfC offset:0 atIndex:1];
            [enc setBytes:&uniforms length:sizeof(uniforms) atIndex:2];
            [enc setBytes:&horiz length:sizeof(horiz) atIndex:3];
            dispatch2D(enc, ctx.paintTensorBlur, uniforms.width, uniforms.height);

            horiz = 0;
            [enc setBuffer:ctx.bHalfC offset:0 atIndex:0];
            [enc setBuffer:ctx.bHalfB offset:0 atIndex:1];
            [enc setBytes:&uniforms length:sizeof(uniforms) atIndex:2];
            [enc setBytes:&horiz length:sizeof(horiz) atIndex:3];
            dispatch2D(enc, ctx.paintTensorBlur, uniforms.width, uniforms.height);
        };

        switch (settings.mode)
        {
        case FrameStyleMode::kWatercolor:
        case FrameStyleMode::kSumie:
        {
            encodeWashPrep();
            [enc setBuffer:ctx.bHalfA offset:0 atIndex:0];
            [enc setBuffer:ctx.bDepth offset:0 atIndex:1];
            [enc setBuffer:ctx.bHalfB offset:0 atIndex:2];
            [enc setBytes:&uniforms length:sizeof(uniforms) atIndex:3];
            [enc setBuffer:ctx.bPrimId offset:0 atIndex:4];
            dispatch2D(enc, ctx.wcBleed, uniforms.width, uniforms.height);

            [enc setBuffer:ctx.bHalfB offset:0 atIndex:0];
            [enc setBuffer:ctx.bHalfC offset:0 atIndex:1];
            [enc setBuffer:ctx.bPrimId offset:0 atIndex:2];
            [enc setBuffer:ctx.bLines offset:0 atIndex:3];
            [enc setBuffer:ctx.bOut offset:0 atIndex:4];
            [enc setBytes:&uniforms length:sizeof(uniforms) atIndex:5];
            dispatch2D(enc, settings.mode == FrameStyleMode::kSumie ? ctx.sumieFinish : ctx.wcFinish,
                       uniforms.width, uniforms.height);
            break;
        }
        case FrameStyleMode::kWoodblock:
        case FrameStyleMode::kPastel:
        {
            encodeWashPrep();
            [enc setBuffer:ctx.bHalfA offset:0 atIndex:0];
            [enc setBuffer:ctx.bHalfC offset:0 atIndex:1];
            [enc setBuffer:ctx.bPrimId offset:0 atIndex:2];
            [enc setBuffer:ctx.bLines offset:0 atIndex:3];
            [enc setBuffer:ctx.bOut offset:0 atIndex:4];
            [enc setBytes:&uniforms length:sizeof(uniforms) atIndex:5];
            dispatch2D(enc, settings.mode == FrameStyleMode::kWoodblock ? ctx.woodblockFinish : ctx.pastelFinish,
                       uniforms.width, uniforms.height);
            break;
        }
        case FrameStyleMode::kComic:
        {
            encodeRelightAndTensor();
            [enc setBuffer:ctx.bHalfA offset:0 atIndex:0];
            [enc setBuffer:ctx.bHalfB offset:0 atIndex:1];
            [enc setBuffer:ctx.bColor offset:0 atIndex:2];
            [enc setBuffer:ctx.bAlbedo offset:0 atIndex:3];
            [enc setBuffer:ctx.bNormal offset:0 atIndex:4];
            [enc setBuffer:ctx.bDirect offset:0 atIndex:5];
            [enc setBuffer:ctx.bIndirect offset:0 atIndex:6];
            [enc setBuffer:ctx.bSpec offset:0 atIndex:7];
            [enc setBuffer:ctx.bDepth offset:0 atIndex:8];
            [enc setBuffer:ctx.bPrimId offset:0 atIndex:9];
            [enc setBuffer:ctx.bLines offset:0 atIndex:10];
            [enc setBuffer:ctx.bOut offset:0 atIndex:11];
            [enc setBytes:&uniforms length:sizeof(uniforms) atIndex:12];
            dispatch2D(enc, ctx.comicHalftone, uniforms.width, uniforms.height);
            break;
        }
        case FrameStyleMode::kCel:
        case FrameStyleMode::kLigneClaire:
        {
            [enc setBuffer:ctx.bColor offset:0 atIndex:0];
            [enc setBuffer:ctx.bAlbedo offset:0 atIndex:1];
            [enc setBuffer:ctx.bNormal offset:0 atIndex:2];
            [enc setBuffer:ctx.bDirect offset:0 atIndex:3];
            [enc setBuffer:ctx.bIndirect offset:0 atIndex:4];
            [enc setBuffer:ctx.bSpec offset:0 atIndex:5];
            [enc setBuffer:ctx.bDepth offset:0 atIndex:6];
            [enc setBuffer:ctx.bPrimId offset:0 atIndex:7];
            [enc setBuffer:ctx.bLines offset:0 atIndex:8];
            [enc setBuffer:ctx.bOut offset:0 atIndex:9];
            [enc setBytes:&uniforms length:sizeof(uniforms) atIndex:10];
            dispatch2D(enc, settings.mode == FrameStyleMode::kCel ? ctx.celShade : ctx.ligneClaire,
                       uniforms.width, uniforms.height);
            break;
        }
        case FrameStyleMode::kHatching:
        {
            encodeRelightAndTensor();
            [enc setBuffer:ctx.bHalfA offset:0 atIndex:0];
            [enc setBuffer:ctx.bHalfB offset:0 atIndex:1];
            [enc setBuffer:ctx.bDepth offset:0 atIndex:2];
            [enc setBuffer:ctx.bNormal offset:0 atIndex:3];
            [enc setBuffer:ctx.bPrimId offset:0 atIndex:4];
            [enc setBuffer:ctx.bLines offset:0 atIndex:5];
            [enc setBuffer:ctx.bOut offset:0 atIndex:6];
            [enc setBytes:&uniforms length:sizeof(uniforms) atIndex:7];
            const HatchingUniforms hatching = hatchingUniforms(settings.hatching);
            [enc setBytes:&hatching length:sizeof(hatching) atIndex:8];
            dispatch2D(enc, ctx.hatchingShade, uniforms.width, uniforms.height);
            break;
        }
        case FrameStyleMode::kPixel:
        {
            [enc setBuffer:ctx.bColor offset:0 atIndex:0];
            [enc setBuffer:ctx.bDepth offset:0 atIndex:1];
            [enc setBuffer:ctx.bPrimId offset:0 atIndex:2];
            [enc setBuffer:ctx.bLines offset:0 atIndex:3];
            [enc setBuffer:ctx.bOut offset:0 atIndex:4];
            [enc setBytes:&uniforms length:sizeof(uniforms) atIndex:5];
            const std::vector<pxr::GfVec3f> palette = pixelPalette(settings.pixel, buffers.color);
            const PixelUniforms pixel = pixelUniforms(settings.pixel, palette);
            [enc setBytes:&pixel length:sizeof(pixel) atIndex:6];
            // Never empty: Metal wants something there even if there is no palette.
            const std::vector<PixelColor> colors = paletteColors(palette);
            [enc setBuffer:[ctx.device newBufferWithBytes:colors.data()
                                                   length:colors.size() * sizeof(PixelColor)
                                                  options:MTLResourceStorageModeShared]
                    offset:0
                   atIndex:7];
            dispatch2D(enc, ctx.pixelDither, uniforms.width, uniforms.height);
            break;
        }
        case FrameStyleMode::kStylit:
        {
            std::string slErr;
            if (!ensureStylitSource(ctx, settings, resourceDir, enc, &slErr))
            {
                [enc endEncoding];
                result.error = slErr;
                return result;
            }

            // Compute target pyramid dimensions (stop downsampling before short side drops below 24 px)
            std::array<uint32_t, kStylitMaxLevels> tw{}, th{};
            int numLevels = 1;
            tw[0] = uniforms.width;
            th[0] = uniforms.height;
            for (int l = 1; l < kStylitMaxLevels; ++l)
            {
                uint32_t nw = tw[size_t(l - 1)] / 2;
                uint32_t nh = th[size_t(l - 1)] / 2;
                if (nw < 24 || nh < 24)
                    break;
                tw[size_t(l)] = nw;
                th[size_t(l)] = nh;
                numLevels = l + 1;
            }
            for (int l = 0; l < numLevels; ++l)
                ensureStylitTargetLevel(ctx, l, size_t(tw[size_t(l)]) * size_t(th[size_t(l)]));

            StylitPrepUniforms prep{};
            prep.width = uniforms.width;
            prep.height = uniforms.height;
            prep.hasLpes = uniforms.hasLpes;
            prep.seed = settings.seed;
            prep.colorPreserve = std::clamp(settings.stylitColorPreserve, 0.0f, 1.0f);
            prep.lineMix = uniforms.lineMix;
            prep.hasLines = uniforms.hasLines;

            // 1. Build target guides at level 0
            [enc setBuffer:ctx.bColor offset:0 atIndex:0];
            [enc setBuffer:ctx.bAlbedo offset:0 atIndex:1];
            [enc setBuffer:ctx.bNormal offset:0 atIndex:2];
            [enc setBuffer:ctx.bDirect offset:0 atIndex:3];
            [enc setBuffer:ctx.bIndirect offset:0 atIndex:4];
            [enc setBuffer:ctx.bSpec offset:0 atIndex:5];
            [enc setBuffer:ctx.bPrimId offset:0 atIndex:6];
            [enc setBuffer:ctx.slTgtG0[0] offset:0 atIndex:7];
            [enc setBuffer:ctx.slTgtG1[0] offset:0 atIndex:8];
            [enc setBytes:&prep length:sizeof(prep) atIndex:9];
            dispatch2D(enc, ctx.slTargetGuides, tw[0], th[0]);

            // 2. Build target guide pyramid
            for (int l = 1; l < numLevels; ++l)
            {
                uint32_t dims[4] = {tw[size_t(l - 1)], th[size_t(l - 1)], tw[size_t(l)], th[size_t(l)]};
                [enc setBuffer:ctx.slTgtG0[size_t(l - 1)] offset:0 atIndex:0];
                [enc setBuffer:ctx.slTgtG0[size_t(l)] offset:0 atIndex:1];
                [enc setBytes:dims length:sizeof(dims) atIndex:2];
                dispatch2D(enc, ctx.slDownHalf4, tw[size_t(l)], th[size_t(l)]);

                int32_t strictMask = 0;
                [enc setBuffer:ctx.slTgtG1[size_t(l - 1)] offset:0 atIndex:0];
                [enc setBuffer:ctx.slTgtG1[size_t(l)] offset:0 atIndex:1];
                [enc setBytes:dims length:sizeof(dims) atIndex:2];
                [enc setBytes:&strictMask length:sizeof(strictMask) atIndex:3];
                dispatch2D(enc, ctx.slDownG1, tw[size_t(l)], th[size_t(l)]);
            }

            // 3. Coarse-to-fine Guided PatchMatch + Uniformity + Error-Weighted Voting
            const StylitSrcPyramid& sp = ctx.slSrc;
            id<MTLBuffer> prevSynthOut = nil;

            for (int l = numLevels - 1; l >= 0; --l)
            {
                const size_t sl = size_t(l);
                const size_t srcLvl = size_t(std::min(l, sp.numLevels - 1));
                const uint32_t curTW = tw[sl], curTH = th[sl];
                const uint32_t curSW = sp.w[srcLvl], curSH = sp.h[srcLvl];

                id<MTLBuffer> synthCur = ctx.slTgtSynthA[sl];
                id<MTLBuffer> synthNext = ctx.slTgtSynthB[sl];

                StylitLevelUniforms lu{};
                lu.tgtW = curTW;
                lu.tgtH = curTH;
                lu.srcW = curSW;
                lu.srcH = curSH;
                lu.uniformity = std::clamp(settings.stylitUniformity, 0.0f, 2.0f);
                lu.styleWeight = std::clamp(settings.stylitStyleWeight, 0.0f, 2.0f);
                lu.seed = settings.seed + l * 101;

                if (l == numLevels - 1)
                {
                    [enc setBuffer:ctx.slTgtG0[sl] offset:0 atIndex:0];
                    [enc setBuffer:ctx.slTgtG1[sl] offset:0 atIndex:1];
                    [enc setBuffer:sp.g0[srcLvl] offset:0 atIndex:2];
                    [enc setBuffer:sp.g1[srcLvl] offset:0 atIndex:3];
                    [enc setBuffer:sp.style[srcLvl] offset:0 atIndex:4];
                    [enc setBuffer:ctx.slTgtNnf[sl] offset:0 atIndex:5];
                    [enc setBuffer:synthCur offset:0 atIndex:6];
                    [enc setBytes:&lu length:sizeof(lu) atIndex:7];
                    dispatch2D(enc, ctx.slInitNnf, curTW, curTH);
                }
                else
                {
                    const size_t prevSl = size_t(l + 1);
                    const size_t prevSrcLvl = size_t(std::min(l + 1, sp.numLevels - 1));
                    lu.prevTgtW = tw[prevSl];
                    lu.prevTgtH = th[prevSl];
                    lu.prevSrcW = sp.w[prevSrcLvl];
                    lu.prevSrcH = sp.h[prevSrcLvl];

                    uint32_t upDims[4] = {tw[prevSl], th[prevSl], curTW, curTH};
                    [enc setBuffer:prevSynthOut offset:0 atIndex:0];
                    [enc setBuffer:synthCur offset:0 atIndex:1];
                    [enc setBytes:upDims length:sizeof(upDims) atIndex:2];
                    dispatch2D(enc, ctx.slUpHalf4, curTW, curTH);

                    [enc setBuffer:ctx.slTgtNnf[prevSl] offset:0 atIndex:0];
                    [enc setBuffer:ctx.slTgtG0[sl] offset:0 atIndex:1];
                    [enc setBuffer:ctx.slTgtG1[sl] offset:0 atIndex:2];
                    [enc setBuffer:synthCur offset:0 atIndex:3];
                    [enc setBuffer:sp.g0[srcLvl] offset:0 atIndex:4];
                    [enc setBuffer:sp.g1[srcLvl] offset:0 atIndex:5];
                    [enc setBuffer:sp.style[srcLvl] offset:0 atIndex:6];
                    [enc setBuffer:ctx.slTgtNnf[sl] offset:0 atIndex:7];
                    [enc setBytes:&lu length:sizeof(lu) atIndex:8];
                    dispatch2D(enc, ctx.slUpNnf, curTW, curTH);
                }

                // Iteration schedule: snappy for interactive preview, richly converged for final renders.
                const int emIters = settings.stylitPreview ? (l >= 2 ? 3 : (l == 1 ? 2 : 1))
                                                           : (l >= 2 ? 4 : 3);
                const int pmSweeps = settings.stylitPreview ? 1 : 2;

                const uint32_t totalSrc = curSW * curSH;
                const uint32_t srcSz[2] = {curSW, curSH};

                for (int it = 0; it < emIters; ++it)
                {
                    lu.iter = it;
                    lu.isFirstIter = (l == numLevels - 1 && it == 0) ? 1 : 0;

                    // Update source occurrence histogram & 3x3 smoothed uniformity map
                    [enc setBuffer:sp.occ offset:0 atIndex:0];
                    [enc setBuffer:sp.counts offset:0 atIndex:1];
                    [enc setBytes:&totalSrc length:sizeof(totalSrc) atIndex:2];
                    dispatch1D(enc, ctx.slClearOcc, totalSrc);

                    [enc setBuffer:sp.g1[srcLvl] offset:0 atIndex:0];
                    [enc setBuffer:sp.counts offset:0 atIndex:1];
                    [enc setBytes:srcSz length:sizeof(srcSz) atIndex:2];
                    dispatch2D(enc, ctx.slCountValidSrc, curSW, curSH);

                    [enc setBuffer:ctx.slTgtNnf[sl] offset:0 atIndex:0];
                    [enc setBuffer:ctx.slTgtG1[sl] offset:0 atIndex:1];
                    [enc setBuffer:sp.occ offset:0 atIndex:2];
                    [enc setBuffer:sp.counts offset:0 atIndex:3];
                    [enc setBytes:&lu length:sizeof(lu) atIndex:4];
                    dispatch2D(enc, ctx.slCountOcc, curTW, curTH);

                    [enc setBuffer:sp.occ offset:0 atIndex:0];
                    [enc setBuffer:sp.counts offset:0 atIndex:1];
                    [enc setBuffer:sp.occBlur offset:0 atIndex:2];
                    [enc setBytes:srcSz length:sizeof(srcSz) atIndex:3];
                    dispatch2D(enc, ctx.slBlurOcc, curSW, curSH);

                    // Red-black checkerboard PatchMatch sweeps
                    for (int sw = 0; sw < pmSweeps; ++sw)
                    {
                        for (int parity = 0; parity <= 1; ++parity)
                        {
                            lu.iter = it * pmSweeps + sw;
                            lu.parity = parity;
                            [enc setBuffer:ctx.slTgtG0[sl] offset:0 atIndex:0];
                            [enc setBuffer:ctx.slTgtG1[sl] offset:0 atIndex:1];
                            [enc setBuffer:synthCur offset:0 atIndex:2];
                            [enc setBuffer:sp.g0[srcLvl] offset:0 atIndex:3];
                            [enc setBuffer:sp.g1[srcLvl] offset:0 atIndex:4];
                            [enc setBuffer:sp.style[srcLvl] offset:0 atIndex:5];
                            [enc setBuffer:sp.occBlur offset:0 atIndex:6];
                            [enc setBuffer:ctx.slTgtNnf[sl] offset:0 atIndex:7];
                            [enc setBytes:&lu length:sizeof(lu) atIndex:8];
                            dispatch2D(enc, ctx.slPatchMatch, curTW, curTH);
                        }
                    }

                    // Error-weighted patch voting (tight 3x3 on final finest pass for crisp brushstrokes!)
                    lu._pad0 = (l == 0 && it == emIters - 1) ? 1 : 0;
                    [enc setBuffer:ctx.slTgtNnf[sl] offset:0 atIndex:0];
                    [enc setBuffer:ctx.slTgtG1[sl] offset:0 atIndex:1];
                    [enc setBuffer:sp.style[srcLvl] offset:0 atIndex:2];
                    [enc setBuffer:synthNext offset:0 atIndex:3];
                    [enc setBytes:&lu length:sizeof(lu) atIndex:4];
                    dispatch2D(enc, ctx.slVote, curTW, curTH);

                    std::swap(synthCur, synthNext);
                }

                prevSynthOut = synthCur;
            }

            // 4. Finalize: OKLab scene color preservation + fused line compositing
            [enc setBuffer:prevSynthOut offset:0 atIndex:0];
            [enc setBuffer:ctx.slTgtG0[0] offset:0 atIndex:1];
            [enc setBuffer:ctx.bColor offset:0 atIndex:2];
            [enc setBuffer:ctx.bAlbedo offset:0 atIndex:3];
            [enc setBuffer:ctx.bLines offset:0 atIndex:4];
            [enc setBuffer:ctx.bOut offset:0 atIndex:5];
            [enc setBytes:&prep length:sizeof(prep) atIndex:6];
            dispatch2D(enc, ctx.slFinalize, uniforms.width, uniforms.height);
            break;
        }
        case FrameStyleMode::kGouache:
        case FrameStyleMode::kOil:
        case FrameStyleMode::kPainterly:
        default:
        {
            encodeRelightAndTensor();
            [enc setBuffer:ctx.bHalfA offset:0 atIndex:0];
            [enc setBuffer:ctx.bHalfB offset:0 atIndex:1];
            [enc setBuffer:ctx.bPrimId offset:0 atIndex:2];
            [enc setBuffer:ctx.bLines offset:0 atIndex:3];
            [enc setBuffer:ctx.bOut offset:0 atIndex:4];
            [enc setBytes:&uniforms length:sizeof(uniforms) atIndex:5];
            id<MTLComputePipelineState> pso = settings.mode == FrameStyleMode::kGouache ? ctx.gouacheFinish
                                              : settings.mode == FrameStyleMode::kOil   ? ctx.oilImpasto
                                                                                        : ctx.paintKuwahara;
            dispatch2D(enc, pso, uniforms.width, uniforms.height);
            break;
        }
        }
        [enc endEncoding];

        [cmd commit];
        [cmd waitUntilCompleted];
        if (cmd.status == MTLCommandBufferStatusError)
        {
            result.error = cmd.error ? [[cmd.error localizedDescription] UTF8String] : "Metal command buffer failed";
            return result;
        }

        result.color.resize(pixels * 4);
        std::memcpy(result.color.data(), [ctx.bOut contents], rgbaBytes);
        result.ok = true;
    }
    return result;
}

}  // namespace usdcc_npr
