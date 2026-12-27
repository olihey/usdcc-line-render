// Renders one scene of the corpus from each of its cameras and compares the ink with the lines that
// exact arithmetic says are visible.
//
// Usage: corpus_test <scene.usda> <method> <known_failures.txt> [folder for pictures]
// The method is a value of line:visibility.
//
//        corpus_test <scene.usda> <method> --sweep <views> [folder for pictures]
//
// The second way makes up its own cameras: any direction, near and far, whole scenes and small
// parts of them. They are the same ones every time. Pictures are written of those that fail.
//
// "Missing" is the length of visible lines without ink, "extra" that of ink where no line is
// visible, both in pixels. Lines that fall on each other in the picture count as one, so it does
// not matter which of them a renderer draws.
#include "engine.h"
#include "exact_lines.h"

#include <pxr/base/gf/frustum.h>
#include <pxr/base/gf/half.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/tf/pathUtils.h>
#include <pxr/imaging/hd/renderBuffer.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hio/image.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/bboxCache.h>
#include <pxr/usd/usdGeom/camera.h>
#include <pxr/usdImaging/usdImagingGL/engine.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

constexpr int kSize = 900;
constexpr float kWidth = 1.5f;
constexpr double kCreaseAngle = 30.0;
// Between two looks along a line, and how much of each end is left out: where exactly a line ends
// is known to a fraction of a pixel only.
constexpr double kStep = 0.25;
constexpr double kEnd = 0.5;
// A pixel under the middle of a line has at least half of its ink.
constexpr float kInk = 0.4f;
// Ink further than this from every visible line is extra.
constexpr double kReach = 2.0;
// Pixels of a line that may be missing or extra: less than one sees.
constexpr double kAllowed = 1.0;
// More for made-up views: in close-ups far from the origin, lines less than a pixel apart may be
// too close for rounding to tell whether their meshes touch.
constexpr double kAllowedSweep = 3.0;

int failures = 0;

void check(bool ok, const std::string& what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++failures;
}

struct Score
{
    double missing = 0.0, extra = 0.0;
    bool cut = false;  // a line leaves the picture
    std::vector<uint8_t> picture;  // three bytes a pixel, rows from the top

    bool good(double allowed = kAllowed) const { return missing <= allowed && extra <= allowed; }
    std::string text() const
    {
        char buffer[80];
        std::snprintf(buffer, sizeof(buffer), "missing %.1f, extra %.1f", missing, extra);
        return buffer;
    }
};

class Renderer
{
public:
    Renderer(UsdStageRefPtr stage, const std::string& method) : _stage(std::move(stage))
    {
        if (!_engine.SetRendererPlugin(TfToken("HdUlrRendererPlugin")))
        {
            // The engine would go on with another renderer.
            std::printf("FAIL the renderer does not load: is PXR_PLUGINPATH_NAME set?\n");
            std::exit(2);
        }
        _params.clearColor = GfVec4f(0.0f);
        _engine.SetEnablePresentation(false);
        _engine.SetRenderViewport(GfVec4d(0, 0, kSize, kSize));
        _engine.SetRendererAov(HdAovTokens->color);
        _engine.SetRendererSetting(TfToken("line:width"), VtValue(kWidth));
        _engine.SetRendererSetting(TfToken("line:creaseAngle"), VtValue(float(kCreaseAngle)));
        _engine.SetRendererSetting(TfToken("line:visibility"), VtValue(TfToken(method)));
        // The exact answer has the edges of the meshes, however coarse they are.
        _engine.SetRendererSetting(TfToken("line:roundMeshes"), VtValue(TfToken("never")));
        // The exact answer has no lines where solids run into each other. Where they only touch, the
        // renderer must find that there are none.
        const VtDictionary scene = _stage->GetRootLayer()->GetCustomLayerData();
        _engine.SetRendererSetting(TfToken("line:intersection:show"),
                                   VtValue(!VtDictionaryGet<bool>(scene, "corpus:crossings", VtDefault = false)));
    }

