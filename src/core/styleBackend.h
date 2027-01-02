// Where the full-frame styles are made: on a GPU if there is one for them, and else on the CPU.
#pragma once

#include "core/styleFrame.h"

#include <functional>
#include <string>

namespace usdcc_npr {

enum class StyleBackend
{
    kMetal,
    kCuda,
    kCpu,
};

const char* styleBackendName(StyleBackend backend);
bool isStyleBackendAvailable(StyleBackend backend);

// The best one of this machine, or the one that the environment variable USDCC_NPR_STYLE_BACKEND names: `metal`, `cuda`,
// `cpu` or `auto`. It is read once.
StyleBackend styleBackend();

// Stylizes a frame as if all of it had one style. `resourceDir` has the plugin's resources, and may be empty: then what
// was there at build time is used. With `compositeLines` the lines of `buffers` lie over it. Once `cancelled` says so,
// it may end early with `ok` false.
StylizedResult stylizeWhole(const StyleBuffers& buffers, const FrameStyleSettings& settings,
                            const std::string& resourceDir = {}, bool compositeLines = false,
                            const std::function<bool()>& cancelled = {});
// The same on a backend that is available, whatever the environment says.
StylizedResult stylizeWholeOn(StyleBackend backend, const StyleBuffers& buffers, const FrameStyleSettings& settings,
                              const std::string& resourceDir = {}, bool compositeLines = false,
                              const std::function<bool()>& cancelled = {});

}  // namespace usdcc_npr
