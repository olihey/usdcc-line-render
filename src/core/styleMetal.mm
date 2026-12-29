#include "core/styleMetal.h"

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>

namespace usdcc_npr {

namespace {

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

    std::vector<std::string> srcPaths;
    if (!resourceDir.empty())
        srcPaths.push_back(resourceDir + "/styleKernels.metal");
#ifdef USDCC_NPR_STYLE_METAL_SOURCE_PATH
    srcPaths.push_back(USDCC_NPR_STYLE_METAL_SOURCE_PATH);
#endif
    for (const std::string& path : srcPaths)
    {
        std::ifstream f(path);
        if (!f)
            continue;
        std::ostringstream ss;
        ss << f.rdbuf();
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
        ctx.ok = ctx.wcPrep && ctx.wcWashSep && ctx.wcBleed && ctx.wcFinish && ctx.paintRelight && ctx.paintTensor &&
                 ctx.paintTensorBlur && ctx.paintKuwahara && ctx.comicHalftone && ctx.celShade && ctx.ligneClaire &&
                 ctx.gouacheFinish && ctx.oilImpasto && ctx.sumieFinish && ctx.hatchingShade && ctx.woodblockFinish &&
                 ctx.pastelFinish && ctx.pixelDither;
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

bool hasNonZeroEnergy(const std::vector<float>& v)
{
    const size_t step = std::max<size_t>(v.size() / 4096, 1);
    for (size_t i = 0; i < v.size(); i += step)
        if (v[i] > 1e-5f)
            return true;
    return false;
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
            uploadToPool(ctx.bDepth, buffers.depth, f1Bytes);
            uploadToPool(ctx.bNormal, buffers.normal, rgbBytes);
            uploadToPool(ctx.bPrimId, buffers.primId, i1Bytes);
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
            dispatch2D(enc, ctx.pixelDither, uniforms.width, uniforms.height);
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