    // Coverage, a float a pixel, rows from the bottom.
    std::vector<float> render(const SdfPath& camera, bool hideOccluded)
    {
        _engine.SetRendererSetting(TfToken("line:hideOccluded"), VtValue(hideOccluded));
        _engine.SetCameraPath(camera);
        const auto start = std::chrono::steady_clock::now();
        do
        {
            _engine.Render(_stage->GetPseudoRoot(), _params);
            if (_engine.IsConverged())
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } while (std::chrono::steady_clock::now() - start < std::chrono::seconds(30));

        std::vector<float> coverage(size_t(kSize) * kSize, 0.0f);
        HdRenderBuffer* buffer = _engine.GetAovRenderBuffer(HdAovTokens->color);
        if (!_engine.IsConverged() || !buffer || buffer->GetWidth() != kSize || buffer->GetHeight() != kSize ||
            buffer->GetFormat() != HdFormatFloat16Vec4)
        {
            check(false, "renders " + camera.GetName());
            return coverage;
        }
        buffer->Resolve();
        const auto* data = static_cast<const GfHalf*>(buffer->Map());
        for (size_t p = 0; p < coverage.size(); ++p)
            coverage[p] = float(data[p * 4 + 3]);
        buffer->Unmap();
        return coverage;
    }

private:
    UsdStageRefPtr _stage;
    UsdImagingGLEngine _engine{engineParameters()};
    UsdImagingGLRenderParams _params;
};

Score compare(const std::vector<exact::Line>& visible, const GfMatrix4d& worldToNdc, const std::vector<float>& coverage)
{
    Score score;
    std::vector<uint8_t> nearby(coverage.size(), 0), gap(coverage.size(), 0);
    const auto pixel = [&](const GfVec3d& p) {
        const GfVec3d ndc = worldToNdc.Transform(p);
        return GfVec2d((ndc[0] * 0.5 + 0.5) * kSize, (ndc[1] * 0.5 + 0.5) * kSize);
    };
    const auto inside = [](int x, int y) { return x >= 0 && y >= 0 && x < kSize && y < kSize; };
    for (const exact::Line& line : visible)
    {
        const GfVec2d a = pixel(line.a), b = pixel(line.b);
        const double length = (b - a).GetLength();
        const int steps = std::max(int(std::ceil(length / kStep)), 1);
        for (int i = 0; i <= steps; ++i)
        {
            const GfVec2d p = a + (b - a) * (double(i) / steps);
            const int x = int(std::floor(p[0])), y = int(std::floor(p[1]));
            for (int v = y - 3; v <= y + 3; ++v)
                for (int u = x - 3; u <= x + 3; ++u)
                    if (inside(u, v) && (GfVec2d(u + 0.5, v + 0.5) - p).GetLength() <= kReach)
                        nearby[size_t(v) * kSize + size_t(u)] = 1;
        }
        // The middles of equal pieces between the ends.
        const double inner = length - 2.0 * kEnd;
        const int looks = int(std::ceil(inner / kStep));
        for (int i = 0; i < looks; ++i)
        {
            const GfVec2d p = a + (b - a) * ((kEnd + inner * (i + 0.5) / looks) / length);
            const int x = int(std::floor(p[0])), y = int(std::floor(p[1]));
            if (!inside(x, y))
            {
                score.cut = true;
                continue;
            }
            const size_t at = size_t(y) * kSize + size_t(x);
            if (coverage[at] < kInk && !gap[at])
            {
                gap[at] = 1;  // once, even where several lines lie on each other
                score.missing += 1.0;
            }
        }
    }
    score.picture.resize(coverage.size() * 3);
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
        {
            const size_t p = size_t(y) * kSize + size_t(x);
            const bool extra = coverage[p] > 0.0f && !nearby[p];
            if (extra)
                score.extra += double(coverage[p]) / kWidth;
            const float light = 1.0f - coverage[p];
            const GfVec3f color = gap[p]  ? GfVec3f(1, 0, 0)
                                  : extra ? GfVec3f(light, light, 1)
                                          : GfVec3f(light);
            for (size_t c = 0; c < 3; ++c)
                score.picture[(size_t(kSize - 1 - y) * kSize + size_t(x)) * 3 + c] = uint8_t(color[c] * 255.0f);
        }
    return score;
}

void write(const std::string& path, std::vector<uint8_t>* picture)
{
    HioImage::StorageSpec storage;
    storage.width = kSize;
    storage.height = kSize;
    storage.depth = 1;
    storage.format = HioFormatUNorm8Vec3srgb;
    storage.data = picture->data();
    const HioImageSharedPtr image = HioImage::OpenForWriting(path);
    check(image && image->Write(storage), "writes " + path);
}

