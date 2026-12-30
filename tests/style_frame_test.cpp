// Tests for full-frame stylization: classical Metal styles and optional end-to-end Hydra
// integration with hdUcr (when hdUcr is on PXR_PLUGINPATH_NAME).
#include "core/styleFrame.h"
#include "core/styleMetal.h"
#include "viewport.h"

#include <pxr/imaging/hd/rendererPluginRegistry.h>
#include <pxr/usd/usdGeom/cube.h>
#include <pxr/usd/usdLux/distantLight.h>
#include <pxr/usd/usdLux/domeLight.h>
#include <pxr/usd/usdRender/settings.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace {

int fail(const char* msg)
{
    std::cerr << "FAIL: " << msg << "\n";
    return 1;
}

usdcc_npr::StyleBuffers makeSyntheticBuffers(int w, int h)
{
    usdcc_npr::StyleBuffers b;
    b.reset(w, h);
    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            const size_t p = size_t(y) * size_t(w) + size_t(x);
            const bool leftObj = x >= w / 8 && x < w / 2 && y >= h / 8 && y < (7 * h) / 8;
            const bool rightObj = x >= w / 2 && x < (7 * w) / 8 && y >= h / 8 && y < (7 * h) / 8;
            if (!leftObj && !rightObj)
                continue;

            const float grad = float(x) / float(w);
            const float light = 0.15f + 1.4f * grad;
            GfVec3f albedo = leftObj ? GfVec3f(0.75f, 0.22f, 0.18f) : GfVec3f(0.18f, 0.45f, 0.72f);
            GfVec3f direct = albedo * light;
            GfVec3f indirect = albedo * 0.18f;
            GfVec3f spec = (std::abs(x - (5 * w) / 8) < 10 && std::abs(y - h / 2) < 10) ? GfVec3f(0.9f) : GfVec3f(0.0f);
            GfVec3f beauty = direct + indirect + spec;

            b.color[p * 4 + 0] = beauty[0];
            b.color[p * 4 + 1] = beauty[1];
            b.color[p * 4 + 2] = beauty[2];
            b.color[p * 4 + 3] = 1.0f;

            b.albedo[p * 3 + 0] = albedo[0];
            b.albedo[p * 3 + 1] = albedo[1];
            b.albedo[p * 3 + 2] = albedo[2];

            b.directDiffuse[p * 3 + 0] = direct[0];
            b.directDiffuse[p * 3 + 1] = direct[1];
            b.directDiffuse[p * 3 + 2] = direct[2];

            b.indirectDiffuse[p * 3 + 0] = indirect[0];
            b.indirectDiffuse[p * 3 + 1] = indirect[1];
            b.indirectDiffuse[p * 3 + 2] = indirect[2];

            b.specular[p * 3 + 0] = spec[0];
            b.specular[p * 3 + 1] = spec[1];
            b.specular[p * 3 + 2] = spec[2];

            b.normal[p * 3 + 0] = leftObj ? -0.35f : 0.35f;
            b.normal[p * 3 + 1] = 0.2f;
            b.normal[p * 3 + 2] = 0.91f;

            b.depth[p] = leftObj ? 0.35f : 0.55f;
            b.primId[p] = leftObj ? 1 : 2;
        }
    }
    b.linesColor.assign(size_t(w) * size_t(h) * 4, 0.0f);
    for (int y = h / 8; y < (7 * h) / 8; ++y)
    {
        const size_t p = size_t(y) * size_t(w) + size_t(w / 2);
        b.linesColor[p * 4 + 3] = 1.0f;
    }
    return b;
}

