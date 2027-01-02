// A small viewport with usdcc NPR in it, and scenes to put into it.
#pragma once

#include "engine.h"

#include <pxr/base/gf/frustum.h>
#include <pxr/base/gf/half.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/tf/diagnosticMgr.h>
#include <pxr/base/vt/dictionary.h>
#include <pxr/imaging/cameraUtil/conformWindow.h>
#include <pxr/imaging/cameraUtil/framing.h>
#include <pxr/imaging/hd/renderBuffer.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/camera.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/primvarsAPI.h>
#include <pxr/usd/usdGeom/xformCommonAPI.h>
#include <pxr/usdImaging/usdImagingGL/engine.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE


#ifndef USDCC_NPR_TEST_SIZE
#define USDCC_NPR_TEST_SIZE 200
#endif
// The width and the height of the pictures.
inline constexpr int kSize = USDCC_NPR_TEST_SIZE;
// What CMake counts as skipped, not as passed.
inline constexpr int kSkipped = 77;

inline int failures = 0;
inline std::string method = "rounding";  // npr:visibility

inline void check(bool ok, const std::string& what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++failures;
}

struct Result
{
    std::vector<float> color;  // four floats a pixel
    std::vector<float> depth;
    std::vector<int> primId, instanceId, elementId;
    int segments = 0, strokes = 0, built = 0, motionLines = 0, multiples = 0;
    double seconds = 0.0;

    int linePixels() const { return int(std::count_if(primId.begin(), primId.end(), [](int id) { return id >= 0; })); }
};

// Whether the plugin has said that a style could not be drawn. The picture is the plain base render then, which most of
// what is tested here takes for one.
class StyleWarnings : public TfDiagnosticMgr::Delegate
{
public:
    StyleWarnings() { TfDiagnosticMgr::GetInstance().AddDelegate(this); }
    ~StyleWarnings() override { TfDiagnosticMgr::GetInstance().RemoveDelegate(this); }

    void IssueError(const TfError& error) override { _issue(error); }
    void IssueFatalError(const TfCallContext&, const std::string& text) override
    {
        std::fprintf(stderr, "%s\n", text.c_str());
        std::abort();
    }
    void IssueStatus(const TfStatus& status) override { _issue(status); }
    void IssueWarning(const TfWarning& warning) override { _issue(warning); }

    int count() const { return _count; }

private:
    // Another thread may draw.
    void _issue(const TfDiagnosticBase& issue)
    {
        if (issue.GetCommentary().find("stylizer failed") != std::string::npos)
            ++_count;
        std::fprintf(stderr, "%s\n", issue.GetCommentary().c_str());
    }

    std::atomic<int> _count{0};
};

class Viewport
{
public:
    Viewport(UsdStageRefPtr stage, const SdfPath& camera) : _stage(std::move(stage)), _camera(camera)
    {
        check(_engine.SetRendererPlugin(TfToken("HdUsdccNprRendererPlugin")), "renderer loads");
        // The engine's own clear color is opaque.
        _params.clearColor = GfVec4f(0.0f);
        // After the plugin: choosing it turns presentation on, and there is no window.
        _engine.SetEnablePresentation(false);
        _engine.SetRendererSetting(TfToken("npr:visibility"), VtValue(TfToken(method)));
        // The tests look at lines: an id says where one is. Those of the surfaces between them are asked for
        // where they are tested.
        _engine.SetRendererSetting(TfToken("npr:pickSurfaces"), VtValue(false));
        // Widths here are pixels of these small pictures, unless a test says otherwise.
        _engine.SetRendererSetting(TfToken("npr:referenceHeight"), VtValue(0.0f));
        _engine.SetCameraPath(_camera);
        _engine.SetRenderViewport(GfVec4d(0, 0, kSize, kSize));
        // Color alone, as a viewport does: Hydra then adds the depth and the ids itself, and picks
        // from them. A longer list turns picking off.
        _engine.SetRendererAov(HdAovTokens->color);
    }