// The most a view may miss and draw too much, for those known to fail.
std::map<std::string, Score> readKnown(const std::string& path, const std::string& method, const std::string& scene)
{
    std::map<std::string, Score> known;
    std::ifstream file(path);
    check(file.good(), "reads " + TfGetBaseName(path));
    for (std::string text; std::getline(file, text);)
    {
        std::istringstream line(text.substr(0, text.find('#')));
        std::string by, name, view;
        Score limit;
        if (line >> by >> name >> view >> limit.missing >> limit.extra && by == method &&
            name == scene)
            known[view] = limit;
    }
    return known;
}

// Cameras in random places, in the stage's session layer.
std::vector<UsdGeomCamera> makeUp(const UsdStageRefPtr& stage, int count)
{
    const double grid =
        VtDictionaryGet<double>(stage->GetRootLayer()->GetCustomLayerData(), "corpus:grid", VtDefault = 1.0);
    const GfRange3d box = UsdGeomBBoxCache(UsdTimeCode::Default(), {UsdGeomTokens->default_})
                              .ComputeWorldBound(stage->GetPrimAtPath(SdfPath("/World")))
                              .ComputeAlignedRange();
    const double size = box.GetSize().GetLength();
    // Its numbers, unlike those of the library's distributions, are the same everywhere.
    std::mt19937 random(7);
    const auto between = [&](double low, double high) { return low + (high - low) * (random() / 4294967296.0); };
    const auto whole = [&](int limit) { return int(random() % unsigned(2 * limit + 1)) - limit; };

    stage->SetEditTarget(stage->GetSessionLayer());
    std::vector<UsdGeomCamera> cameras;
    while (int(cameras.size()) < count)
    {
        const int kind = int(cameras.size()) % 4;
        // Small numbers make lines fall on each other, large ones all but do.
        const int limit = kind == 0 ? 2 : kind == 1 ? 9 : 100;
        // One after the other: compilers differ in the order they work out a call's arguments in.
        const int x = whole(limit), y = whole(limit), z = whole(limit);
        const GfVec3i towards(x, y, z);
        if (towards == GfVec3i(0))
            continue;
        const bool perspective = kind == 3;
        const double zoom = random() % 3 == 0 ? between(0.02, 0.3) : 1.05;
        GfVec3d center = box.GetMidpoint();
        if (zoom < 1.0)
            for (int i = 0; i < 3; ++i)
                center[i] = between(box.GetMin()[i], box.GetMax()[i]);
        const double distance = size * (perspective ? between(1.2, 2.5) : random() % 4 == 0 ? 1000.0 : 1.5);
        GfVec3d eye = center + GfVec3d(towards).GetNormalized() * distance;
        if (perspective)
            for (int i = 0; i < 3; ++i)
                eye[i] = std::round(eye[i] / grid) * grid;
        const GfVec3d back = (eye - center).GetNormalized();
        const GfVec3d up = std::abs(back[2]) > 0.99 ? GfVec3d(0, 1, 0) : GfVec3d(0, 0, 1);

        const std::string name = TfStringPrintf("Sweep_%03d", int(cameras.size()));
        UsdGeomCamera camera = UsdGeomCamera::Define(stage, SdfPath("/Cameras/" + name));
        GfMatrix4d toWorld = GfMatrix4d(1.0).SetLookAt(eye, center, up).GetInverse();
        toWorld.SetTranslateOnly(eye);
        camera.MakeMatrixXform().Set(toWorld);
        camera.CreateClippingRangeAttr().Set(GfVec2f(float(perspective ? 0.05 * size : 0.01 * size), float(distance + size)));
        float aperture = float(10.0 * size * zoom);
        if (perspective)
        {
            camera.CreateFocalLengthAttr().Set(50.0f);
            aperture = float(50.0 * size * zoom / distance);
        }
        else
        {
            camera.CreateProjectionAttr().Set(UsdGeomTokens->orthographic);
            camera.GetPrim().CreateAttribute(TfToken("corpus:towards"), SdfValueTypeNames->Int3).Set(towards);
        }
        camera.CreateHorizontalApertureAttr().Set(aperture);
        camera.CreateVerticalApertureAttr().Set(aperture);
        cameras.push_back(camera);
    }
    return cameras;
}

