#include "core/styleCuda.h"

#include "core/styleDevice.h"
#include "core/styleProgram.h"

#include <cuda.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <array>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <vector>

namespace usdcc_npr {

namespace {

// What is used of the driver. It is loaded when it is first wanted and not linked, as the plugin has to load on machines
// without one. Names are those that cuda.h makes of them: cuMemAlloc is cuMemAlloc_v2.
#define USDCC_NPR_CUDA_FUNCTIONS(X)                                                                                    \
    X(cuInit)                                                                                                          \
    X(cuDriverGetVersion)                                                                                              \
    X(cuGetErrorName)                                                                                                  \
    X(cuDeviceGet)                                                                                                     \
    X(cuDeviceGetAttribute)                                                                                            \
    X(cuDeviceGetCount)                                                                                                \
    X(cuDevicePrimaryCtxRetain)                                                                                        \
    X(cuCtxPushCurrent)                                                                                                \
    X(cuCtxPopCurrent)                                                                                                 \
    X(cuModuleLoadData)                                                                                                \
    X(cuModuleGetFunction)                                                                                             \
    X(cuStreamCreate)                                                                                                  \
    X(cuStreamSynchronize)                                                                                             \
    X(cuMemAlloc)                                                                                                      \
    X(cuMemFree)                                                                                                       \
    X(cuMemsetD8Async)                                                                                                 \
    X(cuMemcpyHtoDAsync)                                                                                               \
    X(cuMemcpyDtoHAsync)                                                                                               \
    X(cuLaunchKernel)

struct Driver
{
#define USDCC_NPR_DECLARE(name) decltype(&::name) name = nullptr;
    USDCC_NPR_CUDA_FUNCTIONS(USDCC_NPR_DECLARE)
#undef USDCC_NPR_DECLARE

    bool isThere = false;
    // A function that it has not, as an old one.
    std::string missing;

    Driver()
    {
#ifdef _WIN32
        const HMODULE library = LoadLibraryA("nvcuda.dll");
        const auto find = [&](const char* name) { return reinterpret_cast<void*>(GetProcAddress(library, name)); };
#else
        void* const library = dlopen("libcuda.so.1", RTLD_NOW | RTLD_LOCAL);
        const auto find = [&](const char* name) { return dlsym(library, name); };
#endif
        isThere = library != nullptr;
        if (!isThere)
            return;
        // Two macros, so that the name is the one that cuda.h makes of it.
#define USDCC_NPR_NAME(name) #name
#define USDCC_NPR_FIND(name)                                                                                           \
    name = reinterpret_cast<decltype(name)>(find(USDCC_NPR_NAME(name)));                                               \
    if (!name)                                                                                                         \
        missing = USDCC_NPR_NAME(name);
        USDCC_NPR_CUDA_FUNCTIONS(USDCC_NPR_FIND)
#undef USDCC_NPR_FIND
#undef USDCC_NPR_NAME
    }
};

const Driver& driver()
{
    static const Driver loaded;
    return loaded;
}

std::string errorText(const char* what, CUresult result)
{
    const char* name = nullptr;
    driver().cuGetErrorName(result, &name);
    return std::string("CUDA: ") + what + ": " + (name ? name : std::to_string(int(result)));
}

// The first GPU that the kernels are compiled for, which is also the one that usdcc Render takes. Or why there is none.
struct Gpu
{
    bool isUsable = false;
    CUdevice device = 0;
    std::string why;
};

Gpu findGpu()
{
    Gpu gpu;
    const Driver& cuda = driver();
    if (!cuda.isThere)
        return gpu;
    if (!cuda.missing.empty())
    {
        gpu.why = "the NVIDIA driver is too old: it has no " + cuda.missing;
        return gpu;
    }
    int count = 0;
    const CUresult started = cuda.cuInit(0);
    if (started == CUDA_ERROR_NO_DEVICE)
        return gpu;
    if (started != CUDA_SUCCESS || cuda.cuDeviceGetCount(&count) != CUDA_SUCCESS)
    {
        gpu.why = errorText("cuInit", started);
        return gpu;
    }
    // A driver compiles the PTX of its own version of CUDA and of those before it.
    int version = 0;
    if (cuda.cuDriverGetVersion(&version) != CUDA_SUCCESS || version < CUDA_VERSION)
    {
        const auto text = [](int v) { return std::to_string(v / 1000) + "." + std::to_string(v % 1000 / 10); };
        gpu.why = "the NVIDIA driver is too old: it is for CUDA " + text(version) + ", and the kernels are for " +
                  text(CUDA_VERSION);
        return gpu;
    }
    for (int i = 0; i < count && !gpu.isUsable; ++i)
    {
        int major = 0, minor = 0;
        gpu.isUsable =
            cuda.cuDeviceGet(&gpu.device, i) == CUDA_SUCCESS &&
            cuda.cuDeviceGetAttribute(&major, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, gpu.device) ==
                CUDA_SUCCESS &&
            cuda.cuDeviceGetAttribute(&minor, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, gpu.device) ==
                CUDA_SUCCESS &&
            major * 10 + minor >= USDCC_NPR_CUDA_ARCH;
    }
    if (!gpu.isUsable && count > 0)
        gpu.why = "the NVIDIA GPU is too old for the kernels";
    return gpu;
}

const Gpu& gpu()
{
    static const Gpu found = findGpu();
    return found;
}

// Makes a context the thread's own for a while. A host or usdcc Render may have another one there.
class Current
{
public:
    explicit Current(CUcontext context) : _isPushed(driver().cuCtxPushCurrent(context) == CUDA_SUCCESS) {}
    ~Current()
    {
        CUcontext popped = nullptr;
        if (_isPushed)
            driver().cuCtxPopCurrent(&popped);
    }
    Current(const Current&) = delete;
    Current& operator=(const Current&) = delete;

private:
    bool _isPushed;
};

// What buffers need of their device.
struct Queue
{
    CUcontext context = nullptr;
    // Everything is in one stream, so that each step sees what those before it have made.
    CUstream stream = nullptr;
    // The first thing that went wrong since a frame was last asked for.
    std::string error;

