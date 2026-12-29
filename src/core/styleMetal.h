// Classical full-frame stylization on Metal (Watercolor + LPE Painterly / Anisotropic Kuwahara).
// On non-Apple platforms, returns an informative error cleanly.
#pragma once

#include "core/styleFrame.h"

#include <string>

namespace usdcc_npr {

// Whether Metal classical stylization is available on this machine.
bool metalStyleAvailable();

// Runs the classical Metal stylizer (`kWatercolor` or `kPainterly`) on `buffers`.
// `resourceDir` is the directory containing `usdcc_npr_style.metallib` (optional; falls back to embedded source).
// When `compositeLines` is true and `buffers.linesColor` is populated, lines are composited on GPU in the final pass.
StylizedResult stylizeFrameMetal(const StyleBuffers& buffers, const FrameStyleSettings& settings,
                                 const std::string& resourceDir = {}, bool compositeLines = false);

}  // namespace usdcc_npr
