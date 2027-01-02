// The full-frame styles on Metal. Only on Apple's platforms.
#pragma once

#include "core/styleFrame.h"

#include <functional>
#include <string>

namespace usdcc_npr {

// Whether this machine has a GPU for it.
bool metalStyleAvailable();

// As stylizeWhole() in styleBackend.h. The kernels come from usdcc_npr_style.metallib in `resourceDir`, or from where
// it was built.
StylizedResult stylizeFrameMetal(const StyleBuffers& buffers, const FrameStyleSettings& settings,
                                 const std::string& resourceDir, bool compositeLines,
                                 const std::function<bool()>& cancelled);

}  // namespace usdcc_npr