    bool check(const char* what, CUresult result)
    {
        if (result != CUDA_SUCCESS && error.empty())
            error = errorText(what, result);
        return result == CUDA_SUCCESS;
    }
};

class CudaBuffer : public DeviceBuffer
{
public:
    CudaBuffer(Queue* queue, size_t bytes) : _queue(queue), _bytes(bytes) {}

    ~CudaBuffer() override
    {
        if (!_address)
            return;
        // Kernels may still use it.
        const Current current(_queue->context);
        driver().cuStreamSynchronize(_queue->stream);
        driver().cuMemFree(_address);
    }

    void write(const void* from, size_t bytes) override
    {
        const Current current(_queue->context);
        if (bytes == 0 || !address())
            return;
        _queue->check("cuMemcpyHtoD", driver().cuMemcpyHtoDAsync(_address, from, bytes, _queue->stream));
        _queue->check("cuStreamSynchronize", driver().cuStreamSynchronize(_queue->stream));
    }

    void read(void* to, size_t bytes) const override
    {
        const Current current(_queue->context);
        if (bytes == 0 || !_address)
            return;
        _queue->check("cuMemcpyDtoH", driver().cuMemcpyDtoHAsync(to, _address, bytes, _queue->stream));
        _queue->check("cuStreamSynchronize", driver().cuStreamSynchronize(_queue->stream));
    }

