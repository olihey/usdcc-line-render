// The frame the render thread works on, and where its result goes.
#pragma once

#include "core/renderer.h"
#include "hydra/renderProducts.h"

#include <pxr/pxr.h>
#include <pxr/imaging/hd/aov.h>
#include <pxr/imaging/hd/renderThread.h>

#include <mutex>
#include <string>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

class HdUlrRenderJob
{
public:
    explicit HdUlrRenderJob(ulr::Scene* scene) : _scene(scene) {}

    // Only while the render thread is stopped.
    void Set(ulr::Frame const& frame, HdRenderPassAovBindingVector const& aovBindings,
             std::vector<HdUlrSvgFile> const& files)
    {
        _frame = frame;
        _aovBindings = aovBindings;
        _files = files;
    }

    // On the render thread. The buffers keep the last image until this one is whole. The files are
    // written before that, so that a host that waits for the image finds them.
    void Run(HdRenderThread* renderThread);

    // Writes the last frame that was set. Only while the render thread is stopped.
    bool WriteSvg(std::string const& path);

    // Of the last whole frame.
    ulr::RenderStats GetStats() const
    {
        std::lock_guard<std::mutex> lock(_statsMutex);
        return _stats;
    }

private:
    void _WriteAovs();

    ulr::Scene* _scene;
    ulr::Frame _frame;
    HdRenderPassAovBindingVector _aovBindings;
    std::vector<HdUlrSvgFile> _files;
    ulr::Image _image;
    mutable std::mutex _statsMutex;
    ulr::RenderStats _stats;
};

PXR_NAMESPACE_CLOSE_SCOPE
