// What prims need of the renderer while they sync.
#pragma once

#include "core/scene.h"

#include <pxr/pxr.h>
#include <pxr/imaging/hd/renderDelegate.h>
#include <pxr/imaging/hd/renderThread.h>

#include <atomic>

PXR_NAMESPACE_OPEN_SCOPE

class HdUlrRenderParam final : public HdRenderParam
{
public:
    HdUlrRenderParam(ulr::Scene* scene, HdRenderThread* renderThread)
        : _scene(scene), _renderThread(renderThread)
    {
    }

    // Stops the render and gives the scene for changes. The next render pass starts it again.
    // From any thread.
    ulr::Scene* EditScene()
    {
        _renderThread->StopRender();
        ++_sceneVersion;
        return _scene;
    }
    int GetSceneVersion() const { return _sceneVersion.load(); }

private:
    ulr::Scene* _scene;
    HdRenderThread* _renderThread;
    std::atomic<int> _sceneVersion{1};
};

PXR_NAMESPACE_CLOSE_SCOPE