    // Takes the memory when it is first wanted: after a failure the next frame tries again. Zero if there is none.
    CUdeviceptr address() const
    {
        if (!_address && _queue->check("cuMemAlloc", driver().cuMemAlloc(&_address, _bytes)))
            _queue->check("cuMemsetD8", driver().cuMemsetD8Async(_address, 0, _bytes, _queue->stream));
        return _address;
    }

private:
    Queue* _queue;
    size_t _bytes;
    mutable CUdeviceptr _address = 0;
};

// The kernels as PTX, which the driver compiles for its GPU. It keeps that for the next time.
std::string readKernels(const std::string& resourceDir)
{
    std::vector<std::string> paths;
    if (!resourceDir.empty())
        paths.push_back(resourceDir + "/usdcc_npr_style.ptx");
    paths.push_back(USDCC_NPR_STYLE_PTX_PATH);
    for (const std::string& path : paths)
    {
        std::ifstream file(path, std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        if (!text.empty())
            return text;
    }
    return {};
}

class CudaDevice : public StyleDevice
{
public:
    // The error is empty if the device can be used.
    CudaDevice(const std::string& resourceDir, std::string* error)
    {
        *error = _start(resourceDir);
    }

    DeviceBufferPtr allocate(size_t bytes, bool) override { return std::make_shared<CudaBuffer>(&_queue, bytes); }

    // As floats, for the same numbers as on the CPU.
    size_t half4Size() const override { return 16; }

    bool begin(const std::function<bool()>& cancelled, std::string* error) override
    {
        _cancelled = cancelled;
        _isStopped = false;
        return _isFine(error);
    }

    void run(StyleKernel kernel, uint32_t width, uint32_t height,
             std::initializer_list<KernelArgument> arguments) override
    {
        _isStopped = _isStopped || (_cancelled && _cancelled());
        if (_isStopped || !_queue.error.empty())
            return;
        const Current current(_queue.context);
        alignas(USDCC_NPR_CUDA_ARGUMENT_SLOT) unsigned char block[USDCC_NPR_CUDA_ARGUMENT_BYTES] = {};
        size_t at = 0;
        for (const KernelArgument& argument : arguments)
        {
            const CUdeviceptr address =
                argument.buffer ? static_cast<const CudaBuffer*>(argument.buffer)->address() : 0;
            const size_t size = argument.buffer ? sizeof(address) : argument.size;
            // A kernel that writes to no memory would break the context for everyone.
            if ((argument.buffer && !address) || at + size > sizeof(block))
            {
                if (_queue.error.empty())
                    _queue.error = std::string("CUDA: the arguments of ") + kStyleKernelNames[size_t(kernel)];
                return;
            }
            std::memcpy(block + at, argument.buffer ? static_cast<const void*>(&address) : argument.bytes, size);
            at += (size + USDCC_NPR_CUDA_ARGUMENT_SLOT - 1) / USDCC_NPR_CUDA_ARGUMENT_SLOT *
                  USDCC_NPR_CUDA_ARGUMENT_SLOT;
        }
        void* parameters[] = {block, &width, &height};
        // Groups of squares, or long ones for a single row.
        const uint32_t groupWidth = height > 1 ? 16 : 256, groupHeight = height > 1 ? 16 : 1;
        _queue.check(kStyleKernelNames[size_t(kernel)],
                     driver().cuLaunchKernel(_functions[size_t(kernel)], (width + groupWidth - 1) / groupWidth,
                                             (height + groupHeight - 1) / groupHeight, 1, groupWidth, groupHeight, 1,
                                             0, _queue.stream, parameters, nullptr));
    }

    bool finish(std::string* error) override
    {
        _cancelled = {};
        {
            const Current current(_queue.context);
            _queue.check("the kernels", driver().cuStreamSynchronize(_queue.stream));
        }
        if (!_isFine(error))
            return false;
        if (_isStopped)
            *error = kCancelled;
        return !_isStopped;
    }

private:
    std::string _start(const std::string& resourceDir)
    {
        const Driver& cuda = driver();
        if (!gpu().isUsable)
            return gpu().why.empty() ? "there is no NVIDIA GPU" : gpu().why;
        if (!_queue.check("cuDevicePrimaryCtxRetain", cuda.cuDevicePrimaryCtxRetain(&_queue.context, gpu().device)))
            return _queue.error;
        const Current current(_queue.context);
        const std::string kernels = readKernels(resourceDir);
        if (kernels.empty())
            return "CUDA: the kernels are not there (usdcc_npr_style.ptx)";
        CUmodule module = nullptr;
        if (!_queue.check("cuStreamCreate", cuda.cuStreamCreate(&_queue.stream, CU_STREAM_DEFAULT)) ||
            !_queue.check("cuModuleLoadData", cuda.cuModuleLoadData(&module, kernels.c_str())))
            return _queue.error;
        for (size_t i = 0; i < kStyleKernelCount; ++i)
        {
            const std::string name = std::string(USDCC_NPR_CUDA_KERNEL_PREFIX) + kStyleKernelNames[i];
            if (!_queue.check(name.c_str(), cuda.cuModuleGetFunction(&_functions[i], module, name.c_str())))
                return _queue.error;
        }
        return {};
    }

    // Says an error once, so that the next frame can do better.
    bool _isFine(std::string* error)
    {
        if (_queue.error.empty())
            return true;
        *error = _queue.error;
        _queue.error.clear();
        return false;
    }

    Queue _queue;
    std::array<CUfunction, kStyleKernelCount> _functions{};
    std::function<bool()> _cancelled;
    bool _isStopped = false;
};

}  // namespace

bool cudaStyleAvailable(std::string* why)
{
    *why = gpu().why;
    return gpu().isUsable;
}

StylizedResult stylizeFrameCuda(const StyleBuffers& buffers, const FrameStyleSettings& settings,
                                const std::string& resourceDir, bool compositeLines,
                                const std::function<bool()>& cancelled)
{
    static std::once_flag once;
    // Never deleted: when the process ends, the driver may be gone before this.
    static StyleProgram* program = nullptr;
    static std::string error;
    std::call_once(once, [&] {
        auto device = std::make_unique<CudaDevice>(resourceDir, &error);
        if (error.empty())
            program = new StyleProgram(std::move(device));
    });
    if (program)
        return program->stylize(buffers, settings, resourceDir, compositeLines, cancelled);
    StylizedResult result;
    result.width = buffers.width;
    result.height = buffers.height;
    result.error = error;
    return result;
}

}  // namespace usdcc_npr
