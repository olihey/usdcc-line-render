#include "hydra/renderJob.h"

#include "hydra/renderBuffer.h"
#include "hydra/renderSettings.h"

#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/tf/atomicOfstreamWrapper.h>
#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/tf/fileUtils.h>
#include <pxr/base/tf/pathUtils.h>
#include <pxr/imaging/hd/tokens.h>

#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

// The lines of one of the AOVs that are colors, or null for any other AOV.
std::vector<float> const* FindColor(TfToken const& name, usdcc_npr::Image const& image)
{
    if (name == HdAovTokens->color)
        return &image.color;
    if (name == HdUsdccNprAovTokens->reflection)
        return &image.reflected;
    return name == HdUsdccNprAovTokens->direct ? &image.direct : nullptr;
}

GfVec4f ClearColor(VtValue const& value)
{
    if (value.IsHolding<GfVec4f>())
        return value.UncheckedGet<GfVec4f>();
    if (value.IsHolding<GfVec3f>())
    {
        const GfVec3f v = value.UncheckedGet<GfVec3f>();
        return GfVec4f(v[0], v[1], v[2], 1.0f);
    }
    return GfVec4f(0.0f);
}

// The file is whole or, when something goes wrong, as it was.
bool WriteFile(std::string const& path, std::string const& text)
{
    const std::string folder = TfGetPathName(path);
    if (!folder.empty())
        TfMakeDirs(folder, -1, true);
    TfAtomicOfstreamWrapper file(path);
    std::string reason;
    if (file.Open(&reason))
    {
        file.GetStream() << text << std::flush;
        if (!file.GetStream())
            reason = "the disk may be full";
        else if (file.Commit(&reason))
            return true;
    }
    TF_WARN("usdcc NPR: can't write '%s': %s", path.c_str(), reason.c_str());
    return false;
}

}  // namespace

void HdUsdccNprRenderJob::Run(HdRenderThread* renderThread)
{
    {
        std::lock_guard<std::mutex> lock(_stateMutex);
        _isDrawing = true;  // also if it was stopped and starts again
    }
    const auto cancelled = [renderThread] { return renderThread->IsStopRequested(); };
    const auto draw = [&] {
        usdcc_npr::RenderStats stats;
        if (!usdcc_npr::render(*_scene, _frame, cancelled, &_image, &stats))
            return false;
        for (HdUsdccNprSvgFile const& file : _files)
        {
            std::string svg;
            if (!usdcc_npr::renderSvg(*_scene, file.frame, cancelled, &svg))
                return false;
            WriteFile(file.path, svg);
        }
        _WriteAovs();
        // Once, and not for every frame.
        if (!stats.leftOutMirrors.empty() && stats.leftOutMirrors != _leftOutMirrors)
            TF_WARN("usdcc NPR: %s; '%s' sets how many do", stats.leftOutMirrors.c_str(),
                    HdUsdccNprSettingsTokens->mirrors.GetText());
        _leftOutMirrors = stats.leftOutMirrors;
        if (!stats.volumes.problem.empty() && stats.volumes.problem != _volumeProblem)
            TF_WARN("usdcc NPR: %s", stats.volumes.problem.c_str());
        _volumeProblem = stats.volumes.problem;
        std::lock_guard<std::mutex> lock(_statsMutex);
        _stats = stats;
        return true;
    };
    const bool isWhole = draw();
    std::lock_guard<std::mutex> lock(_stateMutex);
    _isDrawing = false;
    if (isWhole)
        _isWhole = true;
    if (_isWhole && !_next)
        _SetConverged();
}

bool HdUsdccNprRenderJob::FinishBefore(usdcc_npr::Frame const& next)
{
    std::lock_guard<std::mutex> lock(_stateMutex);
    // A whole frame that starts again shows nothing new, and its buffers say that they are done.
    if (!_isDrawing || _isWhole)
        return false;
    _next = next;
    _next->settings = _frame.settings;
    return true;
}

void HdUsdccNprRenderJob::KeepFrame()
{
    std::lock_guard<std::mutex> lock(_stateMutex);
    if (!_next)
        return;
    _next.reset();
    // Not if it was stopped and has not started again yet: the buffers show an older frame then.
    if (_isWhole)
        _SetConverged();
}

bool HdUsdccNprRenderJob::WriteSvg(std::string const& path)
{
    if (_frame.width == 0)
    {
        TF_WARN("usdcc NPR: nothing has been rendered yet, so '%s' is not written", path.c_str());
        return false;
    }
    _scene->applyEdits();
    std::string svg;
    return usdcc_npr::renderSvg(*_scene, _next ? *_next : _frame, [] { return false; }, &svg) && WriteFile(path, svg);
}

void HdUsdccNprRenderJob::_WriteAovs()
{
    const size_t pixels = _image.depth.size();
    for (HdRenderPassAovBinding const& binding : _aovBindings)
    {
        auto* buffer = static_cast<HdUsdccNprRenderBuffer*>(binding.renderBuffer);
        if (!buffer)
            continue;
        if (size_t(buffer->GetWidth()) * buffer->GetHeight() == pixels)
        {
            if (std::vector<float> const* lines = FindColor(binding.aovName, _image))
            {
                // Premultiplied, over the clear color: transparent where a host asks for nothing,
                // so that another image can lie underneath.
                const GfVec4f clear = ClearColor(binding.clearValue);
                std::vector<float> color(pixels * 4);
                for (size_t p = 0; p < pixels; ++p)
                {
                    const float* line = &(*lines)[p * 4];
                    for (int i = 0; i < 4; ++i)
                        color[p * 4 + size_t(i)] = line[i] + clear[i] * (1.0f - line[3]);
                }
                buffer->WriteFloats(color.data(), 4);
            }
            else if (binding.aovName == HdAovTokens->depth)
                buffer->WriteFloats(_image.depth.data(), 1);
            else if (binding.aovName == HdAovTokens->primId)
                buffer->WriteInts(_image.primId.data());
            else if (binding.aovName == HdAovTokens->instanceId)
                buffer->WriteInts(_image.instanceId.data());
            else if (binding.aovName == HdAovTokens->elementId)
                buffer->WriteInts(_image.elementId.data());
        }
    }
}

// Also an AOV that is not made here: a host would wait for it for ever.
void HdUsdccNprRenderJob::_SetConverged()
{
    for (HdRenderPassAovBinding const& binding : _aovBindings)
        if (binding.renderBuffer)
            static_cast<HdUsdccNprRenderBuffer*>(binding.renderBuffer)->SetConverged(true);
}

PXR_NAMESPACE_CLOSE_SCOPE
