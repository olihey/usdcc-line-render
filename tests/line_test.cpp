// Renders small scenes with usdcc Line through UsdImagingGL and checks the lines, the color, the
// depth, the ids, picking, instances and edits.
#include "engine.h"

#include <pxr/base/gf/frustum.h>
#include <pxr/base/gf/half.h>
#include <pxr/base/gf/quath.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/vt/dictionary.h>
#include <pxr/imaging/cameraUtil/conformWindow.h>
#include <pxr/imaging/hd/renderBuffer.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/camera.h>
#include <pxr/usd/usdGeom/cube.h>
#include <pxr/usd/usdGeom/imageable.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/pointInstancer.h>
#include <pxr/usd/usdGeom/primvarsAPI.h>
#include <pxr/usd/usdGeom/xformCommonAPI.h>
#include <pxr/usdImaging/usdImagingGL/engine.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

constexpr int kSize = 200;
// What CMake counts as skipped, not as passed.
constexpr int kSkipped = 77;

int failures = 0;
std::string method = "rounding";  // line:visibility

void check(bool ok, const std::string& what)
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
    int segments = 0;
    double seconds = 0.0;

    int linePixels() const { return int(std::count_if(primId.begin(), primId.end(), [](int id) { return id >= 0; })); }
};

class Viewport
{
public:
    Viewport(UsdStageRefPtr stage, const SdfPath& camera) : _stage(std::move(stage)), _camera(camera)
    {
        check(_engine.SetRendererPlugin(TfToken("HdUlrRendererPlugin")), "renderer loads");
        // The engine's own clear color is opaque.
        _params.clearColor = GfVec4f(0.0f);
        // After the plugin: choosing it turns presentation on, and there is no window.
        _engine.SetEnablePresentation(false);
        _engine.SetRendererSetting(TfToken("line:visibility"), VtValue(TfToken(method)));
        _engine.SetCameraPath(_camera);
        _engine.SetRenderViewport(GfVec4d(0, 0, kSize, kSize));
        // Color alone, as a viewport does: Hydra then adds the depth and the ids itself, and picks
        // from them. A longer list turns picking off.
        _engine.SetRendererAov(HdAovTokens->color);
    }

    // One step of a viewport, whether or not the last render is done.
    void step() { _engine.Render(_stage->GetPseudoRoot(), _params); }

    void set(const char* setting, const VtValue& value) { _engine.SetRendererSetting(TfToken(setting), value); }

