#include "core/styleBackend.h"

#include "core/styleCpu.h"
#ifdef __APPLE__
#include "core/styleMetal.h"
#endif
#ifdef USDCC_NPR_WITH_CUDA
#include "core/styleCuda.h"
#endif

#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/tf/getenv.h>

using namespace pxr;

namespace usdcc_npr {

namespace {

// `why` is what is wrong with a GPU that is there, if that is known.
bool isAvailable(StyleBackend backend, std::string* why)
{
#ifdef __APPLE__
    if (backend == StyleBackend::kMetal)
        return metalStyleAvailable();
#endif
#ifdef USDCC_NPR_WITH_CUDA
    if (backend == StyleBackend::kCuda)
        return cudaStyleAvailable(why);
#endif
    (void)why;
    return backend == StyleBackend::kCpu;
}

}  // namespace

const char* styleBackendName(StyleBackend backend)
{
    switch (backend)
    {
    case StyleBackend::kMetal:
        return "metal";
    case StyleBackend::kCuda:
        return "cuda";
    case StyleBackend::kCpu:
        break;
    }
    return "cpu";
}

bool isStyleBackendAvailable(StyleBackend backend)
{
    std::string why;
    return isAvailable(backend, &why);
}

StyleBackend styleBackend()
{
    static const StyleBackend backend = [] {
        const std::string wanted = TfGetenv("USDCC_NPR_STYLE_BACKEND", "auto");
        std::string reasons;
        for (const StyleBackend each : {StyleBackend::kMetal, StyleBackend::kCuda, StyleBackend::kCpu})
        {
            if (wanted != "auto" && wanted != styleBackendName(each))
                continue;
            std::string why;
            if (isAvailable(each, &why))
            {
                // The CPU is slow enough to ask why.
                if (!reasons.empty())
                    TF_WARN("usdcc NPR: full-frame styles are made on the %s:%s", styleBackendName(each),
                            reasons.c_str());
                return each;
            }
            if (!why.empty())
                reasons += " " + why;
        }
        TF_WARN("usdcc NPR: there is no style backend '%s' here, so full-frame styles are made on the CPU%s%s",
                wanted.c_str(), reasons.empty() ? "" : ":", reasons.c_str());
        return StyleBackend::kCpu;
    }();
    return backend;
}

StylizedResult stylizeWholeOn(StyleBackend backend, const StyleBuffers& buffers, const FrameStyleSettings& settings,
                              const std::string& resourceDir, bool compositeLines,
                              const std::function<bool()>& cancelled)
{
#ifdef __APPLE__
    if (backend == StyleBackend::kMetal)
        return stylizeFrameMetal(buffers, settings, resourceDir, compositeLines, cancelled);
#endif
#ifdef USDCC_NPR_WITH_CUDA
    if (backend == StyleBackend::kCuda)
        return stylizeFrameCuda(buffers, settings, resourceDir, compositeLines, cancelled);
#endif
    (void)backend;
    return stylizeFrameCpu(buffers, settings, resourceDir, compositeLines, cancelled);
}

StylizedResult stylizeWhole(const StyleBuffers& buffers, const FrameStyleSettings& settings,
                            const std::string& resourceDir, bool compositeLines,
                            const std::function<bool()>& cancelled)
{
    return stylizeWholeOn(styleBackend(), buffers, settings, resourceDir, compositeLines, cancelled);
}

}  // namespace usdcc_npr
