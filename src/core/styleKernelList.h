// The kernels of the full-frame styles, and how CUDA's get their arguments. Also for styleKernels.cu, so without headers.
#pragma once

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

// A CUDA kernel has its arguments in a block of this size. Each of them starts at a multiple of 16: a buffer's address,
// or a value.
#define USDCC_NPR_CUDA_ARGUMENT_BYTES 512
#define USDCC_NPR_CUDA_ARGUMENT_SLOT 16
// What the names of CUDA kernels start with.
#define USDCC_NPR_CUDA_KERNEL_PREFIX "usdcc_npr_"
