// What runs the kernels of the full-frame styles: a GPU, or the CPU. StyleProgram says which of them and in what order.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <type_traits>

namespace usdcc_npr {

// The kernels, by their names in styleKernels.metal and stylitKernels.metal.
#define USDCC_NPR_STYLE_KERNELS(X)                                                                                     \
    X(wc_prep_display)                                                                                                 \
    X(wc_wash_separable)                                                                                               \
    X(wc_bleed)                                                                                                        \
    X(wc_finish)                                                                                                       \
    X(paint_relight_and_tensor)                                                                                        \
    X(paint_structure_tensor)                                                                                          \
    X(paint_tensor_blur)                                                                                               \
    X(paint_anisotropic_kuwahara)                                                                                      \
    X(comic_halftone)                                                                                                  \
    X(cel_shade)                                                                                                       \
    X(ligne_claire)                                                                                                    \
    X(gouache_finish)                                                                                                  \
    X(oil_impasto_kuwahara)                                                                                            \
    X(sumie_finish)                                                                                                    \
    X(hatching_shade)                                                                                                  \
    X(woodblock_finish)                                                                                                \
    X(pastel_finish)                                                                                                   \
    X(pixel_dither)                                                                                                    \
    X(stylit_canonical_sphere_guides)                                                                                  \
    X(stylit_custom_guides)                                                                                            \
    X(stylit_target_guides)                                                                                            \
    X(stylit_downsample_half4)                                                                                         \
    X(stylit_downsample_g1)                                                                                            \
    X(stylit_upsample_half4)                                                                                           \
    X(stylit_init_nnf)                                                                                                 \
    X(stylit_upsample_nnf)                                                                                             \
    X(stylit_clear_occ)                                                                                                \
    X(stylit_count_valid_src)                                                                                          \
    X(stylit_count_occ)                                                                                                \
    X(stylit_blur_occ)                                                                                                 \
    X(stylit_patchmatch_step)                                                                                          \
    X(stylit_vote)                                                                                                     \
    X(stylit_finalize)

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
    // Where the CPU finds it. Only for a shared one.
    virtual void* data() const = 0;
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
    virtual ~StyleDevice() = default;

    // Zeros. One that is not shared is for kernels alone.
    virtual DeviceBufferPtr allocate(size_t bytes, bool isShared) = 0;
    // How many bytes four numbers of the kernels' type `half` take: 8, or 16 where they are kept as floats.
    virtual size_t half4Size() const = 0;

    // The kernels of a frame are run between these two, and their results are there after finish(). Once `cancelled`
    // says so the rest may be left out, and finish() is false.
    virtual bool begin(const std::function<bool()>& cancelled, std::string* error) = 0;
    // Runs a kernel for each point of a grid. The arguments are in the order of its buffer indices.
    virtual void run(StyleKernel kernel, uint32_t width, uint32_t height,
                     std::initializer_list<KernelArgument> arguments) = 0;
    virtual bool finish(std::string* error) = 0;
};

}  // namespace usdcc_npr
