#include "core/styleCpu.h"

#include "core/metalOnCpu.h"
#include "core/styleDevice.h"
#include "core/styleProgram.h"
#include "core/styleUniforms.h"

#include <pxr/base/work/loops.h>

#include <atomic>
#include <cstddef>
#include <cstring>
#include <memory>
#include <tuple>
#include <utility>

// The kernels as C++. They are in the namespace of the functions in metalOnCpu.h, so that none of the C library's
// takes the place of one.
#define kernel static
#define device
#define constant const
#define thread
#define buffer(index)
#define thread_position_in_grid
namespace usdcc_npr {
namespace kernels {
#include "core/styleKernels.metal"
#include "core/stylitKernels.metal"
}  // namespace kernels
}  // namespace usdcc_npr
#undef kernel
#undef device
#undef constant
#undef thread
#undef buffer
#undef thread_position_in_grid

using namespace pxr;

namespace usdcc_npr {

static_assert(sizeof(kernels::StyleUniforms) == sizeof(StyleUniforms));
static_assert(sizeof(kernels::HatchingUniforms) == sizeof(HatchingUniforms));
static_assert(sizeof(kernels::PixelUniforms) == sizeof(PixelUniforms));
static_assert(sizeof(kernels::PixelColor) == sizeof(PixelColor));
static_assert(sizeof(kernels::StylitPrepUniforms) == sizeof(StylitPrepUniforms));
static_assert(sizeof(kernels::StylitLevelUniforms) == sizeof(StylitLevelUniforms));

namespace {

class CpuBuffer : public DeviceBuffer
{
public:
    explicit CpuBuffer(size_t bytes) : _blocks(new Block[(bytes + sizeof(Block) - 1) / sizeof(Block)]()) {}
    void* data() const override { return _blocks.get(); }

private:
    struct alignas(16) Block
    {
        unsigned char bytes[16];
    };
    std::unique_ptr<Block[]> _blocks;
};

void* addressOf(const KernelArgument& argument)
{
    return argument.buffer ? argument.buffer->data() : const_cast<void*>(argument.bytes);
}

// An argument as the kernel has it: a pointer to a buffer, or a reference to a value.
template <class T>
T argumentAs(const KernelArgument& argument)
{
    if constexpr (std::is_pointer_v<T>)
        return static_cast<T>(addressOf(argument));
    else
        return *static_cast<std::remove_reference_t<T>*>(addressOf(argument));
}

using RowFunction = void (*)(const KernelArgument* arguments, uint32_t y, uint32_t width);

// Runs a kernel for each point of a row. Its last parameter is the point, and the others are the arguments.
template <auto Kernel>
struct Row;
template <class... Parameters, void (*Kernel)(Parameters...)>
struct Row<Kernel>
{
    using Types = std::tuple<Parameters...>;
    static constexpr size_t kCount = sizeof...(Parameters) - 1;
    using Point = std::tuple_element_t<kCount, Types>;

    static void run(const KernelArgument* arguments, uint32_t y, uint32_t width)
    {
        _run(arguments, y, width, std::make_index_sequence<kCount>());
    }

private:
    template <size_t... I>
    static void _run(const KernelArgument* arguments, uint32_t y, uint32_t width, std::index_sequence<I...>)
    {
        const std::tuple<std::tuple_element_t<I, Types>...> given(
            argumentAs<std::tuple_element_t<I, Types>>(arguments[I])...);
        for (uint32_t x = 0; x < width; ++x)
        {
            if constexpr (std::is_same_v<Point, kernels::uint2>)
                Kernel(std::get<I>(given)..., kernels::uint2(x, y));
            else
                Kernel(std::get<I>(given)..., x);
        }
    }
};

struct CpuKernel
{
    RowFunction run;
    size_t arguments;
};

constexpr CpuKernel kKernels[] = {
#define USDCC_NPR_KERNEL(name) {Row<&kernels::name>::run, Row<&kernels::name>::kCount},
    USDCC_NPR_STYLE_KERNELS(USDCC_NPR_KERNEL)
#undef USDCC_NPR_KERNEL
};

class CpuDevice : public StyleDevice
{
public:
    DeviceBufferPtr allocate(size_t bytes, bool) override { return std::make_shared<CpuBuffer>(bytes); }

    size_t half4Size() const override { return sizeof(kernels::half4); }

    bool begin(const std::function<bool()>& cancelled, std::string*) override
    {
        _cancelled = cancelled;
        _isStopped = false;
        return true;
    }

    void run(StyleKernel kernel, uint32_t width, uint32_t height,
             std::initializer_list<KernelArgument> arguments) override
    {
        const CpuKernel& with = kKernels[size_t(kernel)];
        if (!TF_VERIFY(arguments.size() == with.arguments, "%s", kStyleKernelNames[size_t(kernel)]))
            _isStopped = true;
        WorkParallelForN(size_t(height), [&](size_t begin, size_t end) {
            for (size_t y = begin; y < end; ++y)
            {
                if (_isStopped || (_cancelled && _cancelled()))
                {
                    _isStopped = true;
                    return;
                }
                with.run(arguments.begin(), uint32_t(y), width);
            }
        });
    }

    bool finish(std::string* error) override
    {
        _cancelled = {};
        if (_isStopped)
            *error = "Cancelled";
        return !_isStopped;
    }

private:
    std::function<bool()> _cancelled;
    std::atomic<bool> _isStopped{false};
};

}  // namespace

StylizedResult stylizeFrameCpu(const StyleBuffers& buffers, const FrameStyleSettings& settings,
                               const std::string& resourceDir, bool compositeLines,
                               const std::function<bool()>& cancelled)
{
    static StyleProgram program(std::make_unique<CpuDevice>());
    return program.stylize(buffers, settings, resourceDir, compositeLines, cancelled);
}

}  // namespace usdcc_npr
