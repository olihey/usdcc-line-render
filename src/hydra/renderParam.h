// What prims need of the renderer while they sync.
#pragma once

#include "core/scene.h"

#include <pxr/pxr.h>
#include <pxr/base/vt/dictionary.h>
#include <pxr/imaging/hd/renderDelegate.h>
#include <pxr/imaging/hd/renderThread.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <utility>

PXR_NAMESPACE_OPEN_SCOPE

class HdUsdccNprRenderParam final : public HdRenderParam
{
public:
    HdUsdccNprRenderParam(usdcc_npr::Scene* scene, HdRenderThread* renderThread)
        : _scene(scene), _renderThread(renderThread)
    {
    }

    // Gives the scene for changes, which the next frame shows. From any thread, also during a render.
    usdcc_npr::Scene* EditScene()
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
    static uint64_t SamplingOf(usdcc_npr::MotionSettings const& motion)
    {
        return (uint64_t(motion.kind) + 1) | uint64_t(motion.subframes) << 8 |
               uint64_t(std::lround(double(motion.length) * 1024.0)) << 16;
    }
    void SetSampling(uint64_t sampling) { _sampling = sampling; }
    // 0 before any mesh was asked.
    uint64_t GetSampling() const { return _sampling.load(); }

    // Whether a frame can use what materials say: it draws lines in mirrors or behind clear surfaces. Nothing else
    // needs a material, and reading one takes long, as a host puts together all of its network for it. The settings
    // say so, as of the last render pass, or a style of an object does, which stays said.
    void SetMaterialsShown(bool shown) { _materialsShown = shown; }
    void AskForMaterials() { _materialsAsked = true; }
    bool WantsMaterials() const { return _materialsShown.load() || _materialsAsked.load(); }
    // How many materials have not been read for that, as of their last Sync().
    void AddUnreadMaterials(int count) { _unreadMaterials += count; }
    bool HasUnreadMaterials() const { return _unreadMaterials.load() > 0; }
    // How many times one has been read.
    void CountReadMaterial() { ++_readMaterials; }
    int GetReadMaterials() const { return _readMaterials.load(); }

    // How many volumes have strokes that go with the smoke. Those move with every frame, also if nothing else does.
    void AddCarried(int count) { _carried += count; }
    bool HasCarried() const { return _carried.load() > 0; }

    // What each FrameStyle prim says, by the names of the settings. The lines have nothing to do with it, so the scene
    // stays as it is.
    void SetFrameStyle(SdfPath const& id, VtDictionary values)
    {
        std::lock_guard<std::mutex> lock(_frameStylesMutex);
        _frameStyles[id] = std::move(values);
        ++_frameStyleVersion;
    }
    void RemoveFrameStyle(SdfPath const& id)
    {
        std::lock_guard<std::mutex> lock(_frameStylesMutex);
        _frameStyles.erase(id);
        ++_frameStyleVersion;
    }
    std::map<SdfPath, VtDictionary> GetFrameStyles() const
    {
        std::lock_guard<std::mutex> lock(_frameStylesMutex);
        return _frameStyles;
    }
    int GetFrameStyleVersion() const { return _frameStyleVersion.load(); }

    // The texture coordinates that a material asks its meshes for, or an empty name for none. True if meshes must be
    // read again, as one has asked for this material and got another answer.
    bool SetCoordinates(SdfPath const& material, TfToken const& name)
    {
        std::lock_guard<std::mutex> lock(_coordinatesMutex);
        const auto found = _coordinates.find(material);
        if ((found == _coordinates.end() ? TfToken() : found->second) == name)
            return false;
        if (name.IsEmpty())
            _coordinates.erase(found);
        else
            _coordinates[material] = name;
        // Those that are there already do no harm.
        if (name.IsEmpty() || !_asked.count(material))
            return false;
        _asked.clear();
        return true;
    }
    TfToken GetCoordinates(SdfPath const& material)
    {
        std::lock_guard<std::mutex> lock(_coordinatesMutex);
        _asked.insert(material);
        const auto found = _coordinates.find(material);
        return found == _coordinates.end() ? TfToken() : found->second;
    }

private:
    usdcc_npr::Scene* _scene;
    HdRenderThread* _renderThread;
    std::atomic<int> _sceneVersion{1};
    std::atomic<uint64_t> _sampling{0};
    std::atomic<bool> _materialsShown{false}, _materialsAsked{false};
    std::atomic<int> _unreadMaterials{0}, _readMaterials{0}, _carried{0};
    std::atomic<int> _frameStyleVersion{0};
    mutable std::mutex _frameStylesMutex;
    std::map<SdfPath, VtDictionary> _frameStyles;
    std::mutex _coordinatesMutex;
    std::map<SdfPath, TfToken> _coordinates;  // by material
    std::set<SdfPath> _asked;                 // the materials that meshes have been read with
};

PXR_NAMESPACE_CLOSE_SCOPE
