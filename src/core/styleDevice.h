// What runs the kernels of the full-frame styles: a GPU, or the CPU. StyleProgram says which of them and in what order.
#pragma once

#include "core/styleKernelList.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <type_traits>

namespace usdcc_npr {

enum class StyleKernel
{
#define USDCC_NPR_KERNEL(name) name,
    USDCC_NPR_STYLE_KERNELS(USDCC_NPR_KERNEL)
#undef USDCC_NPR_KERNEL
};

inline constexpr const char* kStyleKernelNames[] = {
#define USDCC_NPR_KERNEL(name) #name,
    USDCC_NPR_STYLE_KERNELS(USDCC_NPR_KERNEL)
#undef USDCC_NPR_KERNEL
};
inline constexpr size_t kStyleKernelCount = sizeof(kStyleKernelNames) / sizeof(kStyleKernelNames[0]);

// Memory that kernels read and write.
class DeviceBuffer
{
public:
    virtual ~DeviceBuffer() = default;
    // From its start, and no more than it holds. Only for a shared one, and not while kernels run that use it.
    virtual void write(const void* from, size_t bytes) = 0;
    virtual void read(void* to, size_t bytes) const = 0;
};
using DeviceBufferPtr = std::shared_ptr<DeviceBuffer>;

// One argument of a kernel: a buffer, or a value that is copied.
struct KernelArgument
{
    KernelArgument(const DeviceBufferPtr& of) : buffer(of.get()) {}
    template <class T, class = std::enable_if_t<std::is_trivially_copyable_v<T>>>
    KernelArgument(const T& value) : bytes(&value), size(sizeof(T))
    {
    }

    const DeviceBuffer* buffer = nullptr;
    const void* bytes = nullptr;
    size_t size = 0;
};

class StyleDevice
{
public:
    static constexpr const char* kCancelled = "Cancelled";

    virtual ~StyleDevice() = default;

    // Zeros. One that is not shared is for kernels alone. What fails here is said by the next begin() or finish().
    virtual DeviceBufferPtr allocate(size_t bytes, bool isShared) = 0;
    // How many bytes four numbers of the kernels' type `half` take: 8, or 16 where they are kept as floats.
    virtual size_t half4Size() const = 0;

    // The kernels of a frame are run between these two, and their results are there after finish(). Once `cancelled`
    // says so the rest may be left out, and finish() is false with kCancelled for an error.
    virtual bool begin(const std::function<bool()>& cancelled, std::string* error) = 0;
    // Runs a kernel for each point of a grid. The arguments are in the order of its buffer indices.
    virtual void run(StyleKernel kernel, uint32_t width, uint32_t height,
                     std::initializer_list<KernelArgument> arguments) = 0;
    virtual bool finish(std::string* error) = 0;
};

}  // namespace usdcc_npr