int testMetalWatercolor()
{
    if (!usdcc_npr::metalStyleAvailable())
        return kSkipped;
    const int w = 128, h = 96;
    const usdcc_npr::StyleBuffers b = makeSyntheticBuffers(w, h);
    usdcc_npr::FrameStyleSettings s;
    s.mode = usdcc_npr::FrameStyleMode::kWatercolor;
    s.brushSize = 4.0f;
    s.granulation = 0.6f;
    s.edgeDarkening = 0.8f;
    s.wetness = 0.35f;
    s.seed = 7;

    const usdcc_npr::StylizedResult r1 = usdcc_npr::stylizeFrameMetal(b, s);
    if (!r1.ok)
        return fail(r1.error.c_str());
    const usdcc_npr::StylizedResult r2 = usdcc_npr::stylizeFrameMetal(b, s);
    if (!r2.ok || r1.color != r2.color)
        return fail("watercolor Metal kernel is not deterministic");

    const auto lumaAt = [&](int x, int y) {
        const size_t p = size_t(y) * size_t(w) + size_t(x);
        return 0.2126f * r1.color[p * 4 + 0] + 0.7152f * r1.color[p * 4 + 1] + 0.0722f * r1.color[p * 4 + 2];
    };
    const float interior = lumaAt(w / 4, h / 2);
    const float edge = lumaAt(w / 2 - 1, h / 2);
    if (interior <= 0.01f)
        return fail("watercolor interior is unexpectedly black");
    if (!(edge < interior))
        return fail("watercolor edge darkening did not darken boundary pixel");
    return 0;
}

int testMetalPainterly()
{
    if (!usdcc_npr::metalStyleAvailable())
        return kSkipped;
    const int w = 128, h = 96;
    const usdcc_npr::StyleBuffers b = makeSyntheticBuffers(w, h);
    usdcc_npr::FrameStyleSettings s;
    s.mode = usdcc_npr::FrameStyleMode::kPainterly;
    s.brushSize = 5.0f;
    s.lightSteps = 4;
    s.shadowCoolness = 0.5f;
    s.granulation = 0.4f;
    s.seed = 3;

    usdcc_npr::StylizedResult r = usdcc_npr::stylizeFrameMetal(b, s);
    if (!r.ok)
        return fail(r.error.c_str());

    const size_t mid = size_t(h / 2) * size_t(w) + size_t(w / 4);
    if (r.color[mid * 4 + 3] < 0.9f || r.color[mid * 4 + 0] <= 0.01f)
        return fail("painterly interior pixel missing color");

    const size_t lineIdx = size_t(h / 2) * size_t(w) + size_t(w / 2);
    const float before = r.color[lineIdx * 4 + 0] + r.color[lineIdx * 4 + 1] + r.color[lineIdx * 4 + 2];
    usdcc_npr::compositeLinesOver(b.linesColor, 0.8f, &r.color);
    const float after = r.color[lineIdx * 4 + 0] + r.color[lineIdx * 4 + 1] + r.color[lineIdx * 4 + 2];
    if (!(after < before * 0.5f))
        return fail("compositeLinesOver did not blend dark line over stylized frame");
    return 0;
}

