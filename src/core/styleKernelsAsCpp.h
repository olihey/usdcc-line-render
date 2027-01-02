// The kernels of the full-frame styles as C++, for styleCpu.cpp and styleKernels.cu. They are in the namespace of the
// functions in metalAsCpp.h, so that none of the C library's takes the place of one.
#pragma once

#include "core/metalAsCpp.h"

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
