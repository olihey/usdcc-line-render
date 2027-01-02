// The kernels of the full-frame styles as CUDA. NVRTC compiles this (cmake/UsdccNprCuda.cmake), and styleCuda.cpp runs
// it.
#include "core/styleKernelList.h"
#include "core/styleKernelsAsCpp.h"

namespace usdcc_npr {
namespace {

struct Arguments
{
    alignas(USDCC_NPR_CUDA_ARGUMENT_SLOT) unsigned char bytes[USDCC_NPR_CUDA_ARGUMENT_BYTES];
};

template <class T>
struct Value
{
    using Type = T;
};
template <class T>
struct Value<const T&>
{
    using Type = T;
};

inline void setPoint(kernels::uint2& point, unsigned int x, unsigned int y) { point = kernels::uint2(x, y); }
inline void setPoint(unsigned int& point, unsigned int x, unsigned int) { point = x; }

// Takes the arguments of a kernel from a block, by the types of its parameters. The last of them is the point.
template <auto Kernel, size_t At, class First, class... Rest>
struct Call
{
    template <class... Given>
    static void run(const Arguments& arguments, unsigned int x, unsigned int y, Given&... given)
    {
        if constexpr (sizeof...(Rest) == 0)
        {
            First point;
            setPoint(point, x, y);
            Kernel(given..., point);
        }
        else
        {
            using Type = typename Value<First>::Type;
            constexpr size_t kSlot = USDCC_NPR_CUDA_ARGUMENT_SLOT;
            constexpr size_t kNext = At + (sizeof(Type) + kSlot - 1) / kSlot * kSlot;
            static_assert(kNext <= USDCC_NPR_CUDA_ARGUMENT_BYTES);
            const Type& value = *reinterpret_cast<const Type*>(arguments.bytes + At);
            Call<Kernel, kNext, Rest...>::run(arguments, x, y, given..., value);
        }
    }
};

template <auto Kernel>
struct Launch;
template <class... Parameters, void (*Kernel)(Parameters...)>
struct Launch<Kernel> : Call<Kernel, 0, Parameters...>
{
};

}  // namespace

#define USDCC_NPR_KERNEL(name)                                                                                         \
    extern "C" __global__ void usdcc_npr_##name(__grid_constant__ const Arguments arguments, unsigned int width,       \
                                                unsigned int height)                                                   \
    {                                                                                                                  \
        const unsigned int x = blockIdx.x * blockDim.x + threadIdx.x;                                                  \
        const unsigned int y = blockIdx.y * blockDim.y + threadIdx.y;                                                  \
        if (x < width && y < height)                                                                                   \
            Launch<&kernels::name>::run(arguments, x, y);                                                              \
    }
USDCC_NPR_STYLE_KERNELS(USDCC_NPR_KERNEL)
#undef USDCC_NPR_KERNEL

}  // namespace usdcc_npr
