// The full-frame styles on the CPU, with the kernels that Metal has. For machines without such a GPU, and to compare
// others with.
#pragma once

#include "core/styleFrame.h"

#include <functional>
#include <string>

namespace usdcc_npr {

// As stylizeWhole() in styleBackend.h.
StylizedResult stylizeFrameCpu(const StyleBuffers& buffers, const FrameStyleSettings& settings,
                               const std::string& resourceDir, bool compositeLines,
                               const std::function<bool()>& cancelled);

}  // namespace usdcc_npr
