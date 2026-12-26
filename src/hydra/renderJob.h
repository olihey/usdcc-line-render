// The frame the render thread works on, and where its result goes.
#pragma once

#include "core/renderer.h"

#include <pxr/pxr.h>
#include <pxr/imaging/hd/aov.h>
#include <pxr/imaging/hd/renderThread.h>

#include <mutex>

PXR_NAMESPACE_OPEN_SCOPE

class HdUlrRenderJob
{
public:
    explicit HdUlrRenderJob(ulr::Scene* scene) : _scene(scene) {}

    // Only while the render thread is stopped.
    void Set(ulr::Frame const& frame, HdRenderPassAovBindingVector const& aovBindings)
    {
        _frame = frame;
        _aovBindings = aovBindings;
    }

    // On the render thread. The buffers keep the last image until this one is whole.
    void Run(HdRenderThread* renderThread);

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
    ulr::Image _image;
    mutable std::mutex _statsMutex;
    ulr::RenderStats _stats;
};

PXR_NAMESPACE_CLOSE_SCOPE
