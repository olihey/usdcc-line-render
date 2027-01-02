// The full-frame styles on an NVIDIA GPU, with CUDA. Only in a build that had CUDA's toolkit (USDCC_NPR_WITH_CUDA).
#pragma once

#include "core/styleFrame.h"

#include <functional>
#include <string>

namespace usdcc_npr {

// Whether this machine has a GPU and a driver for it. `why` says what is wrong with them if there are some, and is empty
// on a machine without.
bool cudaStyleAvailable(std::string* why);

// As stylizeWhole() in styleBackend.h. The kernels come from usdcc_npr_style.ptx in `resourceDir`, or from where it was
// built.
StylizedResult stylizeFrameCuda(const StyleBuffers& buffers, const FrameStyleSettings& settings,
                                const std::string& resourceDir, bool compositeLines,
                                const std::function<bool()>& cancelled);

}  // namespace usdcc_npr