int testMetalAllStyles()
{
    if (!usdcc_npr::metalStyleAvailable())
        return kSkipped;
    const int w = 128, h = 96;
    const usdcc_npr::StyleBuffers b = makeSyntheticBuffers(w, h);

    const std::pair<const char*, usdcc_npr::FrameStyleMode> modes[] = {
        {"watercolor", usdcc_npr::FrameStyleMode::kWatercolor},
        {"painterly", usdcc_npr::FrameStyleMode::kPainterly},
        {"comic", usdcc_npr::FrameStyleMode::kComic},
        {"cel", usdcc_npr::FrameStyleMode::kCel},
        {"ligneClaire", usdcc_npr::FrameStyleMode::kLigneClaire},
        {"gouache", usdcc_npr::FrameStyleMode::kGouache},
        {"oil", usdcc_npr::FrameStyleMode::kOil},
        {"sumie", usdcc_npr::FrameStyleMode::kSumie},
        {"hatching", usdcc_npr::FrameStyleMode::kHatching},
        {"woodblock", usdcc_npr::FrameStyleMode::kWoodblock},
        {"pastel", usdcc_npr::FrameStyleMode::kPastel},
        {"pixel", usdcc_npr::FrameStyleMode::kPixel},
    };

    std::vector<std::vector<float>> outputs;
    for (const auto& [name, mode] : modes)
    {
        usdcc_npr::FrameStyleSettings s;
        s.mode = mode;
        s.brushSize = 5.0f;
        s.granulation = 0.5f;
        s.edgeDarkening = 0.6f;
        s.wetness = 0.4f;
        s.paperScale = 4.0f;
        s.lightSteps = 4;
        s.shadowCoolness = 0.4f;
        s.seed = 11;

        const usdcc_npr::StylizedResult r1 = usdcc_npr::stylizeFrameMetal(b, s, {}, true);
        if (!r1.ok)
        {
            std::cerr << "FAIL (" << name << "): " << r1.error << "\n";
            return 1;
        }
        const usdcc_npr::StylizedResult r2 = usdcc_npr::stylizeFrameMetal(b, s, {}, true);
        if (!r2.ok || r1.color != r2.color)
        {
            std::cerr << "FAIL (" << name << "): non-deterministic output\n";
            return 1;
        }
        int finiteNonBlack = 0;
        for (size_t p = 0; p < size_t(w) * size_t(h); ++p)
        {
            const float* px = &r1.color[p * 4];
            if (!std::isfinite(px[0]) || !std::isfinite(px[1]) || !std::isfinite(px[2]) || !std::isfinite(px[3]))
            {
                std::cerr << "FAIL (" << name << "): non-finite pixel\n";
                return 1;
            }
            if (px[3] > 0.5f && (px[0] > 0.02f || px[1] > 0.02f || px[2] > 0.02f))
                ++finiteNonBlack;
        }
        if (finiteNonBlack < 1000)
        {
            std::cerr << "FAIL (" << name << "): too few colored pixels (" << finiteNonBlack << ")\n";
            return 1;
        }
        // Verify each style produces a distinct visual result from every other style.
        for (size_t prev = 0; prev < outputs.size(); ++prev)
        {
            if (outputs[prev] == r1.color)
            {
                std::cerr << "FAIL (" << name << "): identical output to " << modes[prev].first << "\n";
                return 1;
            }
        }
        outputs.push_back(r1.color);
    }
    return 0;
}

int testMetalStylit()
{
    if (!usdcc_npr::metalStyleAvailable())
        return kSkipped;
    const int w = 160, h = 120;
    const usdcc_npr::StyleBuffers b = makeSyntheticBuffers(w, h);

    const char* presets[] = {"oil_impasto", "watercolor_wash", "colored_pencil",
                             "arcane_gouache", "charcoal_sketch", "gold_lacquer"};
    std::vector<std::vector<float>> outputs;
    for (const char* preset : presets)
    {
        usdcc_npr::FrameStyleSettings s;
        s.mode = usdcc_npr::FrameStyleMode::kStylit;
        s.stylitPreset = preset;
        s.stylitUniformity = 0.5f;
        s.stylitStyleWeight = 0.45f;
        s.stylitColorPreserve = 0.75f;
        s.stylitPatchScale = 1.0f;
        s.seed = 5;

        const usdcc_npr::StylizedResult r1 = usdcc_npr::stylizeFrameMetal(b, s, {}, true);
        if (!r1.ok)
        {
            std::cerr << "FAIL (stylit/" << preset << "): " << r1.error << "\n";
            return 1;
        }
        const usdcc_npr::StylizedResult r2 = usdcc_npr::stylizeFrameMetal(b, s, {}, true);
        if (!r2.ok || r1.color != r2.color)
        {
            std::cerr << "FAIL (stylit/" << preset << "): non-deterministic output\n";
            return 1;
        }
        int finiteNonBlack = 0;
        for (size_t p = 0; p < size_t(w) * size_t(h); ++p)
        {
            const float* px = &r1.color[p * 4];
            if (!std::isfinite(px[0]) || !std::isfinite(px[1]) || !std::isfinite(px[2]) || !std::isfinite(px[3]))
            {
                std::cerr << "FAIL (stylit/" << preset << "): non-finite pixel\n";
                return 1;
            }
            if (px[3] > 0.5f && (px[0] > 0.02f || px[1] > 0.02f || px[2] > 0.02f))
                ++finiteNonBlack;
        }
        if (finiteNonBlack < 2000)
        {
            std::cerr << "FAIL (stylit/" << preset << "): too few colored pixels (" << finiteNonBlack << ")\n";
            return 1;
        }
        for (size_t prev = 0; prev < outputs.size(); ++prev)
        {
            if (outputs[prev] == r1.color)
            {
                std::cerr << "FAIL (stylit/" << preset << "): identical output to " << presets[prev] << "\n";
                return 1;
            }
        }
        outputs.push_back(r1.color);
    }

    usdcc_npr::FrameStyleSettings sPure;
    sPure.mode = usdcc_npr::FrameStyleMode::kStylit;
    sPure.stylitPreset = "charcoal_sketch";
    sPure.stylitColorPreserve = 0.0f;
    const usdcc_npr::StylizedResult rPure = usdcc_npr::stylizeFrameMetal(b, sPure, {}, false);
    sPure.stylitColorPreserve = 1.0f;
    const usdcc_npr::StylizedResult rPreserve = usdcc_npr::stylizeFrameMetal(b, sPure, {}, false);
    if (!rPure.ok || !rPreserve.ok || rPure.color == rPreserve.color)
        return fail("stylit colorPreserve had no effect");
    return 0;
}