int sweep(const UsdStageRefPtr& stage, const std::string& scene, const std::string& method, int count,
          const char* folder)
{
    Renderer renderer(stage, method);
    int bad = 0;
    for (const UsdGeomCamera& camera : makeUp(stage, count))
    {
        const std::string view = camera.GetPrim().GetName();
        const exact::Result expected = exact::visibleLines(stage, camera, kCreaseAngle);
        if (!expected.error.empty())
        {
            check(false, view + ": " + expected.error);
            continue;
        }
        const GfFrustum frustum = camera.GetCamera(UsdTimeCode::Default()).GetFrustum();
        const GfMatrix4d worldToNdc = frustum.ComputeViewMatrix() * frustum.ComputeProjectionMatrix();
        Score score = compare(expected.visible, worldToNdc, renderer.render(camera.GetPath(), true));
        if (score.good(kAllowedSweep))
            continue;
        ++bad;
        std::printf("bad  %s %s: %s\n", scene.c_str(), view.c_str(), score.text().c_str());
        if (folder)
            write(std::string(folder) + "/" + scene + "_" + view + ".png", &score.picture);
    }
    check(bad == 0, scene + " " + method + ": " + std::to_string(bad) + " of " + std::to_string(count) + " made-up views");
    return failures == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc < 4)
    {
        std::printf("corpus_test <scene.usda> <method> <known_failures.txt> [folder for pictures]\n");
        return 2;
    }
    const std::string scene = TfStringGetBeforeSuffix(TfGetBaseName(argv[1]));
    const std::string method = argv[2];
    const UsdStageRefPtr stage = UsdStage::Open(std::string(argv[1]));
    if (!stage)
        return 2;
    if (std::string(argv[3]) == "--sweep")
        return sweep(stage, scene, method, argc > 4 ? std::atoi(argv[4]) : 100, argc > 5 ? argv[5] : nullptr);
    std::map<std::string, Score> known = readKnown(argv[3], method, scene);
    Renderer renderer(stage, method);

    double secondsExact = 0.0;
    double extraUnhidden = 0.0;
    int views = 0;
    for (const UsdPrim& prim : stage->GetPrimAtPath(SdfPath("/Cameras")).GetChildren())
    {
        const UsdGeomCamera camera(prim);
        const std::string view = prim.GetName();
        const auto start = std::chrono::steady_clock::now();
        const exact::Result expected = exact::visibleLines(stage, camera, kCreaseAngle);
        secondsExact += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        if (!expected.error.empty() || expected.visible.empty())
        {
            check(false, view + ": " + (expected.error.empty() ? "no visible lines" : expected.error));
            continue;
        }
        ++views;
        const GfFrustum frustum = camera.GetCamera(UsdTimeCode::Default()).GetFrustum();
        const GfMatrix4d worldToNdc = frustum.ComputeViewMatrix() * frustum.ComputeProjectionMatrix();

        // Without hiding anything, every visible line has ink: this tells errors in which edges are
        // lines, and where, from errors in what is hidden.
        const Score unhidden = compare(expected.visible, worldToNdc, renderer.render(prim.GetPath(), false));
        check(unhidden.missing <= kAllowed, view + ": all lines are found, " + unhidden.text());
        check(!unhidden.cut, view + ": the scene is inside of the picture");
        extraUnhidden += unhidden.extra;

        Score score = compare(expected.visible, worldToNdc, renderer.render(prim.GetPath(), true));
        const auto limit = known.find(view);
        if (limit == known.end())
            check(score.good(), view + ": " + score.text());
        else
        {
            check(!score.good(), view + ": known to fail, " + score.text() +
                                     (score.good() ? ": it is good now, take it off the list" : ""));
            check(score.missing <= limit->second.missing && score.extra <= limit->second.extra,
                  view + ": no worse than listed, " + limit->second.text());
            known.erase(limit);
        }
        if (argc > 4)
            write(std::string(argv[4]) + "/" + scene + "_" + view + ".png", &score.picture);
    }
    check(views > 0, "the scene has cameras");
    for (const auto& [view, limit] : known)
        check(false, "the list names a view that does not exist: " + view);
    // The comparison has to be able to fail.
    check(extraUnhidden > 10.0, "lines that should be hidden are noticed when nothing is");
    std::printf("exact lines took %.2f s\n%d failed\n", secondsExact, failures);
    return failures == 0 ? 0 : 1;
}