    // One step of a viewport, whether or not the last render is done.
    void step() { _engine.Render(_stage->GetPseudoRoot(), _params); }

    // What there is to see after a step.
    std::vector<float> color() { return _read<float>(HdAovTokens->color, 4); }
    std::vector<float> color(const char* aov) { return _read<float>(TfToken(aov), 4); }

    // Asks for other colors too. There is no picking after that.
    void addColors(const std::vector<const char*>& aovs)
    {
        TfTokenVector all = {HdAovTokens->color, HdAovTokens->depth, HdAovTokens->primId, HdAovTokens->instanceId,
                             HdAovTokens->elementId};
        for (const char* const aov : aovs)
            all.push_back(TfToken(aov));
        _engine.SetRendererAovs(all);
    }
    // Whether the renderer says that this picture is the last one for the view of the last step. It may come to
    // say so between two steps. The engine, which render() asks, says so with a graphics device only at its next
    // step.
    bool isDone()
    {
        HdRenderBuffer* const buffer = _engine.GetAovRenderBuffer(HdAovTokens->color);
        return buffer && buffer->IsConverged();
    }

    void set(const char* setting, const VtValue& value) { _engine.SetRendererSetting(TfToken(setting), value); }

    // One of the numbers the renderer tells about itself, or -1.
    int stat(const char* name) { return VtDictionaryGet<int>(_engine.GetRenderStats(), name, VtDefault = -1); }

    VtDictionary stats() { return _engine.GetRenderStats(); }

    void setFrame(double frame) { _params.frame = UsdTimeCode(frame); }

    // The part of the buffer that the camera sees, as a host says it that shows more around it. Rows count from the
    // top here.
    void setDisplayWindow(const GfRange2f& window)
    {
        _engine.SetRenderBufferSize(GfVec2i(kSize));
        _engine.SetFraming(CameraUtilFraming(window, GfRect2i(GfVec2i(0), kSize, kSize)));
    }

    // The RenderSettings prim whose products are wanted.
    void activate(const char* path) { _engine.SetActiveRenderSettingsPrimPath(SdfPath(path)); }

    bool invoke(const char* command, const HdCommandArgs& args = {})
    {
        return _engine.InvokeRendererCommand(TfToken(command), args);
    }

    Result render()
    {
        const auto start = std::chrono::steady_clock::now();
        do
        {
            _engine.Render(_stage->GetPseudoRoot(), _params);
            if (_engine.IsConverged())
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } while (std::chrono::steady_clock::now() - start < std::chrono::seconds(120));  // a busy machine is slow
        check(_engine.IsConverged(), "converges");
        return shown();
    }

    // What there is to see now, whether or not the last render is done.
    Result shown()
    {
        Result result;
        result.color = _read<float>(HdAovTokens->color, 4);
        result.depth = _read<float>(HdAovTokens->depth, 1);
        result.primId = _read<int>(HdAovTokens->primId, 1);
        result.instanceId = _read<int>(HdAovTokens->instanceId, 1);
        result.elementId = _read<int>(HdAovTokens->elementId, 1);
        const VtDictionary stats = _engine.GetRenderStats();
        result.segments = VtDictionaryGet<int>(stats, "segments", VtDefault = -1);
        result.strokes = VtDictionaryGet<int>(stats, "strokes", VtDefault = -1);
        result.built = VtDictionaryGet<int>(stats, "built", VtDefault = -1);
        result.motionLines = VtDictionaryGet<int>(stats, "motionLines", VtDefault = -1);
        result.multiples = VtDictionaryGet<int>(stats, "multiples", VtDefault = -1);
        result.seconds = VtDictionaryGet<double>(stats, "seconds", VtDefault = 0.0);
        return result;
    }

