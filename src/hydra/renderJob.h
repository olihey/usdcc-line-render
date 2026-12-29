// The frame the render thread works on, and where its result goes.
#pragma once

#include "core/renderer.h"
#include "hydra/renderProducts.h"

#include <pxr/pxr.h>
#include <pxr/imaging/hd/aov.h>
#include <pxr/imaging/hd/renderThread.h>

#include <mutex>
#include <optional>
#include <string>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

class HdUlrRenderJob
{
public:
    explicit HdUlrRenderJob(ulr::Scene* scene) : _scene(scene) {}

    // Only while the render thread is stopped. The frame shows the scene with all edits so far.
    void Set(ulr::Frame const& frame, HdRenderPassAovBindingVector const& aovBindings,
             std::vector<HdUlrSvgFile> const& files)
    {
        _frame = frame;
        _aovBindings = aovBindings;
        _files = files;
        _scene->applyEdits();
        std::lock_guard<std::mutex> lock(_stateMutex);
        _isDrawing = true;
        _isWhole = false;
        _next.reset();
    }

    // For a frame that differs from the one at work by no more than the camera and edits of the scene.
    // Returns false if none is at work, or only one that is whole and starts again. Otherwise that one is
    // finished and shown, but its buffers don't converge, so the host comes back and `next` can be drawn. If
    // each step of a moving camera or of an animation stopped the frame before, none would ever be whole where
    // one takes longer than a step.
    bool FinishBefore(ulr::Frame const& next);
    // The camera is back where it was, in the same scene: the frame that was set is the last one after all.
    void KeepFrame();

    // On the render thread. The buffers keep the last image until this one is whole. The files are
    // written before that, so that a host that waits for the image finds them.
    void Run(HdRenderThread* renderThread);

    // Writes the last frame that was asked for. Only while the render thread is stopped.
    bool WriteSvg(std::string const& path);

    // Of the last whole frame.
    ulr::RenderStats GetStats() const
    {
        std::lock_guard<std::mutex> lock(_statsMutex);
        return _stats;
    }

private:
    void _WriteAovs();
    void _SetConverged();

    ulr::Scene* _scene;
    ulr::Frame _frame;
    HdRenderPassAovBindingVector _aovBindings;
    std::vector<HdUlrSvgFile> _files;
    ulr::Image _image;
    std::mutex _stateMutex;
    bool _isDrawing = false;
    bool _isWhole = false;  // the buffers show the frame that was set: it may be stopped and start again before
    std::optional<ulr::Frame> _next;  // what the frame that was set is outdated by
    mutable std::mutex _statsMutex;
    ulr::RenderStats _stats;
    // What has been said of them, by the thread that renders.
    std::string _leftOutMirrors, _volumeProblem;
};

PXR_NAMESPACE_CLOSE_SCOPE