    Result render()
    {
        const auto start = std::chrono::steady_clock::now();
        do
        {
            _engine.Render(_stage->GetPseudoRoot(), _params);
            if (_engine.IsConverged())
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } while (std::chrono::steady_clock::now() - start < std::chrono::seconds(30));
        check(_engine.IsConverged(), "converges");

        Result result;
        result.color = _read<float>(HdAovTokens->color, 4);
        result.depth = _read<float>(HdAovTokens->depth, 1);
        result.primId = _read<int>(HdAovTokens->primId, 1);
        result.instanceId = _read<int>(HdAovTokens->instanceId, 1);
        result.elementId = _read<int>(HdAovTokens->elementId, 1);
        const VtDictionary stats = _engine.GetRenderStats();
        result.segments = VtDictionaryGet<int>(stats, "segments", VtDefault = -1);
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

UsdStageRefPtr newStage()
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
UsdGeomMesh addPanel(const UsdStageRefPtr& stage, const char* path, float half, float z)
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

void setPairs(const UsdGeomMesh& mesh, const char* name, const VtIntArray& pairs)
{
    UsdGeomPrimvarsAPI(mesh)
        .CreatePrimvar(TfToken(name), SdfValueTypeNames->IntArray, UsdGeomTokens->constant, 2)
        .Set(pairs);
}

size_t at(int x, int y) { return size_t(y) * kSize + size_t(x); }

void testCube(const std::string& scenes)
{
    std::printf("-- cube\n");
    UsdStageRefPtr stage = UsdStage::Open(scenes + "/cube.usda");
    Viewport viewport(stage, SdfPath("/World/Camera"));
    const Result solid = viewport.render();
    check(solid.segments == 9, "nine edges of a cube are visible: " + std::to_string(solid.segments));

    bool transparent = true, premultiplied = true, idsMatch = true, depthInRange = true;
    std::set<int> faces;
    for (size_t p = 0; p < solid.primId.size(); ++p)
    {
        const float* c = &solid.color[p * 4];
        const bool line = solid.primId[p] >= 0;
        if (!line && solid.depth[p] != 1.0f)
            idsMatch = false;
        if (line && (solid.instanceId[p] != 0 || solid.elementId[p] < 0 || c[3] <= 0.0f))
            idsMatch = false;
        if (line && !(solid.depth[p] > 0.0f && solid.depth[p] < 1.0f))
            depthInRange = false;
        if (line)
            faces.insert(solid.elementId[p]);
        if (c[0] != 0.0f || c[1] != 0.0f || c[2] != 0.0f)
            premultiplied = false;  // the line is black
    }
    transparent = solid.color[at(2, 2) * 4 + 3] == 0.0f && solid.color[at(kSize / 2, kSize / 2) * 4 + 3] == 0.0f;
    check(solid.linePixels() > 300, "draws lines");
    check(transparent, "transparent beside the cube and on its faces");
    check(premultiplied, "a black line has no color in it");
    check(idsMatch, "ids and depth are on line pixels only");
    check(depthInRange, "depth is between the clipping planes");
    check(faces.size() == 3, "lines are named after the three faces in view: " + std::to_string(faces.size()));

    const Result again = viewport.render();
    check(again.color == solid.color && again.primId == solid.primId, "the same picture twice");

    viewport.set("line:hideOccluded", VtValue(false));
    check(viewport.render().segments == 12, "all twelve edges without hidden line removal");
    viewport.set("line:hideOccluded", VtValue(true));
    viewport.set("line:color", VtValue(GfVec3f(1.0f, 0.0f, 0.0f)));
    viewport.set("line:width", VtValue(5.0f));
    const Result red = viewport.render();
    bool redPremultiplied = true;
    for (size_t p = 0; p < red.primId.size(); ++p)
        redPremultiplied &= std::abs(red.color[p * 4] - red.color[p * 4 + 3]) < 1e-3f;
    check(redPremultiplied && red.linePixels() > 2 * solid.linePixels(), "color and width take effect");
}

void testGeometry()
{
    std::printf("-- depth, position and coverage\n");
    UsdStageRefPtr stage = newStage();
    addPanel(stage, "/Panel", 2.0f, 0.0f);
    Viewport viewport(stage, SdfPath("/Camera"));
    const Result result = viewport.render();
    // The panel's left border is at x = 60 pixels, 10 of the 1 to 21 units away.
    const size_t border = at(60, 100);
    check(result.primId[border] >= 0, "a border is where it projects to");
    check(std::abs(result.depth[border] - 0.45f) < 1e-4f, "its depth is right: " + std::to_string(result.depth[border]));
    float coverage = 0.0f;
    for (int x = 50; x < 70; ++x)
        coverage += result.color[at(x, 100) * 4 + 3];
    check(std::abs(coverage - 1.5f) < 0.02f, "1.5 pixels of ink across the line: " + std::to_string(coverage));
    check(result.primId[at(100, 100)] < 0, "a flat edge is no line");
}

void testAuthoredEdges()
{
    std::printf("-- authored edges\n");
    UsdStageRefPtr stage = newStage();
    UsdGeomMesh panel = addPanel(stage, "/Panel", 2.0f, 0.0f);
    Viewport viewport(stage, SdfPath("/Camera"));
    const int plain = viewport.render().segments;
    setPairs(panel, "line:forcedEdges", {4, 1});
    const Result forced = viewport.render();
    check(forced.segments == plain + 1 && forced.primId[at(100, 100)] >= 0, "a forced edge appears after an edit");
    setPairs(panel, "line:suppressedEdges", {0, 3, 1, 4});
    const Result suppressed = viewport.render();
    check(suppressed.primId[at(100, 100)] < 0 && suppressed.primId[at(60, 100)] < 0,
          "a suppressed edge goes, a forced one too");
    setPairs(panel, "line:suppressedEdges", {});
    setPairs(panel, "line:forcedEdges", {0, 5, 7, 99});
    const Result diagonal = viewport.render();
    check(diagonal.segments == plain + 1, "a forced pair may cross a face, and one off the mesh is left out");

    // A right angle, seen from the front: a crease, unless it is conditional.
    UsdStageRefPtr folded = newStage();
    UsdGeomMesh mesh = addPanel(folded, "/Fold", 2.0f, 0.0f);
    mesh.GetPointsAttr().Set(VtVec3fArray{GfVec3f(-2, -2, -2), GfVec3f(0, -2, 0), GfVec3f(2, -2, -2),
                                          GfVec3f(-2, 2, -2), GfVec3f(0, 2, 0), GfVec3f(2, 2, -2)});
    Viewport front(folded, SdfPath("/Camera"));
    check(front.render().primId[at(100, 100)] >= 0, "a fold is a crease");
    setPairs(mesh, "line:conditionalEdges", {1, 4});
    check(front.render().primId[at(100, 100)] < 0, "but not where it is conditional");
    front.set("line:creaseAngle", VtValue(100.0f));
    setPairs(mesh, "line:conditionalEdges", {});
    check(front.render().primId[at(100, 100)] < 0, "nor below the crease angle");
}

void testOcclusion()
{
    std::printf("-- one object before another\n");
    UsdStageRefPtr stage = newStage();
    addPanel(stage, "/Back", 3.0f, -1.0f);
    UsdGeomMesh cover = addPanel(stage, "/Cover", 1.0f, 1.0f);
    UsdGeomXformCommonAPI(cover).SetTranslate(GfVec3d(-3, 0, 0));
    Viewport viewport(stage, SdfPath("/Camera"));
    const Result covered = viewport.render();
    // The back's left border is at x = 40, behind the cover for y from 80 to 120.
    check(covered.primId[at(40, 60)] >= 0 && covered.primId[at(40, 140)] >= 0, "visible beside the cover");
    check(covered.primId[at(40, 90)] < 0 && covered.primId[at(40, 110)] < 0, "hidden behind it");
    // Six borders each, one of them in two pieces.
    check(covered.segments == 13, "and cut in two: " + std::to_string(covered.segments));
    UsdGeomXformCommonAPI(cover).SetTranslate(GfVec3d(3, 0, 0));
    check(viewport.render().primId[at(40, 100)] >= 0, "back once the cover has moved");
    UsdGeomImageable(cover).MakeInvisible();
    check(viewport.render().segments == 6, "an invisible cover hides nothing and has no lines");
    stage->RemovePrim(SdfPath("/Back"));
    check(viewport.render().segments == 0, "nothing is left of a removed mesh");
}

void testNearPlane()
{
    std::printf("-- an object through the near plane\n");
    UsdStageRefPtr stage = newStage();
    addPanel(stage, "/Back", 4.0f, -1.0f);
    // A ramp from z = 5 at the bottom to z = 13 at the top. The near plane is at z = 9, halfway:
    // what is before it hides nothing. The back's left border is behind it.
    UsdGeomMesh ramp = addPanel(stage, "/Ramp", 2.0f, 0.0f);
    ramp.GetPointsAttr().Set(VtVec3fArray{GfVec3f(-6, -4, 5), GfVec3f(-4, -4, 5), GfVec3f(-2, -4, 5),
                                          GfVec3f(-6, 4, 13), GfVec3f(-4, 4, 13), GfVec3f(-2, 4, 13)});
    const Result parallel = Viewport(stage, SdfPath("/Camera")).render();
    check(parallel.primId[at(20, 60)] < 0 && parallel.primId[at(20, 95)] < 0, "hidden by the part behind it");
    check(parallel.primId[at(20, 105)] >= 0 && parallel.primId[at(20, 140)] >= 0, "not by the part before it");

    // A floor that goes on behind the camera, over a panel that lies half under it.
    UsdStageRefPtr walk = newStage();
    UsdGeomCamera camera = UsdGeomCamera::Get(walk, SdfPath("/Camera"));
    camera.GetProjectionAttr().Set(UsdGeomTokens->perspective);
    camera.CreateFocalLengthAttr().Set(100.0f);
    UsdGeomMesh floor = addPanel(walk, "/Floor", 2.0f, 0.0f);
    floor.GetPointsAttr().Set(VtVec3fArray{GfVec3f(-50, -1, 30), GfVec3f(0, -1, 30), GfVec3f(50, -1, 30),
                                           GfVec3f(-50, -1, -2), GfVec3f(0, -1, -2), GfVec3f(50, -1, -2)});
    addPanel(walk, "/Panel", 3.0f, -5.0f);
    const Result inside = Viewport(walk, SdfPath("/Camera")).render();
    // The panel's left border is at x = 100 - 200 * 3 / 15 = 60, and the floor ends at y = 83.
    check(inside.primId[at(60, 120)] >= 0 && inside.primId[at(60, 90)] >= 0, "visible above the floor");
    check(inside.primId[at(60, 78)] < 0 && inside.primId[at(60, 65)] < 0, "hidden below it");
}

void testInstances(const std::string& scenes)
{
    std::printf("-- instances\n");
    UsdStageRefPtr stage = UsdStage::Open(scenes + "/bricks.usda");
    Viewport viewport(stage, SdfPath("/World/Camera"));
    const Result result = viewport.render();
    const std::set<int> instances(result.instanceId.begin(), result.instanceId.end());
    check(instances == std::set<int>{-1, 0, 1, 2, 3, 4, 5, 6, 7}, "all eight studs have lines");
}

void testPicking(const std::string& scenes)
{
    std::printf("-- picking\n");
    if (!engineParameters().gpuEnabled)
    {
        // Hydra's own pick task, which a viewport picks with, reads the ids through the device.
        std::printf("skipped: picking needs a graphics device\n");
        std::exit(kSkipped);
    }
    UsdStageRefPtr stage = UsdStage::Open(scenes + "/bricks.usda");
    Viewport viewport(stage, SdfPath("/World/Camera"));
    const Result result = viewport.render();

    int hits = 0, tried = 0;
    bool consistent = true;
    std::map<int, SdfPath> pathOf;
    std::set<std::string> prims;
    for (int i = 0, seen = 0; i < kSize * kSize; ++i)
    {
        if (result.primId[size_t(i)] < 0 || seen++ % 20 != 0)
            continue;
        ++tried;
        int instance = -1;
        const SdfPath path = viewport.pick(i % kSize, i / kSize, &instance);
        if (path.IsEmpty())
            continue;
        ++hits;
        prims.insert(path.GetName());
        // Where the pixels around have the same line, the pick can only be this one.
        bool alone = true;
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx)
            {
                const size_t other = at(std::clamp(i % kSize + dx, 0, kSize - 1), std::clamp(i / kSize + dy, 0, kSize - 1));
                alone &= result.primId[other] < 0 || (result.primId[other] == result.primId[size_t(i)] &&
                                                      result.instanceId[other] == result.instanceId[size_t(i)]);
            }
        if (!alone)
            continue;
        consistent &= pathOf.emplace(result.primId[size_t(i)], path).first->second == path;
        consistent &= path.GetName() != "Stud" || instance == result.instanceId[size_t(i)];
    }
    std::string names;
    for (const std::string& name : prims)
        names += " " + name;
    check(tried > 5 && hits == tried, "picks at a line: " + std::to_string(hits) + " of " + std::to_string(tried));
    check(consistent && !pathOf.empty(), "the prim and the instance are those of the id buffers");
    check(prims.size() >= 3, "finds the prims:" + names);
    int instance = -1;
    check(viewport.pick(3, 3, &instance).IsEmpty(), "picks nothing beside the lines");
}

void testNestedInstances()
{
    std::printf("-- instancers in instancers, and mirrored\n");
    UsdStageRefPtr stage = newStage();
    UsdGeomPointInstancer outer = UsdGeomPointInstancer::Define(stage, SdfPath("/Outer"));
    UsdGeomPointInstancer inner = UsdGeomPointInstancer::Define(stage, SdfPath("/Outer/Inner"));
    UsdGeomCube cube = UsdGeomCube::Define(stage, SdfPath("/Outer/Inner/Cube"));
    cube.CreateSizeAttr().Set(0.5);
    inner.CreatePrototypesRel().SetTargets({cube.GetPath()});
    inner.CreateProtoIndicesAttr().Set(VtIntArray{0, 0});
    inner.CreatePositionsAttr().Set(VtVec3fArray{GfVec3f(-0.5f, 0, 0), GfVec3f(0.5f, 0, 0)});
    outer.CreatePrototypesRel().SetTargets({inner.GetPath()});
    outer.CreateProtoIndicesAttr().Set(VtIntArray{0, 0, 0});
    outer.CreatePositionsAttr().Set(VtVec3fArray{GfVec3f(0, -3, 0), GfVec3f(0, 0, 0), GfVec3f(0, 3, 0)});
    // Mirrored, turned by 90 degrees and twice as large.
    outer.CreateScalesAttr().Set(VtVec3fArray{GfVec3f(-1, 1, 1), GfVec3f(1), GfVec3f(2)});
    outer.CreateOrientationsAttr().Set(
        VtQuathArray{GfQuath(1), GfQuath(GfHalf(float(M_SQRT1_2)), 0, 0, GfHalf(float(M_SQRT1_2))), GfQuath(1)});
    Viewport viewport(stage, SdfPath("/Camera"));
    const Result result = viewport.render();
    std::set<int> instances(result.instanceId.begin(), result.instanceId.end());
    check(instances.size() == 7, "two times three instances: " + std::to_string(instances.size() - 1));
    // The left border of a cube 0.5 wide at (-0.5, -3), (0, -0.5) and (-1, 3), the last doubled.
    check(result.primId[at(85, 40)] >= 0, "the mirrored one is in place");
    check(result.primId[at(95, 90)] >= 0 && result.primId[at(85, 100)] < 0, "the turned one too");
    check(result.primId[at(70, 160)] >= 0 && result.primId[at(80, 160)] < 0, "and the large one");
}

void testEditsWhileRendering()
{
    std::printf("-- edits while rendering\n");
    UsdStageRefPtr stage = newStage();
    // A wavy sheet of a quarter of a million faces, to keep the renderer busy.
    constexpr int kSide = 500;
    VtVec3fArray points;
    VtIntArray counts, indices;
    for (int y = 0; y <= kSide; ++y)
        for (int x = 0; x <= kSide; ++x)
        {
            const float u = 8.0f * float(x) / kSide - 4.0f, v = 8.0f * float(y) / kSide - 4.0f;
            points.push_back(GfVec3f(u, v, 0.4f * std::sin(6.0f * u) * std::cos(5.0f * v)));
            if (x < kSide && y < kSide)
            {
                const int p = y * (kSide + 1) + x;
                counts.push_back(4);
                for (int i : {p, p + 1, p + kSide + 2, p + kSide + 1})
                    indices.push_back(i);
            }
        }
    UsdGeomMesh sheet = UsdGeomMesh::Define(stage, SdfPath("/Sheet"));
    sheet.CreatePointsAttr().Set(points);
    sheet.CreateFaceVertexCountsAttr().Set(counts);
    sheet.CreateFaceVertexIndicesAttr().Set(indices);
    UsdGeomMesh panel = addPanel(stage, "/Panel", 1.0f, 2.0f);

    const auto pose = [&](int i) {
        UsdGeomXformCommonAPI(sheet).SetRotate(GfVec3f(40.0f + float(i), 0, 0));
        UsdGeomXformCommonAPI(panel).SetTranslate(GfVec3d(0.02 * i, 0, 3));
    };
    pose(0);
    Viewport viewport(stage, SdfPath("/Camera"));
    for (int i = 0; i < 60; ++i)
    {
        pose(i);
        if (i % 7 == 0)
            setPairs(panel, "line:forcedEdges", {1, 4, i % 6, 5});
        if (i % 11 == 0)
            stage->RemovePrim(SdfPath("/Extra"));
        else
            addPanel(stage, "/Extra", 0.5f, 4.0f + 0.01f * float(i));
        viewport.step();
        std::this_thread::sleep_for(std::chrono::milliseconds(i % 5 * 3));
    }
    const Result edited = viewport.render();
    Viewport fresh(stage, SdfPath("/Camera"));
    const Result expected = fresh.render();
    std::printf("     %.1f ms for the last frame\n", expected.seconds * 1000.0);
    check(edited.segments > 100, "the sheet has contours: " + std::to_string(edited.segments));
    check(edited.color == expected.color && edited.depth == expected.depth && edited.elementId == expected.elementId,
          "ends in the picture a new renderer makes");
}

}  // namespace

int main(int argc, char** argv)
{
    // One case, so that they can run at the same time: <case> <scenes folder> <line:visibility>.
    const std::string name = argc > 1 ? argv[1] : "";
    const std::string scenes = argc > 2 ? argv[2] : "tests/scenes";
    if (argc > 3)
        method = argv[3];
    const std::map<std::string, std::function<void()>> cases = {
        {"cube", [&] { testCube(scenes); }},
        {"geometry", testGeometry},
        {"authored_edges", testAuthoredEdges},
        {"occlusion", testOcclusion},
        {"near_plane", testNearPlane},
        {"instances", [&] { testInstances(scenes); }},
        {"picking", [&] { testPicking(scenes); }},
        {"nested_instances", testNestedInstances},
        {"edits_while_rendering", testEditsWhileRendering},
    };
    const auto found = cases.find(name);
    if (found == cases.end())
    {
        std::printf("no case named '%s'\n", name.c_str());
        return 2;
    }
    found->second();
    std::printf("%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
