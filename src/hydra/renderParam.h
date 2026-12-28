// What prims need of the renderer while they sync.
#pragma once

#include "core/scene.h"

#include <pxr/pxr.h>
#include <pxr/imaging/hd/renderDelegate.h>
#include <pxr/imaging/hd/renderThread.h>

#include <atomic>
#include <cmath>
#include <cstdint>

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

    // Which times before the frame a mesh has last been asked for, as a number that says nothing else.
    static uint64_t SamplingOf(ulr::MotionSettings const& motion)
    {
        return (uint64_t(motion.kind) + 1) | uint64_t(motion.subframes) << 8 |
               uint64_t(std::lround(double(motion.length) * 1024.0)) << 16;
    }
    void SetSampling(uint64_t sampling) { _sampling = sampling; }
    // 0 before any mesh was asked.
    uint64_t GetSampling() const { return _sampling.load(); }

private:
    ulr::Scene* _scene;
    HdRenderThread* _renderThread;
    std::atomic<int> _sceneVersion{1};
    std::atomic<uint64_t> _sampling{0};
};

PXR_NAMESPACE_CLOSE_SCOPE
