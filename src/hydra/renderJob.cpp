#include "hydra/renderJob.h"

#include "hydra/renderBuffer.h"

#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/imaging/hd/tokens.h>

#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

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

}  // namespace

void HdUlrRenderJob::Run(HdRenderThread* renderThread)
{
    ulr::RenderStats stats;
    if (!ulr::render(*_scene, _frame, [renderThread] { return renderThread->IsStopRequested(); }, &_image, &stats))
        return;
    _WriteAovs();
    std::lock_guard<std::mutex> lock(_statsMutex);
    _stats = stats;
}

void HdUlrRenderJob::_WriteAovs()
{
    const size_t pixels = _image.coverage.size();
    for (HdRenderPassAovBinding const& binding : _aovBindings)
    {
        auto* buffer = static_cast<HdUlrRenderBuffer*>(binding.renderBuffer);
        if (!buffer)
            continue;
        if (size_t(buffer->GetWidth()) * buffer->GetHeight() == pixels)
        {
            if (binding.aovName == HdAovTokens->color)
            {
                // Premultiplied, over the clear color: transparent where a host asks for nothing,
                // so that another image can lie underneath.
                const GfVec4f clear = ClearColor(binding.clearValue);
                const GfVec3f line = _frame.settings.color;
                std::vector<float> color(pixels * 4);
                for (size_t p = 0; p < pixels; ++p)
                {
                    const float c = _image.coverage[p];
                    for (int i = 0; i < 3; ++i)
                        color[p * 4 + size_t(i)] = line[i] * c + clear[i] * (1.0f - c);
                    color[p * 4 + 3] = c + clear[3] * (1.0f - c);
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
        // Also an AOV that is not made here: a host would wait for it for ever.
        buffer->SetConverged(true);
    }
}

PXR_NAMESPACE_CLOSE_SCOPE
