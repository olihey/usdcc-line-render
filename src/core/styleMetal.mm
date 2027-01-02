#include "core/styleMetal.h"

#include "core/styleProgram.h"

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <vector>

namespace usdcc_npr {

namespace {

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

class MetalBuffer : public DeviceBuffer
{
public:
    explicit MetalBuffer(id<MTLBuffer> buffer) : _buffer(buffer) {}
    void write(const void* from, size_t bytes) override { std::memcpy([_buffer contents], from, bytes); }
    void read(void* to, size_t bytes) const override { std::memcpy(to, [_buffer contents], bytes); }
    id<MTLBuffer> get() const { return _buffer; }

private:
    id<MTLBuffer> _buffer = nil;
};

class MetalDevice : public StyleDevice
{
public:
    // The error is empty if the device can be used.
    MetalDevice(const std::string& resourceDir, std::string* error)
    {
        _device = MTLCreateSystemDefaultDevice();
        if (!_device)
        {
            *error = "No Metal device available";
            return;
        }
        _queue = [_device newCommandQueue];
        std::string reason;
        id<MTLLibrary> library = loadLibrary(_device, resourceDir, &reason);
        if (!library)
        {
            *error = reason.empty() ? "Metal stylizer failed to initialize" : reason;
            return;
        }
        for (size_t i = 0; i < kStyleKernelCount; ++i)
        {
            id<MTLFunction> function =
                [library newFunctionWithName:[NSString stringWithUTF8String:kStyleKernelNames[i]]];
            if (!function)
            {
                *error = std::string("Metal function not found: ") + kStyleKernelNames[i];
                return;
            }
            NSError* nsError = nil;
            _pipelines[i] = [_device newComputePipelineStateWithFunction:function error:&nsError];
            if (!_pipelines[i])
            {
                *error = nsError ? [[nsError localizedDescription] UTF8String] : "Failed to create Metal pipeline";
                return;
            }
        }
    }

    DeviceBufferPtr allocate(size_t bytes, bool isShared) override
    {
        const MTLResourceOptions options = isShared ? MTLResourceStorageModeShared : MTLResourceStorageModePrivate;
        return std::make_shared<MetalBuffer>([_device newBufferWithLength:std::max<size_t>(bytes, 16)
                                                                  options:options]);
    }

    size_t half4Size() const override { return 8; }

    bool begin(const std::function<bool()>&, std::string* error) override
    {
        _commands = [_queue commandBuffer];
        if (!_commands)
        {
            *error = "Failed to create Metal command buffer";
            return false;
        }
        _encoder = [_commands computeCommandEncoder];
        return true;
    }

    void run(StyleKernel kernel, uint32_t width, uint32_t height,
             std::initializer_list<KernelArgument> arguments) override
    {
        NSUInteger index = 0;
        for (const KernelArgument& argument : arguments)
        {
            if (argument.buffer)
                [_encoder setBuffer:static_cast<const MetalBuffer*>(argument.buffer)->get() offset:0 atIndex:index];
            else
                [_encoder setBytes:argument.bytes length:argument.size atIndex:index];
            ++index;
        }
        id<MTLComputePipelineState> pipeline = _pipelines[size_t(kernel)];
        [_encoder setComputePipelineState:pipeline];
        // Groups of squares, or long ones for a single row.
        const NSUInteger most = pipeline.maxTotalThreadsPerThreadgroup;
        NSUInteger groupWidth = std::min<NSUInteger>(most, 256), groupHeight = 1;
        if (height > 1)
        {
            groupWidth = std::max<NSUInteger>(std::min<NSUInteger>(pipeline.threadExecutionWidth, 16), 1);
            groupHeight = std::max<NSUInteger>(std::min<NSUInteger>(most / groupWidth, 16), 1);
        }
        [_encoder dispatchThreads:MTLSizeMake(width, height, 1)
            threadsPerThreadgroup:MTLSizeMake(groupWidth, groupHeight, 1)];
    }

    bool finish(std::string* error) override
    {
        [_encoder endEncoding];
        [_commands commit];
        [_commands waitUntilCompleted];
        const bool isDone = _commands.status != MTLCommandBufferStatusError;
        if (!isDone)
            *error = _commands.error ? [[_commands.error localizedDescription] UTF8String]
                                     : "Metal command buffer failed";
        _encoder = nil;
        _commands = nil;
        return isDone;
    }

private:
    id<MTLDevice> _device = nil;
    id<MTLCommandQueue> _queue = nil;
    std::array<id<MTLComputePipelineState>, kStyleKernelCount> _pipelines{};
    id<MTLCommandBuffer> _commands = nil;
    id<MTLComputeCommandEncoder> _encoder = nil;
};

}  // namespace

bool metalStyleAvailable()
{
    @autoreleasepool
    {
        return MTLCreateSystemDefaultDevice() != nil;
    }
}

StylizedResult stylizeFrameMetal(const StyleBuffers& buffers, const FrameStyleSettings& settings,
                                 const std::string& resourceDir, bool compositeLines,
                                 const std::function<bool()>& cancelled)
{
    @autoreleasepool
    {
        static std::once_flag once;
        static std::unique_ptr<StyleProgram> program;
        static std::string error;
        std::call_once(once, [&] {
            auto device = std::make_unique<MetalDevice>(resourceDir, &error);
            if (error.empty())
                program = std::make_unique<StyleProgram>(std::move(device));
        });
        if (program)
            return program->stylize(buffers, settings, resourceDir, compositeLines, cancelled);
        StylizedResult result;
        result.width = buffers.width;
        result.height = buffers.height;
        result.error = error;
        return result;
    }
}

}  // namespace usdcc_npr