// Smoke in front of a wall (id 5) and of the background, as a path tracer sees it: a pixel is of the smoke or of what is
// behind it by chance, the less often of the smoke the further from its middle. A pole (id 7) stands before it all.
// `smoke` says whether there is any.
usdcc_npr::StyleBuffers makeSmokeBuffers(int w, int h, bool smoke, bool objects)
{
    usdcc_npr::StyleBuffers b;
    b.reset(w, h);
    std::mt19937 random(1);
    std::uniform_real_distribution<float> chance(0.0f, 1.0f);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const size_t p = size_t(y) * size_t(w) + size_t(x);
            for (int c = 0; c < 3; ++c)
                b.color[p * 4 + size_t(c)] = b.albedo[p * 3 + size_t(c)] = 0.4f;
            b.color[p * 4 + 3] = 1.0f;
            if (objects && y < h / 2)
            {
                b.primId[p] = 5;
                b.depth[p] = 0.9f;
            }
            const float distance = std::hypot(float(x - w / 2), float(y - h / 2)) / float(h / 2);
            const float met = chance(random), where = chance(random);
            if (smoke && met < 1.6f * (1.0f - distance))
            {
                b.primId[p] = 3;
                b.depth[p] = 0.6f + 0.2f * where;
            }
            if (objects && std::abs(x - w / 2) < 2)
            {
                b.primId[p] = 7;
                b.depth[p] = 0.2f;
            }
        }
    if (smoke)
        b.volumeIds = {3};
    return b;
}

