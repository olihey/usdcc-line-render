#include "core/styleBackend.h"

#include "core/styleCpu.h"
#ifdef __APPLE__
#include "core/styleMetal.h"
#endif

#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/tf/getenv.h>

using namespace pxr;

namespace usdcc_npr {

const char* styleBackendName(StyleBackend backend)
{
    return backend == StyleBackend::kMetal ? "metal" : "cpu";
}

bool isStyleBackendAvailable(StyleBackend backend)
{
#ifdef __APPLE__
    if (backend == StyleBackend::kMetal)
        return metalStyleAvailable();
#endif
    return backend == StyleBackend::kCpu;
}

StyleBackend styleBackend()
{
    static const StyleBackend backend = [] {
        const std::string wanted = TfGetenv("USDCC_NPR_STYLE_BACKEND", "auto");
        for (const StyleBackend each : {StyleBackend::kMetal, StyleBackend::kCpu})
            if ((wanted == "auto" || wanted == styleBackendName(each)) && isStyleBackendAvailable(each))
                return each;
        TF_WARN("usdcc NPR: there is no style backend '%s' here, so full-frame styles are made on the CPU",
                wanted.c_str());
        return StyleBackend::kCpu;
    }();
    return backend;
}

StylizedResult stylizeWhole(const StyleBuffers& buffers, const FrameStyleSettings& settings,
                            const std::string& resourceDir, bool compositeLines,
                            const std::function<bool()>& cancelled)
{
#ifdef __APPLE__
    if (styleBackend() == StyleBackend::kMetal)
        return stylizeFrameMetal(buffers, settings, resourceDir, compositeLines, cancelled);
#endif
    // Said here too, for the warning about a name that is none.
    (void)styleBackend();
    return stylizeFrameCpu(buffers, settings, resourceDir, compositeLines, cancelled);
}

}  // namespace usdcc_npr
