// Starts a render whenever something it shows has changed. One that is at work is stopped for that, but not
// for a camera that moves.
#pragma once

#include "hydra/baseRenderer.h"
#include "hydra/renderJob.h"
#include "hydra/renderParam.h"

#include <pxr/pxr.h>
#include <pxr/imaging/hd/renderPass.h>

#include <optional>
#include <utility>

PXR_NAMESPACE_OPEN_SCOPE

class HdUsdccNprRenderPass final : public HdRenderPass
{
public:
    HdUsdccNprRenderPass(HdRenderIndex* index, HdRprimCollection const& collection, HdUsdccNprRenderParam* renderParam,
                         HdRenderThread* renderThread, HdUsdccNprRenderJob* job, HdUsdccNprBaseRenderer* baseRenderer);
    ~HdUsdccNprRenderPass() override;

    bool IsConverged() const override;

protected:
    void _Execute(HdRenderPassStateSharedPtr const& renderPassState, TfTokenVector const& renderTags) override;

private:
    // The FrameStyles that prims ask for. None if nothing in the picture would have a style.
    void _ReadObjectStyles(VtDictionary const& stageSettings, usdcc_npr::Settings* settings) const;

    HdUsdccNprRenderParam* _renderParam;
    HdRenderThread* _renderThread;
    HdUsdccNprRenderJob* _job;
    HdUsdccNprBaseRenderer* _baseRenderer;

    // What the last render was started with.
    int _sceneVersion = 0;
    int _baseSceneVersion = 0;
    int _settingsVersion = -1;
    int _lineSettingsVersion = 0;
    VtDictionary _nonStyleSettings;
    VtDictionary _stageSettings;
    // Of the styles of objects and of who asks for them, or nothing if no object has one.
    std::pair<int, int> _objectStylesVersion{-1, -1};
    GfMatrix4d _view{0.0}, _projection{0.0};
    GfRect2i _window;
    double _fullHeight = 0.0;
    int _width = 0, _height = 0;
    TfTokenVector _renderTags;
    std::optional<double> _time;  // if anything goes by it
    usdcc_npr::Lens _lens;
    HdRenderPassAovBindingVector _aovBindings;
    std::vector<HdUsdccNprSvgFile> _files;
    bool _isBehind = false;  // the camera or the scene has changed since, but that render is finished first
    bool _wasStale = false;  // the last pass drew nothing, for meshes to read again first
    bool _wasUnread = false;  // the same, for materials to be read first

    std::string _problems;  // that were reported last
};

PXR_NAMESPACE_CLOSE_SCOPE