int testSettleVolumes()
{
    const int w = 160, h = 120;
    const usdcc_npr::StyleBuffers b = makeSmokeBuffers(w, h, true, true);
    std::vector<int32_t> ids;
    std::vector<float> depth;
    usdcc_npr::settleVolumes(b, &ids, &depth);
    if (ids.size() != b.primId.size() || depth.size() != b.depth.size())
        return fail("settled ids have another size");
    const auto changes = [&](const std::vector<int32_t>& of) {
        int count = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 1; x < w; ++x)
                count += of[size_t(y) * w + x] != of[size_t(y) * w + x - 1];
        return count;
    };
    std::cout << "changes of id along rows: " << changes(b.primId) << ", settled " << changes(ids) << "\n";
    // The pole has two in every row, and the smoke has two. Its outline is not quite smooth.
    if (changes(b.primId) < 2000 || changes(ids) > h * 8)
        return fail("settled ids are still noise");
    const auto at = [&](int x, int y) { return ids[size_t(y) * w + x]; };
    if (at(w / 2 + 10, h / 2 + 5) != usdcc_npr::kVolumeId || at(w / 2 - 10, h / 2 - 5) != usdcc_npr::kVolumeId)
        return fail("the middle of the smoke is not smoke");
    if (at(3, 3) != 5 || at(3, h - 3) != -1)
        return fail("what is beside the smoke has changed");
    for (int y = h / 4; y < 3 * h / 4; ++y)
        if (at(w / 2, y) != -3 - 7)
            return fail("the pole is not in front of the smoke");
    for (size_t p = 0; p < ids.size(); ++p)
    {
        if (ids[p] == 3)
            return fail("the volume's own id is left");
        if ((ids[p] == 5 && depth[p] != 0.9f) || (ids[p] == -1 && depth[p] != 1.0f))
            return fail("thin smoke has not the depth of what is behind it");
    }

    usdcc_npr::StyleBuffers none = b;
    none.volumeIds.clear();
    usdcc_npr::settleVolumes(none, &ids, &depth);
    if (ids != none.primId || depth != none.depth)
        return fail("ids change without a volume");
    return 0;
}

// Smoke of the color of what is behind it does not show: no style draws an edge around it, or speckles in it.
int testMetalSmoke()
{
    if (!usdcc_npr::metalStyleAvailable())
        return kSkipped;
    const int w = 160, h = 120;
    const usdcc_npr::StyleBuffers smoke = makeSmokeBuffers(w, h, true, false);
    const usdcc_npr::StyleBuffers clear = makeSmokeBuffers(w, h, false, false);
    using Mode = usdcc_npr::FrameStyleMode;
    int failed = 0;
    for (int mode = int(Mode::kWatercolor); mode <= int(Mode::kStylit); ++mode)
    {
        usdcc_npr::FrameStyleSettings s;
        s.mode = Mode(mode);
        const usdcc_npr::StylizedResult with = usdcc_npr::stylizeFrameMetal(smoke, s);
        // Smoke has no albedo for the flat areas of ligne claire, so these are of another color there.
        const bool flat = s.mode == Mode::kLigneClaire;
        if (flat)
            s.edgeDarkening = 0.0f;
        const usdcc_npr::StylizedResult without = usdcc_npr::stylizeFrameMetal(flat ? smoke : clear, s);
        if (!with.ok || !without.ok)
            return fail(with.ok ? without.error.c_str() : with.error.c_str());
        int differ = 0;
        for (size_t p = 0; p < with.color.size(); ++p)
            differ += std::abs(with.color[p] - without.color[p]) > 0.02f;
        std::cout << "style " << mode << ": " << differ << " values differ\n";
        failed += differ > 0;
    }
    return failed ? fail("smoke has edges") : 0;
}

int testHydraUcr(const std::string& modeStr)
{
    if (!HdRendererPluginRegistry::GetInstance().GetOrCreateRendererPlugin(TfToken("HdUcrRendererPlugin")))
        return kSkipped;

    UsdStageRefPtr stage = newStage();
    UsdGeomCube cube = UsdGeomCube::Define(stage, SdfPath("/Box"));
    cube.CreateSizeAttr().Set(4.0);
    cube.CreateDisplayColorAttr().Set(VtVec3fArray{GfVec3f(0.8f, 0.3f, 0.2f)});
    UsdGeomXformCommonAPI(cube).SetRotate(GfVec3f(25.0f, 35.0f, 0.0f));

    UsdLuxDistantLight sun = UsdLuxDistantLight::Define(stage, SdfPath("/Sun"));
    sun.CreateIntensityAttr().Set(5.0f);
    UsdLuxDomeLight dome = UsdLuxDomeLight::Define(stage, SdfPath("/Dome"));
    dome.CreateIntensityAttr().Set(0.7f);

    UsdRenderSettings rs = UsdRenderSettings::Define(stage, SdfPath("/Render/Settings"));
    rs.GetPrim().CreateAttribute(TfToken("npr:style:mode"), SdfValueTypeNames->Token).Set(TfToken(modeStr));
    rs.GetPrim().CreateAttribute(TfToken("npr:style:baseSamples"), SdfValueTypeNames->Int).Set(8);
    rs.GetPrim().CreateAttribute(TfToken("npr:style:baseDenoise"), SdfValueTypeNames->Bool).Set(false);
    rs.GetPrim().CreateAttribute(TfToken("npr:style:lineMix"), SdfValueTypeNames->Float).Set(0.7f);

    Viewport viewport(stage, SdfPath("/Camera"));
    viewport.activate("/Render/Settings");
    const Result res = viewport.render();
    if (failures > 0)
        return 1;

    int opaqueColored = 0;
    for (int i = 0; i < kSize * kSize; ++i)
    {
        const float* px = &res.color[size_t(i) * 4];
        if (px[3] > 0.5f && (px[0] > 0.05f || px[1] > 0.05f || px[2] > 0.05f))
            ++opaqueColored;
    }
    if (opaqueColored < 1000)
    {
        std::cerr << "FAIL: expected filled stylized pixels for mode=" << modeStr << ", got " << opaqueColored << "\n";
        return 1;
    }
    return 0;
}