    // The prim under a pixel, with the pixels around it, as a host picks.
    SdfPath pick(int x, int y, int* instance)
    {
        GfFrustum frustum = UsdGeomCamera::Get(_stage, _camera).GetCamera(UsdTimeCode::Default()).GetFrustum();
        // As the engine does for a camera with another aspect ratio than the viewport's.
        CameraUtilConformWindow(&frustum, CameraUtilFit, 1.0);
        const GfVec2d center(2.0 * (x + 0.5) / kSize - 1.0, 2.0 * (y + 0.5) / kSize - 1.0);
        const GfFrustum narrow = frustum.ComputeNarrowedFrustum(center, GfVec2d(3.0 / kSize));
        GfVec3d point, normal;
        SdfPath path, instancer;
        *instance = -1;
        if (!_engine.TestIntersection(narrow.ComputeViewMatrix(), narrow.ComputeProjectionMatrix(),
                                      _stage->GetPseudoRoot(), _params, &point, &normal, &path, &instancer, instance))
            return SdfPath();
        return path;
    }

private:
    template <class T>
    std::vector<T> _read(const TfToken& name, size_t components)
    {
        std::vector<T> values(size_t(kSize) * kSize * components);
        HdRenderBuffer* buffer = _engine.GetAovRenderBuffer(name);
        if (!buffer || buffer->GetWidth() != kSize || buffer->GetHeight() != kSize)
        {
            check(false, "has a buffer: " + name.GetString());
            return values;
        }
        buffer->Resolve();
        const void* data = buffer->Map();
        const bool half = HdGetComponentFormat(buffer->GetFormat()) == HdFormatFloat16;
        for (size_t i = 0; i < values.size(); ++i)
            values[i] = half ? T(float(static_cast<const GfHalf*>(data)[i])) : static_cast<const T*>(data)[i];
        buffer->Unmap();
        return values;
    }

    UsdStageRefPtr _stage;
    SdfPath _camera;
    UsdImagingGLEngine _engine{engineParameters()};
    UsdImagingGLRenderParams _params;
};

inline UsdStageRefPtr newStage()
{
    UsdStageRefPtr stage = UsdStage::CreateInMemory();
    // Straight down -z from 10 away, one unit 20 pixels wide at the origin's plane.
    UsdGeomCamera camera = UsdGeomCamera::Define(stage, SdfPath("/Camera"));
    camera.CreateProjectionAttr().Set(UsdGeomTokens->orthographic);
    camera.CreateHorizontalApertureAttr().Set(100.0f);
    camera.CreateVerticalApertureAttr().Set(100.0f);
    camera.CreateClippingRangeAttr().Set(GfVec2f(1, 21));
    UsdGeomXformCommonAPI(camera).SetTranslate(GfVec3d(0, 0, 10));
    return stage;
}

// A flat square around the origin, `half` to each side, of two faces that meet at x = 0. The
// middle edge joins points 1 and 4.
inline UsdGeomMesh addPanel(const UsdStageRefPtr& stage, const char* path, float half, float z)
{
    UsdGeomMesh mesh = UsdGeomMesh::Define(stage, SdfPath(path));
    const float h = half;
    mesh.CreatePointsAttr().Set(VtVec3fArray{GfVec3f(-h, -h, z), GfVec3f(0, -h, z), GfVec3f(h, -h, z),
                                             GfVec3f(-h, h, z), GfVec3f(0, h, z), GfVec3f(h, h, z)});
    mesh.CreateFaceVertexCountsAttr().Set(VtIntArray{4, 4});
    mesh.CreateFaceVertexIndicesAttr().Set(VtIntArray{0, 1, 4, 3, 1, 2, 5, 4});
    mesh.CreateSubdivisionSchemeAttr().Set(UsdGeomTokens->none);
    return mesh;
}

inline void setPairs(const UsdGeomMesh& mesh, const char* name, const VtIntArray& pairs)
{
    UsdGeomPrimvarsAPI(mesh)
        .CreatePrimvar(TfToken(name), SdfValueTypeNames->IntArray, UsdGeomTokens->constant, 2)
        .Set(pairs);
}

inline size_t at(int x, int y) { return size_t(y) * kSize + size_t(x); }
