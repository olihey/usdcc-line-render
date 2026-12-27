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

    // Gives the scene for changes, which the next frame shows. From any thread, also during a render.
    ulr::Scene* EditScene()
    {
        ++_sceneVersion;
        return _scene;
    }
    // Before a change of what the render writes to. The next render pass starts it again.
    void StopRender()
    {
        _renderThread->StopRender();
        ++_sceneVersion;
    }
    int GetSceneVersion() const { return _sceneVersion.load(); }

private:
    ulr::Scene* _scene;
    HdRenderThread* _renderThread;
    std::atomic<int> _sceneVersion{1};
};

PXR_NAMESPACE_CLOSE_SCOPE