// Another style with the lines of the last one: a frame as if it had been drawn at once.
int testHydraSwitch()
{
    if (!HdRendererPluginRegistry::GetInstance().GetOrCreateRendererPlugin(TfToken("HdUcrRendererPlugin")))
        return kSkipped;
    UsdStageRefPtr stage = newStage();
    UsdGeomCube cube = UsdGeomCube::Define(stage, SdfPath("/Box"));
    cube.CreateSizeAttr().Set(4.0);
    UsdGeomXformCommonAPI(cube).SetRotate(GfVec3f(25.0f, 35.0f, 0.0f));
    UsdLuxDomeLight::Define(stage, SdfPath("/Dome")).CreateIntensityAttr().Set(0.7f);

    const auto draw = [&](Viewport& viewport, const char* mode) {
        viewport.set("npr:style:mode", VtValue(TfToken(mode)));
        // Enough for previews on the way.
        viewport.set("npr:style:baseSamples", VtValue(1024));
        viewport.set("npr:style:baseDenoise", VtValue(false));
        viewport.step();
        return viewport.render().color;
    };
    Viewport once(stage, SdfPath("/Camera")), twice(stage, SdfPath("/Camera"));
    const std::vector<float> expected = draw(once, "comic");
    draw(twice, "watercolor");
    const std::vector<float> actual = draw(twice, "comic");
    if (failures > 0)
        return 1;
    double worst = 0.0;
    for (size_t i = 0; i < expected.size(); ++i)
        worst = std::max(worst, double(std::abs(expected[i] - actual[i])));
    std::cout << "largest difference " << worst << "\n";
    return worst > 0.05 ? fail("a style after another one looks different") : 0;
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
        return fail("usage: style_frame_test <metal_watercolor|metal_painterly|metal_all_styles|metal_smoke|settle_volumes|hydra_switch|metal_stylit|hydra_watercolor|hydra_painterly|hydra_stylit|hydra_mode <mode>>");
    const std::string which = argv[1];
    if (which == "metal_watercolor")
        return testMetalWatercolor();
    if (which == "metal_painterly")
        return testMetalPainterly();
    if (which == "metal_all_styles")
        return testMetalAllStyles();
    if (which == "metal_stylit")
        return testMetalStylit();
    if (which == "settle_volumes")
        return testSettleVolumes();
    if (which == "metal_smoke")
        return testMetalSmoke();
    if (which == "hydra_switch")
        return testHydraSwitch();
    if (which == "hydra_watercolor")
        return testHydraUcr("watercolor");
    if (which == "hydra_painterly")
        return testHydraUcr("painterly");
    if (which == "hydra_stylit")
        return testHydraUcr("stylit");
    if (which == "hydra_mode" && argc >= 3)
        return testHydraUcr(argv[2]);
    return fail("unknown test case");
}
