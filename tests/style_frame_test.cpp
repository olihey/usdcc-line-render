// Tests for full-frame stylization: the styles on each backend of this machine, and end to end through Hydra when hdUcr
// is on PXR_PLUGINPATH_NAME.
#include "core/pixelPalette.h"
#include "core/styleBackend.h"
#include "core/styleEdge.h"
#include "core/styleFrame.h"
#include "core/styleImage.h"
#include "core/styleMix.h"
#include "viewport.h"

#include <pxr/base/gf/vec4f.h>
#include <pxr/base/tf/hash.h>
#include <pxr/base/tf/setenv.h>
#include <pxr/imaging/hd/rendererPluginRegistry.h>
#include <pxr/usd/usdGeom/cube.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdLux/distantLight.h>
#include <pxr/usd/usdLux/domeLight.h>
#include <pxr/usd/usdRender/settings.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <iostream>
#include <random>
#include <set>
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

int testKernelsWatercolor()
{
    const int w = 128, h = 96;
    const usdcc_npr::StyleBuffers b = makeSyntheticBuffers(w, h);
    usdcc_npr::FrameStyleSettings s;
    s.mode = usdcc_npr::FrameStyleMode::kWatercolor;
    s.brushSize = 4.0f;
    s.granulation = 0.6f;
    s.edgeDarkening = 0.8f;
    s.wetness = 0.35f;
    s.seed = 7;

    const usdcc_npr::StylizedResult r1 = usdcc_npr::stylizeWhole(b, s);
    if (!r1.ok)
        return fail(r1.error.c_str());
    const usdcc_npr::StylizedResult r2 = usdcc_npr::stylizeWhole(b, s);
    if (!r2.ok || r1.color != r2.color)
        return fail("watercolor kernel is not deterministic");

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

int testKernelsPainterly()
{
    const int w = 128, h = 96;
    const usdcc_npr::StyleBuffers b = makeSyntheticBuffers(w, h);
    usdcc_npr::FrameStyleSettings s;
    s.mode = usdcc_npr::FrameStyleMode::kPainterly;
    s.brushSize = 5.0f;
    s.lightSteps = 4;
    s.shadowCoolness = 0.5f;
    s.granulation = 0.4f;
    s.seed = 3;

    usdcc_npr::StylizedResult r = usdcc_npr::stylizeWhole(b, s);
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

int testKernelsAllStyles()
{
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

        const usdcc_npr::StylizedResult r1 = usdcc_npr::stylizeWhole(b, s, {}, true);
        if (!r1.ok)
        {
            std::cerr << "FAIL (" << name << "): " << r1.error << "\n";
            return 1;
        }
        const usdcc_npr::StylizedResult r2 = usdcc_npr::stylizeWhole(b, s, {}, true);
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

int testKernelsStylit()
{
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

        const usdcc_npr::StylizedResult r1 = usdcc_npr::stylizeWhole(b, s, {}, true);
        if (!r1.ok)
        {
            std::cerr << "FAIL (stylit/" << preset << "): " << r1.error << "\n";
            return 1;
        }
        const usdcc_npr::StylizedResult r2 = usdcc_npr::stylizeWhole(b, s, {}, true);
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
    const usdcc_npr::StylizedResult rPure = usdcc_npr::stylizeWhole(b, sPure, {}, false);
    sPure.stylitColorPreserve = 1.0f;
    const usdcc_npr::StylizedResult rPreserve = usdcc_npr::stylizeWhole(b, sPure, {}, false);
    if (!rPure.ok || !rPreserve.ok || rPure.color == rPreserve.color)
        return fail("stylit colorPreserve had no effect");
    return 0;
}

int testPalette()
{
    using usdcc_npr::parseHexColors;
    const auto colors = parseHexColors(" #0f380f, 9BBC0F;#ffffff\n");
    if (!colors || colors->size() != 3 || (*colors)[2] != GfVec3f(1.0f) ||
        !GfIsClose((*colors)[1], GfVec3f(155.0f, 188.0f, 15.0f) / 255.0f, 1e-6))
        return fail("colors are read wrong");
    if (!parseHexColors("") || !parseHexColors("")->empty())
        return fail("no text is no colors");
    for (const char* text : {"#fff", "#12345g", "red", "#1234567", "#"})
        if (parseHexColors(text))
            return fail("what is no color is read as one");
    if (usdcc_npr::evenShades(216) != 6 || usdcc_npr::evenShades(215) != 5 || usdcc_npr::evenShades(8) != 2 ||
        usdcc_npr::evenShades(2) != 2)
        return fail("shades of even colors");

    // A picture of three colors has these and no others, however many are asked for.
    std::vector<float> rgba;
    for (int i = 0; i < 3000; ++i)
        for (const float value : {i % 3 == 0 ? 0.5f : 0.0f, i % 3 == 1 ? 0.5f : 0.0f, i % 3 == 2 ? 0.5f : 0.0f, 1.0f})
            rgba.push_back(value);
    if (usdcc_npr::pictureColors(rgba, 16, 0.0f).size() != 3 || usdcc_npr::pictureColors(rgba, 2, 0.0f).size() != 2)
        return fail("the colors of a picture");
    if (usdcc_npr::pictureColors(rgba, 16, 0.5f).size() != 6)
        return fail("the colors of outlines");
    if (usdcc_npr::pictureColors(std::vector<float>(400, 0.0f), 16, 0.5f).size() != 1)
        return fail("the colors of an empty picture");
    return 0;
}

// The colors of the pixels that are not clear.
std::set<std::vector<float>> colorsOf(const std::vector<float>& rgba)
{
    std::set<std::vector<float>> found;
    for (size_t p = 0; p < rgba.size(); p += 4)
        if (rgba[p + 3] > 0.999f)
            found.insert({rgba[p], rgba[p + 1], rgba[p + 2]});
    return found;
}

int testKernelsPixel()
{
    using Palette = usdcc_npr::PixelPalette;
    const int w = 192, h = 128;
    const usdcc_npr::StyleBuffers b = makeSyntheticBuffers(w, h);
    usdcc_npr::FrameStyleSettings s;
    s.mode = usdcc_npr::FrameStyleMode::kPixel;
    const auto draw = [&] { return usdcc_npr::stylizeWhole(b, s); };

    // Blocks are as large as asked for, and of one color.
    for (const int size : {1, 3, 8, 32, 64})
    {
        s.pixel.size = size;
        const usdcc_npr::StylizedResult r = draw();
        if (!r.ok)
            return fail(r.error.c_str());
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                for (int c = 0; c < 4; ++c)
                    if (r.color[size_t(y * w + x) * 4 + size_t(c)] !=
                        r.color[size_t(y / size * size * w + x / size * size) * 4 + size_t(c)])
                        return fail("a block has two colors");
    }

    // No more colors than asked for, with the outline and the dithering.
    s.pixel = {};
    s.pixel.size = 2;
    s.pixel.dither = 1.0f;
    const struct
    {
        Palette palette;
        int colors;
        size_t most;
    } cases[] = {{Palette::kEven, 343, 343},   {Palette::kEven, 27, 27},     {Palette::kEven, 8, 8},
                 {Palette::kPicture, 512, 512}, {Palette::kPicture, 16, 16}, {Palette::kPicture, 4, 4},
                 {Palette::kGrays, 5, 5},       {Palette::kGameBoy, 2, 4},   {Palette::kPico8, 2, 16},
                 {Palette::kCommodore64, 2, 16}};
    for (const auto& each : cases)
    {
        s.pixel.palette = each.palette;
        s.pixel.colors = each.colors;
        const usdcc_npr::StylizedResult r = draw();
        const size_t found = r.ok ? colorsOf(r.color).size() : 0;
        std::cout << "palette " << int(each.palette) << " of " << each.colors << ": " << found << " colors\n";
        if (found < 2 || found > each.most)
            return fail("another number of colors than asked for");
    }

    // A palette of one's own is seen as it was written down.
    s.pixel.palette = Palette::kCustom;
    s.pixel.customColors = {GfVec3f(1.0f, 0.0f, 0.0f), GfVec3f(0.0f, 0.0f, 1.0f)};
    const std::set<std::vector<float>> own = colorsOf(draw().color);
    if (own != std::set<std::vector<float>>{{0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f}})
        return fail("not the colors of the custom palette");

    // Without dithering a flat color stays flat.
    usdcc_npr::StyleBuffers flat = b;
    for (size_t p = 0; p < flat.color.size(); p += 4)
        flat.color[p] = flat.color[p + 1] = flat.color[p + 2] = 0.3f, flat.color[p + 3] = 1.0f;
    s.pixel = {};
    s.pixel.outline = 0.0f;
    s.pixel.colors = 27;
    if (colorsOf(usdcc_npr::stylizeWhole(flat, s).color).size() < 2)
        return fail("dithering does nothing");
    s.pixel.dither = 0.0f;
    if (colorsOf(usdcc_npr::stylizeWhole(flat, s).color).size() != 1)
        return fail("dithering can't be turned off");
    return 0;
}

int testKernelsHatching()
{
    const int w = 256, h = 256;
    // One flat surface of a middle gray.
    usdcc_npr::StyleBuffers b;
    b.reset(w, h);
    for (size_t p = 0; p < size_t(w * h); ++p)
    {
        for (size_t c = 0; c < 3; ++c)
        {
            b.color[p * 4 + c] = b.directDiffuse[p * 3 + c] = 0.12f;
            b.albedo[p * 3 + c] = 0.5f;
        }
        b.color[p * 4 + 3] = 1.0f;
        b.normal[p * 3 + 2] = 1.0f;
        b.depth[p] = 0.5f;
        b.primId[p] = 1;
    }
    usdcc_npr::FrameStyleSettings s;
    s.mode = usdcc_npr::FrameStyleMode::kHatching;
    s.granulation = 0.0f;
    s.hatching.tint = 0.0f;
    s.hatching.layers = 1;
    s.hatching.spacing = 16.0f;
    s.hatching.width = 4.0f;
    s.hatching.inkColor = GfVec3f(1.0f, 0.0f, 0.0f);
    s.hatching.paperColor = GfVec3f(1.0f);
    // How much ink there is, by the green that is missing, and the lines that a row and a column go through.
    struct Ink
    {
        double amount = 0.0;
        int alongRow = 0;
        int alongColumn = 0;
    };
    const auto measure = [&](const usdcc_npr::StyleBuffers& of) {
        const usdcc_npr::StylizedResult r = usdcc_npr::stylizeWhole(of, s);
        Ink ink;
        const auto isInk = [&](int x, int y) { return r.color[size_t(y * w + x) * 4 + 1] < 0.6f; };
        for (size_t p = 0; r.ok && p < size_t(w * h); ++p)
            ink.amount += (1.0 - double(r.color[p * 4 + 1])) / (w * h);
        for (int i = 1; r.ok && i < w; ++i)
        {
            ink.alongRow += isInk(i, 100) && !isInk(i - 1, 100);
            ink.alongColumn += isInk(100, i) && !isInk(100, i - 1);
        }
        std::cout << "ink " << ink.amount << ", lines along a row " << ink.alongRow << ", along a column "
                  << ink.alongColumn << "\n";
        return ink;
    };

    s.hatching.angle = 0.0f;
    const Ink level = measure(b);
    if (level.alongRow > 2 || std::abs(level.alongColumn - 16) > 1)
        return fail("lines at 0 degrees are not level, or not as far apart as asked for");
    s.hatching.angle = 90.0f;
    const Ink upright = measure(b);
    if (upright.alongColumn > 2 || std::abs(upright.alongRow - 16) > 1)
        return fail("lines at 90 degrees are not upright");
    s.hatching.spacing = 32.0f;
    if (std::abs(measure(b).alongRow - 8) > 1)
        return fail("the spacing is not the one asked for");
    s.hatching.spacing = 16.0f;
    s.hatching.width = 8.0f;
    if (measure(b).amount < 1.6 * upright.amount)
        return fail("wider lines have not more ink");
    s.hatching.width = 4.0f;
    s.hatching.layers = 2;
    if (measure(b).amount < 1.3 * upright.amount)
        return fail("a second layer has not more ink");
    s.hatching.layers = 1;

    // The colors: nothing but the two and what is between them.
    const usdcc_npr::StylizedResult r = usdcc_npr::stylizeWhole(b, s);
    for (size_t p = 0; p < r.color.size(); p += 4)
        if (r.color[p] < 0.99f || std::abs(r.color[p + 1] - r.color[p + 2]) > 1e-4f)
            return fail("a color that is neither ink nor paper");

    // On a surface with waves, lines turn with it only as far as `flow` says.
    usdcc_npr::StyleBuffers bent = b;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const size_t p = size_t(y * w + x);
            const float slope = 0.9f * std::sin(0.15f * float(x + y));
            bent.normal[p * 3 + 0] = bent.normal[p * 3 + 1] = slope * 0.7071f;
            bent.normal[p * 3 + 2] = std::sqrt(1.0f - slope * slope);
        }
    s.hatching.outline = 0.0f;
    s.hatching.flow = 0.0f;
    const usdcc_npr::StylizedResult stiff = usdcc_npr::stylizeWhole(bent, s);
    s.hatching.flow = 1.0f;
    const usdcc_npr::StylizedResult turned = usdcc_npr::stylizeWhole(bent, s);
    s.hatching.flow = 0.0f;
    if (!stiff.ok || !turned.ok || stiff.color == turned.color)
        return fail("the flow does nothing");
    if (std::abs(measure(bent).alongRow - upright.alongRow) > 1)
        return fail("without flow, lines turn");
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
int testKernelsSmoke()
{
    const int w = 160, h = 120;
    const usdcc_npr::StyleBuffers smoke = makeSmokeBuffers(w, h, true, false);
    const usdcc_npr::StyleBuffers clear = makeSmokeBuffers(w, h, false, false);
    using Mode = usdcc_npr::FrameStyleMode;
    int failed = 0;
    for (int mode = int(Mode::kWatercolor); mode <= int(Mode::kStylit); ++mode)
    {
        usdcc_npr::FrameStyleSettings s;
        s.mode = Mode(mode);
        const usdcc_npr::StylizedResult with = usdcc_npr::stylizeWhole(smoke, s);
        // Smoke has no albedo for the flat areas of ligne claire, so these are of another color there.
        const bool flat = s.mode == Mode::kLigneClaire;
        if (flat)
            s.edgeDarkening = 0.0f;
        const usdcc_npr::StylizedResult without = usdcc_npr::stylizeWhole(flat ? smoke : clear, s);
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

// Two objects side by side in front of nothing: 1 on the left and 2 on the right, 40 pixels high and wide each.
usdcc_npr::StyleBuffers makeTwoObjects(int w, int h)
{
    usdcc_npr::StyleBuffers b;
    b.reset(w, h);
    b.instanceId.assign(size_t(w) * h, -1);
    for (int y = h / 2 - 20; y < h / 2 + 20; ++y)
        for (int x = w / 2 - 40; x < w / 2 + 40; ++x)
        {
            const size_t p = size_t(y) * w + x;
            const bool isLeft = x < w / 2;
            const float shade = 0.3f + 0.01f * float(y - h / 2 + 20);
            for (int c = 0; c < 3; ++c)
            {
                b.color[p * 4 + c] = shade * (c == (isLeft ? 0 : 2) ? 1.0f : 0.3f);
                b.albedo[p * 3 + c] = c == (isLeft ? 0 : 2) ? 0.8f : 0.2f;
                b.directDiffuse[p * 3 + c] = b.color[p * 4 + c];
            }
            b.color[p * 4 + 3] = 1.0f;
            b.normal[p * 3 + 2] = 1.0f;
            b.depth[p] = 0.5f;
            b.primId[p] = isLeft ? 1 : 2;
        }
    return b;
}

int testObjectStyles()
{
    using Mode = usdcc_npr::FrameStyleMode;
    const int w = 128, h = 96;
    usdcc_npr::StyleBuffers b = makeTwoObjects(w, h);
    std::vector<usdcc_npr::FrameStyleSettings> styles(3);
    styles[1].mode = Mode::kHatching;
    styles[2].mode = Mode::kPixel;
    styles[2].pixel.size = 10;
    const auto at = [&](const std::vector<uint16_t>& found, int x, int y) { return int(found[size_t(y) * w + x]); };

    if (const auto found = usdcc_npr::findPixelStyles(b, styles);
        std::any_of(found.begin(), found.end(), [](uint16_t style) { return style != 0; }))
        return fail("objects have a style that nobody has given them");

    b.objectStyles.ofPrim = {0, 1};
    std::vector<uint16_t> found = usdcc_npr::findPixelStyles(b, styles);
    for (size_t p = 0; p < found.size(); ++p)
        if (found[p] != (b.primId[p] == 1 ? 1 : 0))
            return fail("an object has not the style that it was given, or something else has it");

    // Blocks are whole, also where they reach beyond the object or not quite to its edge.
    b.objectStyles.ofPrim = {0, 1, 2};
    found = usdcc_npr::findPixelStyles(b, styles);
    int beyond = 0, less = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const int cell = styles[2].pixel.size;
            const int middleX = std::min(x / cell * cell + cell / 2, w - 1);
            const int middleY = std::min(y / cell * cell + cell / 2, h - 1);
            const int inMiddle = b.primId[size_t(middleY) * w + middleX];
            const int own = b.primId[size_t(y) * w + x];
            if ((at(found, x, y) == 2) != (inMiddle == 2))
                return fail("a block is not whole");
            beyond += inMiddle == 2 && own != 2;
            less += inMiddle != 2 && own == 2;
        }
    std::cout << "blocks reach over " << beyond << " pixels, and leave out " << less << "\n";
    if (beyond == 0 || less == 0)
        return fail("no block says anything about edges");

    // Instances of one prim, each with its own.
    for (size_t p = 0; p < b.primId.size(); ++p)
        if (b.primId[p] >= 0)
        {
            b.instanceId[p] = b.primId[p] - 1;
            b.primId[p] = 4;
        }
    b.objectStyles = {};
    b.objectStyles.ofInstance[4] = {0, 1};
    found = usdcc_npr::findPixelStyles(b, styles);
    for (size_t p = 0; p < found.size(); ++p)
        if (found[p] != (b.instanceId[p] == 1 ? 1 : 0))
            return fail("an instance has the style of another one");

    // Around smoke with a style there is one area and not noise, and nothing behind it has that style.
    usdcc_npr::StyleBuffers smoke = makeSmokeBuffers(160, 120, true, true);
    smoke.objectStyles.ofPrim = {0, 0, 0, 1};
    found = usdcc_npr::findPixelStyles(smoke, styles);
    int changes = 0;
    for (size_t p = 1; p < found.size(); ++p)
        changes += found[p] != found[p - 1];
    std::cout << "changes of style along rows of smoke: " << changes << "\n";
    if (changes > 120 * 8 || changes == 0)
        return fail("the style of smoke is noise, or is missing");
    if (found[size_t(120 / 2 + 5) * 160 + 160 / 2 + 10] != 1 || found[size_t(3) * 160 + 3] != 0 ||
        found[size_t(120 / 2) * 160 + 160 / 2] != 0)
        return fail("smoke has not its style, or something else has it");

    // Nothing but lines, which needs no kernels.
    std::vector<usdcc_npr::FrameStyleSettings> off(2);
    off[0].lineMix = 1.0f;
    b.linesColor.assign(b.color.size(), 0.0f);
    b.linesColor[size_t(w) * 4 * 10 + 3] = 1.0f;
    const usdcc_npr::MixedResult lines = usdcc_npr::stylizeFrame(b, off, {}, true);
    if (!lines.ok || lines.color != b.linesColor)
        return fail("without any style there is more than the lines");
    return 0;
}

// All the modes that go on beyond their objects.
const std::vector<usdcc_npr::FrameStyleMode> kWithOverhang = {
    usdcc_npr::FrameStyleMode::kWatercolor, usdcc_npr::FrameStyleMode::kSumie,   usdcc_npr::FrameStyleMode::kComic,
    usdcc_npr::FrameStyleMode::kWoodblock,  usdcc_npr::FrameStyleMode::kPastel,  usdcc_npr::FrameStyleMode::kPainterly,
    usdcc_npr::FrameStyleMode::kGouache,    usdcc_npr::FrameStyleMode::kOil,     usdcc_npr::FrameStyleMode::kStylit};

// How far a style goes on beyond its objects, and where. Needs no kernels.
int testObjectEdges()
{
    const int w = 90, h = 70, reach = 13;
    // A disk, a bar at the border of the picture and one pixel alone.
    std::vector<uint8_t> isInside(size_t(w) * h, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            isInside[size_t(y) * w + x] = std::hypot(x - 35, y - 32) < 15 || (x > 80 && y < 20) || (x == 70 && y == 60);
    const usdcc_npr::StyleArea area = usdcc_npr::findArea(isInside, w, h, reach);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            int best = reach * reach + 1;
            for (int v = 0; v < h; ++v)
                for (int u = 0; u < w; ++u)
                    if (isInside[size_t(v) * w + u])
                        best = std::min(best, (u - x) * (u - x) + (v - y) * (v - y));
            const size_t p = size_t(y) * w + x;
            const int32_t at = area.nearest[p];
            if ((at >= 0) != (best <= reach * reach))
                return fail("a pixel is near and should not be, or the other way round");
            if (at >= 0 && (!isInside[size_t(at)] ||
                            std::abs(area.distance(x, y) - std::sqrt(float(best))) > 1e-4f))
                return fail("another pixel of the area is nearer");
        }

    const std::vector<uint8_t> nothing(isInside.size(), 0), everything(isInside.size(), 1);
    for (const usdcc_npr::FrameStyleMode mode : kWithOverhang)
    {
        usdcc_npr::FrameStyleSettings style;
        style.mode = mode;
        style.overhang = 6.0f;
        const usdcc_npr::StyleArea around = usdcc_npr::findArea(isInside, w, h, usdcc_npr::styleReach(style));
        const std::vector<float> cover = usdcc_npr::findCover(around, style, nothing);
        const std::vector<float> hidden = usdcc_npr::findCover(around, style, everything);
        style.overhang = 0.0f;
        const std::vector<float> cut = usdcc_npr::findCover(around, style, nothing);
        int beyond = 0;
        for (size_t i = 0; i < cover.size(); ++i)
        {
            const size_t p = i / 3;
            if (!(cover[i] >= 0.0f && cover[i] <= 1.0f))
                return fail("there is more than all of a style, or less than nothing");
            if (cut[i] != (isInside[p] ? 1.0f : 0.0f))
                return fail("without an overhang a style does not end at the edge");
            if (isInside[p])
                continue;
            if (hidden[i] != 0.0f)
                return fail("a style gets over what is in front");
            beyond += cover[i] > 0.1f;
            if (cover[i] > 0.0f && around.distance(int(p) % w, int(p) / w) > 1.5f * 6.0f + 2.0f)
                return fail("a style gets too far");
        }
        std::cout << "mode " << int(mode) << ": " << beyond << " values beyond the edge\n";
        if (beyond < 100)
            return fail("a style ends at the edge");
    }
    return 0;
}

// What the styles make of that.
int testKernelsEdges()
{
    using Mode = usdcc_npr::FrameStyleMode;
    const int w = 128, h = 96;
    usdcc_npr::StyleBuffers b = makeTwoObjects(w, h);
    b.objectStyles.ofPrim = {0, 1};
    // The other object is as far away, or right in front.
    usdcc_npr::StyleBuffers other = b, inFront = b;
    for (size_t p = 0; p < b.primId.size(); ++p)
    {
        if (b.primId[p] != 2)
            continue;
        for (size_t c = 0; c < 3; ++c)
        {
            other.color[p * 4 + c] = c == 1 ? 3.0f : 0.0f;
            other.albedo[p * 3 + c] = c == 1 ? 1.0f : 0.0f;
        }
        inFront.depth[p] = 0.0f;
    }
    // How many pixels of the other object, and of the background, have paint. One at the edge is softened anyway.
    const auto count = [&](const std::vector<float>& color) {
        std::pair<int, int> found;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                bool isFar = true;
                for (int v = std::max(y - 1, 0); v <= std::min(y + 1, h - 1); ++v)
                    for (int u = std::max(x - 1, 0); u <= std::min(x + 1, w - 1); ++u)
                        isFar = isFar && b.primId[size_t(v) * w + u] != 1;
                const size_t p = size_t(y) * w + x;
                if (isFar && color[p * 4 + 3] > 0.02f)
                    ++(b.primId[p] == 2 ? found.first : found.second);
            }
        return found;
    };
    std::vector<Mode> modes = kWithOverhang;
    for (const Mode mode : {Mode::kCel, Mode::kHatching, Mode::kLigneClaire})
        modes.push_back(mode);
    for (const Mode mode : modes)
    {
        std::vector<usdcc_npr::FrameStyleSettings> styles(2);
        styles[1].mode = mode;
        styles[1].overhang = 8.0f;
        const usdcc_npr::MixedResult drawn = usdcc_npr::stylizeFrame(b, styles);
        const usdcc_npr::MixedResult beside = usdcc_npr::stylizeFrame(other, styles);
        const usdcc_npr::MixedResult behind = usdcc_npr::stylizeFrame(inFront, styles);
        styles[1].overhang = 0.0f;
        const usdcc_npr::MixedResult cut = usdcc_npr::stylizeFrame(b, styles);
        if (!drawn.ok || !beside.ok || !behind.ok || !cut.ok)
            return fail(drawn.error.c_str());
        const std::pair<int, int> free = count(drawn.color), covered = count(behind.color), none = count(cut.color);
        std::cout << "mode " << int(mode) << ": " << free.first << " pixels over the other object, " << free.second
                  << " over nothing; behind it " << covered.first << "\n";
        if (std::any_of(drawn.color.begin(), drawn.color.end(),
                        [](float value) { return !std::isfinite(value) || value < -1e-4f; }))
            return fail("a color that is none");
        if (drawn.color != beside.color)
            return fail("the color of another object gets into a style");
        if (covered.first != 0)
            return fail("paint gets over what is in front");
        if (none.first != 0 || none.second != 0)
            return fail("without an overhang there is paint beyond the edge");
        const bool goesOn = usdcc_npr::styleEdge(mode) != usdcc_npr::StyleEdge::kCut;
        if (goesOn != (free.first > 0 && free.second > 0))
            return fail("a style ends at the edge and should not, or the other way round");
    }
    return 0;
}

int testKernelsObjects()
{
    using Mode = usdcc_npr::FrameStyleMode;
    const int w = 128, h = 96;
    usdcc_npr::StyleBuffers b = makeTwoObjects(w, h);
    std::vector<usdcc_npr::FrameStyleSettings> styles(3);
    styles[1].mode = Mode::kHatching;
    styles[2].mode = Mode::kPixel;
    b.objectStyles.ofPrim = {0, 1, 2};
    const usdcc_npr::StylizedResult hatching = usdcc_npr::stylizeWhole(b, styles[1]);
    const usdcc_npr::StylizedResult pixel = usdcc_npr::stylizeWhole(b, styles[2]);
    if (!hatching.ok || !pixel.ok)
        return fail(hatching.ok ? pixel.error.c_str() : hatching.error.c_str());
    // Well inside an object it is what the style makes of the whole frame, and far from both what the frame's does.
    const auto isAsExpected = [&](const usdcc_npr::MixedResult& mixed, const std::vector<float>& around) {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                const int dx = std::abs(x - w / 2), dy = std::abs(y - h / 2);
                const bool isIn = dx > 8 && dx < 32 && dy < 12, isOut = dx > 48 || dy > 28;
                const std::vector<float>& expected = isOut ? around : x < w / 2 ? hatching.color : pixel.color;
                for (size_t c = 0; c < 4 && (isIn || isOut); ++c)
                {
                    const size_t i = (size_t(y) * w + x) * 4 + c;
                    if (mixed.color[i] != expected[i])
                        return false;
                }
            }
        return true;
    };
    const usdcc_npr::MixedResult alone = usdcc_npr::stylizeFrame(b, styles);
    if (!alone.ok || !isAsExpected(alone, std::vector<float>(b.color.size(), 0.0f)))
        return fail("two objects without a style for the frame");
    styles[0].mode = Mode::kWatercolor;
    const usdcc_npr::StylizedResult watercolor = usdcc_npr::stylizeWhole(b, styles[0]);
    const usdcc_npr::MixedResult among = usdcc_npr::stylizeFrame(b, styles);
    if (!among.ok || !watercolor.ok || !isAsExpected(among, watercolor.color))
        return fail("two objects in a frame with a style");

    // A palette of the picture has the colors of the object: here the shades of one color.
    styles[0].mode = Mode::kOff;
    styles[2].pixel.palette = usdcc_npr::PixelPalette::kPicture;
    styles[2].pixel.colors = 3;
    styles[2].pixel.dither = styles[2].pixel.outline = 0.0f;
    const usdcc_npr::MixedResult own = usdcc_npr::stylizeFrame(b, styles);
    std::set<float> blues;
    for (int y = h / 2 - 12; y < h / 2 + 12; ++y)
        blues.insert(own.color[(size_t(y) * w + w / 2 + 20) * 4 + 2]);
    std::cout << "shades of one object with three colors: " << blues.size() << "\n";
    if (!own.ok || blues.size() < 2 || blues.size() > 3)
        return fail("the palette is not that of the object");
    return 0;
}

// A frame that nobody wants any more ends soon, and the next one is as if that had not been.
int testKernelsCancel()
{
    usdcc_npr::FrameStyleSettings s;
    s.mode = usdcc_npr::FrameStyleMode::kStylit;
    const usdcc_npr::StyleBuffers b = makeSyntheticBuffers(160, 120);
    // The CPU asks once for each row, so this is in the middle of it, and the example is not whole yet.
    std::atomic<int> asked{0};
    const usdcc_npr::StylizedResult cut = usdcc_npr::stylizeWhole(b, s, {}, false, [&] { return ++asked > 300; });
    if (usdcc_npr::styleBackend() == usdcc_npr::StyleBackend::kCpu && (cut.ok || cut.error.empty()))
        return fail("a frame goes on that nobody wants");
    const usdcc_npr::StylizedResult whole = usdcc_npr::stylizeWhole(b, s);
    usdcc_npr::FrameStyleSettings other = s;
    other.stylitPreset = "charcoal_sketch";
    if (!whole.ok || !usdcc_npr::stylizeWhole(b, other).ok)
        return fail(whole.error.c_str());
    const usdcc_npr::StylizedResult again = usdcc_npr::stylizeWhole(b, s);
    return again.ok && again.color == whole.color ? 0 : fail("what was left of a frame gets into the next one");
}

// How far a backend's pictures are from those of the CPU, which has the same kernels: nearly all pixels are the same but
// for the last digits of a sine or a power. Where such a digit decides between two colors a pixel may be another one.
int testKernelsLikeCpu()
{
    using Mode = usdcc_npr::FrameStyleMode;
    const usdcc_npr::StyleBuffers b = makeSyntheticBuffers(320, 240);
    for (int mode = int(Mode::kOff) + 1; mode <= int(Mode::kStylit); ++mode)
    {
        usdcc_npr::FrameStyleSettings s;
        s.mode = Mode(mode);
        const usdcc_npr::StylizedResult cpu = usdcc_npr::stylizeWholeOn(usdcc_npr::StyleBackend::kCpu, b, s);
        const usdcc_npr::StylizedResult other = usdcc_npr::stylizeWhole(b, s);
        if (!cpu.ok || !other.ok || cpu.color.size() != other.color.size())
            return fail((cpu.error + other.error).c_str());
        size_t different = 0;
        double sum = 0.0;
        for (size_t i = 0; i < cpu.color.size(); i += 4)
        {
            float most = 0.0f;
            for (size_t c = 0; c < 4; ++c)
                most = std::max(most, std::abs(cpu.color[i + c] - other.color[i + c]));
            different += !(most <= 1.0f / 255.0f);
            sum += most;
        }
        const double pixels = double(cpu.color.size() / 4);
        std::cout << "mode " << mode << ": " << 100.0 * double(different) / pixels
                  << "% of the pixels are others, and the mean difference is " << sum / pixels << "\n";
        check(double(different) <= 0.01 * pixels, "mode " + std::to_string(mode) + " is as on the CPU");
    }
    return failures > 0;
}

// The examples of StyLit: right side up, in the size that is asked for, and as bright as the file.
int testImage()
{
    std::string error;
    if (!usdcc_npr::readImage(USDCC_NPR_TEST_IMAGE ".none", 8, 8, &error).empty() || error.empty())
        return fail("a file that is not there is read");
    // Red above, blue below; the right half is clear.
    const int size = 16;
    const std::vector<float> image = usdcc_npr::readImage(USDCC_NPR_TEST_IMAGE, size, size, &error);
    if (image.size() != size_t(size * size * 4))
        return fail(error.c_str());
    const auto isNear = [&](int x, int y, const GfVec4f& color) {
        const float* const px = &image[size_t(y * size + x) * 4];
        return GfIsClose(GfVec4f(px[0], px[1], px[2], px[3]), color, 0.01);
    };
    if (!isNear(2, 2, GfVec4f(0.0f, 0.0f, 128.0f / 255.0f, 1.0f)) || !isNear(2, 13, GfVec4f(1.0f, 0.0f, 0.0f, 1.0f)))
        return fail("rows are not from the bottom, or colors are another");
    if (image[size_t(2 * size + 13) * 4 + 3] > 0.01f)
        return fail("what is clear is not");
    // Colors next to what is clear stay as they are.
    for (int x = 0; x < size; ++x)
        if (const float* const px = &image[size_t(13 * size + x) * 4]; px[3] > 0.1f && px[0] < 0.99f)
            return fail("a clear pixel has given its color");

    // One of a single color stays so in any size.
    std::vector<float> flat;
    for (int i = 0; i < 10 * 7; ++i)
        for (const float value : {0.25f, 0.5f, 0.75f, 1.0f})
            flat.push_back(value);
    for (const auto& [w, h] : {std::pair<int, int>{3, 4}, {10, 7}, {33, 50}})
    {
        const std::vector<float> resized = usdcc_npr::resizeRgba(flat, 10, 7, w, h);
        if (resized.size() != size_t(w * h * 4))
            return fail("another size than asked for");
        for (size_t i = 0; i < resized.size(); ++i)
            if (std::abs(resized[i] - flat[i % 4]) > 1e-4f)
                return fail("one color becomes several");
    }
    return 0;
}

// Two boxes, and two styles that nobody asks for yet.
UsdStageRefPtr makeStyledBoxes()
{
    UsdStageRefPtr stage = newStage();
    for (const auto& [name, x] : {std::pair<const char*, double>{"Left", -2.5}, {"Right", 2.5}})
    {
        const UsdGeomCube cube = UsdGeomCube::Define(stage, SdfPath("/World").AppendChild(TfToken(name)));
        cube.CreateSizeAttr().Set(3.0);
        cube.CreateDisplayColorAttr().Set(VtVec3fArray{GfVec3f(0.8f, 0.3f, 0.2f)});
        UsdGeomXformCommonAPI(cube).SetTranslate(GfVec3d(x, 0.0, 0.0));
    }
    UsdLuxDomeLight::Define(stage, SdfPath("/Dome")).CreateIntensityAttr().Set(0.7f);
    for (const char* const mode : {"pixel", "hatching"})
        stage->DefinePrim(SdfPath("/Styles").AppendChild(TfToken(mode)), TfToken("FrameStyle"))
            .CreateAttribute(TfToken("npr:style:mode"), SdfValueTypeNames->Token)
            .Set(TfToken(mode));
    UsdRenderSettings::Define(stage, SdfPath("/Render/Settings"));
    return stage;
}

void bindFrameStyle(const UsdStageRefPtr& stage, const char* prim, const SdfPathVector& targets)
{
    stage->OverridePrim(SdfPath(prim)).CreateRelationship(TfToken("npr:frame:style")).SetTargets(targets);
}

// A style that nobody asks for, or one that is `off`, starts no other renderer and leaves the lines as they are.
int testHydraUnbound()
{
    const UsdStageRefPtr stage = makeStyledBoxes();
    Viewport viewport(stage, SdfPath("/Camera"));
    const std::vector<float> plain = viewport.render().color;
    const UsdStageRefPtr without = makeStyledBoxes();
    without->RemovePrim(SdfPath("/Styles"));
    check(Viewport(without, SdfPath("/Camera")).render().color == plain, "a style that nobody asks for does nothing");
    stage->GetPrimAtPath(SdfPath("/Styles/pixel")).GetAttribute(TfToken("npr:style:mode")).Set(TfToken("off"));
    bindFrameStyle(stage, "/World/Left", {SdfPath("/Styles/pixel")});
    check(viewport.render().color == plain, "nor does one that is off");
    bindFrameStyle(stage, "/World/Left", {SdfPath("/Styles/None")});
    check(viewport.render().color == plain, "nor one that is not there");
    if (!HdRendererPluginRegistry::GetInstance().GetOrCreateRendererPlugin(TfToken("HdUcrRendererPlugin")))
    {
        bindFrameStyle(stage, "/World/Left", {SdfPath("/Styles/hatching")});
        check(viewport.render().color == plain, "without usdcc Render there are the lines alone");
    }
    return failures > 0;
}

// The opaque pixels of the left and of the right half.
std::pair<int, int> countFilled(const std::vector<float>& color)
{
    std::pair<int, int> filled;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
            if (const float* const px = &color[size_t(y * kSize + x) * 4]; px[3] > 0.5f && px[0] > 0.05f)
                ++(x < kSize / 2 ? filled.first : filled.second);
    return filled;
}

bool isSame(const std::vector<float>& a, const std::vector<float>& b)
{
    double sum = 0.0;
    for (size_t i = 0; i < a.size(); ++i)
        sum += std::abs(double(a[i]) - double(b[i]));
    return sum / double(a.size()) < 0.002;
}

// Every edit gives the picture that a new viewport has of the same stage.
int testHydraObjects()
{
    if (!HdRendererPluginRegistry::GetInstance().GetOrCreateRendererPlugin(TfToken("HdUcrRendererPlugin")))
        return kSkipped;
    const UsdStageRefPtr stage = makeStyledBoxes();
    const auto prepare = [](Viewport& viewport) {
        viewport.set("npr:style:baseSamples", VtValue(16));
        viewport.set("npr:style:baseDenoise", VtValue(false));
    };
    Viewport viewport(stage, SdfPath("/Camera"));
    prepare(viewport);
    viewport.activate("/Render/Settings");
    const std::vector<float> plain = viewport.render().color;
    std::vector<float> last = plain;
    const auto edit = [&](const char* what, bool changes) {
        const std::vector<float> now = viewport.render().color;
        Viewport fresh(stage, SdfPath("/Camera"));
        prepare(fresh);
        fresh.activate("/Render/Settings");
        check(isSame(now, fresh.render().color), std::string(what) + ": as if it had been so from the start");
        check(isSame(now, last) != changes, changes ? "  and it shows" : "  and it looks as before");
        last = now;
        return countFilled(now);
    };
    const SdfPath pixel("/Styles/pixel"), hatching("/Styles/hatching");

    bindFrameStyle(stage, "/World/Left", {pixel});
    const std::pair<int, int> left = edit("one object has a style", true);
    check(left.first > 1000 && left.second == 0, "only that one is filled");
    const std::vector<float> one = last;
    bindFrameStyle(stage, "/World/Right", {hatching});
    const std::pair<int, int> both = edit("the other one has another", true);
    check(both.first == left.first && both.second > 1000, "both are filled");
    stage->GetPrimAtPath(pixel).CreateAttribute(TfToken("npr:style:pixel:size"), SdfValueTypeNames->Int).Set(13);
    edit("a style changes", true);
    stage->GetPrimAtPath(pixel).GetAttribute(TfToken("npr:style:pixel:size")).Clear();
    bindFrameStyle(stage, "/World/Right", {});
    edit("a relationship without a target", true);
    check(isSame(last, one), "it is as before that");
    bindFrameStyle(stage, "/World", {hatching});
    edit("a style from above", false);
    stage->GetPrimAtPath(SdfPath("/World/Right")).RemoveProperty(TfToken("npr:frame:style"));
    edit("that the object no longer refuses", true);
    const UsdAttribute mode = stage->GetPrimAtPath(SdfPath("/Render/Settings"))
                                  .CreateAttribute(TfToken("npr:style:mode"), SdfValueTypeNames->Token);
    bindFrameStyle(stage, "/World", {});
    mode.Set(TfToken("watercolor"));
    const std::pair<int, int> among = edit("a style for the frame", true);
    check(among.second > 1000, "which an object without its own follows");
    // The style of the frame leaves no gap but this one.
    stage->GetPrimAtPath(pixel).GetAttribute(TfToken("npr:style:mode")).Set(TfToken("off"));
    check(edit("a style that is off", true).first < among.first - 500, "leaves its object out");
    mode.Set(TfToken("off"));
    edit("nothing has a style", true);
    check(isSame(last, plain), "there are the lines alone again");
    stage->GetPrimAtPath(pixel).GetAttribute(TfToken("npr:style:mode")).Set(TfToken("pixel"));
    edit("and one again", true);
    stage->RemovePrim(pixel);
    edit("its style is gone", true);
    check(isSame(last, plain), "there are the lines alone once more");
    return failures > 0;
}

// Native instances share the prims below them, and each has the style of its own place. So do those in instances.
int testHydraInstances()
{
    if (!HdRendererPluginRegistry::GetInstance().GetOrCreateRendererPlugin(TfToken("HdUcrRendererPlugin")))
        return kSkipped;
    const auto draw = [](bool instanceable, bool nested) {
        const UsdStageRefPtr stage = makeStyledBoxes();
        stage->RemovePrim(SdfPath("/World"));
        const UsdPrim asset = stage->CreateClassPrim(SdfPath("/Asset"));
        const UsdGeomCube cube = UsdGeomCube::Define(stage, SdfPath("/Asset/Box"));
        cube.CreateSizeAttr().Set(3.0);
        const UsdPrim outer = stage->CreateClassPrim(SdfPath("/Outer"));
        const UsdPrim inner = stage->DefinePrim(SdfPath("/Outer/Inner"), TfToken("Xform"));
        inner.GetReferences().AddInternalReference(asset.GetPath());
        inner.SetInstanceable(instanceable);
        const char* const styles[] = {"pixel", "hatching"};
        for (int i = 0; i < 2; ++i)
        {
            const SdfPath path = SdfPath("/World").AppendChild(TfToken(i == 0 ? "Left" : "Right"));
            const UsdGeomXform place = UsdGeomXform::Define(stage, path);
            place.GetPrim().GetReferences().AddInternalReference((nested ? outer : asset).GetPath());
            place.GetPrim().SetInstanceable(instanceable);
            UsdGeomXformCommonAPI(place).SetTranslate(GfVec3d(i == 0 ? -2.5 : 2.5, 0.0, 0.0));
            // One box in a box of each has one style: the ids don't say which outer one a pixel shows.
            bindFrameStyle(stage, path.GetText(), {SdfPath("/Styles").AppendChild(TfToken(styles[nested ? 0 : i]))});
        }
        Viewport viewport(stage, SdfPath("/Camera"));
        viewport.set("npr:style:baseSamples", VtValue(16));
        viewport.set("npr:style:baseDenoise", VtValue(false));
        return viewport.render().color;
    };
    for (const bool nested : {false, true})
    {
        const std::vector<float> plain = draw(false, nested), instanced = draw(true, nested);
        const std::pair<int, int> filled = countFilled(instanced);
        check(filled.first > 1000 && filled.second > 1000, "both instances are filled");
        check(isSame(plain, instanced), nested ? "nested instances look as prims do" : "instances look as prims do");
    }

    // One after the other gets a style, in pictures that are there already.
    const UsdStageRefPtr stage = makeStyledBoxes();
    stage->RemovePrim(SdfPath("/World"));
    UsdGeomCube::Define(stage, stage->CreateClassPrim(SdfPath("/Asset")).GetPath().AppendChild(TfToken("Box")))
        .CreateSizeAttr()
        .Set(3.0);
    for (const char* const name : {"Left", "Right"})
    {
        const UsdGeomXform place = UsdGeomXform::Define(stage, SdfPath("/World").AppendChild(TfToken(name)));
        place.GetPrim().GetReferences().AddInternalReference(SdfPath("/Asset"));
        place.GetPrim().SetInstanceable(true);
        UsdGeomXformCommonAPI(place).SetTranslate(GfVec3d(name[0] == 'L' ? -2.5 : 2.5, 0.0, 0.0));
    }
    const auto prepare = [](Viewport& viewport) {
        viewport.set("npr:style:baseSamples", VtValue(16));
        viewport.set("npr:style:baseDenoise", VtValue(false));
        viewport.set("npr:style:mode", VtValue(TfToken("watercolor")));
    };
    Viewport viewport(stage, SdfPath("/Camera"));
    prepare(viewport);
    std::vector<float> last = viewport.render().color;
    const std::pair<const char*, const char*> edits[] = {
        {"Left", "pixel"}, {"Right", "hatching"}, {"Left", "hatching"}, {"Right", "pixel"}, {"Left", ""}, {"Right", ""}};
    const auto compare = [&](const std::string& what) {
        const std::vector<float> now = viewport.render().color;
        Viewport fresh(stage, SdfPath("/Camera"));
        prepare(fresh);
        check(isSame(now, fresh.render().color), what + ": as if it had been so from the start");
        check(!isSame(now, last), "  and it shows");
        last = now;
    };
    for (auto const& [name, style] : edits)
    {
        const std::string path = std::string("/World/") + name;
        bindFrameStyle(stage, path.c_str(),
                       *style ? SdfPathVector{SdfPath("/Styles").AppendChild(TfToken(style))} : SdfPathVector());
        compare(path + " has the style '" + style + "'");
    }
    // An edit of an instance traces the scene again. Its style coming into being does not, if it needs no more than that
    // of the frame. So which pixels are that instance is found out later.
    const SdfPath late("/Styles/late");
    bindFrameStyle(stage, "/World/Left", {late});
    check(isSame(viewport.render().color, last), "a style that is not there changes nothing");
    stage->DefinePrim(late, TfToken("FrameStyle"))
        .CreateAttribute(TfToken("npr:style:mode"), SdfValueTypeNames->Token)
        .Set(TfToken("sumie"));
    compare("the style of one instance comes into being");
    return failures > 0;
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

UsdStageRefPtr makeLitBox()
{
    UsdStageRefPtr stage = newStage();
    UsdGeomCube cube = UsdGeomCube::Define(stage, SdfPath("/Box"));
    cube.CreateSizeAttr().Set(4.0);
    cube.CreateDisplayColorAttr().Set(VtVec3fArray{GfVec3f(0.8f, 0.3f, 0.2f)});
    UsdGeomXformCommonAPI(cube).SetRotate(GfVec3f(25.0f, 35.0f, 0.0f));
    UsdLuxDomeLight::Define(stage, SdfPath("/Dome")).CreateIntensityAttr().Set(0.7f);
    return stage;
}

// A stage says how many samples its pictures of usdcc Render get. The base render has as many as
// `npr:style:baseSamples` says all the same.
int testHydraStageSamples()
{
    if (!HdRendererPluginRegistry::GetInstance().GetOrCreateRendererPlugin(TfToken("HdUcrRendererPlugin")))
        return kSkipped;
    UsdStageRefPtr stage = makeLitBox();
    UsdRenderSettings settings = UsdRenderSettings::Define(stage, SdfPath("/Render/Settings"));
    settings.GetPrim().CreateAttribute(TfToken("ucr:maxSamples"), SdfValueTypeNames->Int).Set(64);
    settings.GetPrim().CreateAttribute(TfToken("ucr:minSamples"), SdfValueTypeNames->Int).Set(64);
    settings.GetPrim().CreateAttribute(TfToken("npr:style:mode"), SdfValueTypeNames->Token).Set(TfToken("comic"));
    settings.GetPrim().CreateAttribute(TfToken("npr:style:baseDenoise"), SdfValueTypeNames->Bool).Set(false);

    Viewport viewport(stage, SdfPath("/Camera"));
    viewport.activate("/Render/Settings");
    for (const int samples : {3, 1, 5})
    {
        viewport.set("npr:style:baseSamples", VtValue(samples));
        viewport.render();
        check(viewport.stat("baseSamples") == samples,
              "the base render has " + std::to_string(samples) + " samples, not the stage's 64: " +
                  std::to_string(viewport.stat("baseSamples")));
    }
    return failures > 0;
}

// A viewport that moves on before a picture is whole, as one that plays an animation does, shows pictures on the way.
int testHydraMoving()
{
    if (!HdRendererPluginRegistry::GetInstance().GetOrCreateRendererPlugin(TfToken("HdUcrRendererPlugin")))
        return kSkipped;
    UsdStageRefPtr stage = makeLitBox();
    Viewport viewport(stage, SdfPath("/Camera"));
    viewport.set("npr:style:mode", VtValue(TfToken("comic")));
    // More than any step here has the time for.
    viewport.set("npr:style:baseSamples", VtValue(4096));
    viewport.set("npr:style:baseDenoise", VtValue(false));
    viewport.set("npr:style:lineMix", VtValue(0.0f));

    const UsdGeomXformCommonAPI box(stage->GetPrimAtPath(SdfPath("/Box")));
    std::vector<size_t> seen;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; seen.size() < 4 && std::chrono::steady_clock::now() - start < std::chrono::seconds(20); ++i)
    {
        box.SetRotate(GfVec3f(25.0f, 35.0f + 0.5f * float(i), 0.0f));
        viewport.step();
        size_t hash = 0;
        for (const float value : viewport.color())
            hash = TfHash::Combine(hash, value);
        if (std::find(seen.begin(), seen.end(), hash) == seen.end())
            seen.push_back(hash);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    // The first one is the empty buffer.
    check(seen.size() >= 4, "pictures are shown while the box turns: " + std::to_string(seen.size() - 1));
    check(!viewport.isDone(), "none of them is taken for the whole one");
    // And once it rests, the whole one.
    viewport.set("npr:style:baseSamples", VtValue(8));
    viewport.render();
    check(viewport.stat("baseSamples") == 8, "the picture at rest is whole");
    return failures > 0;
}

// A host's option to leave the map of a dome light out of the picture goes for the base render too.
int testHydraDome()
{
    if (!HdRendererPluginRegistry::GetInstance().GetOrCreateRendererPlugin(TfToken("HdUcrRendererPlugin")))
        return kSkipped;
    UsdStageRefPtr stage = makeLitBox();
    Viewport viewport(stage, SdfPath("/Camera"));
    viewport.set("npr:style:mode", VtValue(TfToken("comic")));
    viewport.set("npr:style:baseSamples", VtValue(8));
    viewport.set("npr:style:baseDenoise", VtValue(false));
    viewport.set("npr:style:lineMix", VtValue(0.0f));

    // Beside the box, and on it.
    const size_t corner = at(5, 5) * 4, middle = at(kSize / 2, kSize / 2) * 4;
    const auto draw = [&](bool shown) {
        viewport.set("domeLightCameraVisibility", VtValue(shown));
        return viewport.render().color;
    };
    const std::vector<float> with = draw(true);
    std::cout << "the dome shown: " << with[corner] << " " << with[corner + 1] << " " << with[corner + 2] << " "
              << with[corner + 3] << "\n";
    check(with[corner + 3] > 0.5f && with[corner] > 0.05f, "the dome is behind the box");
    const std::vector<float> without = draw(false);
    std::cout << "the dome hidden: " << without[corner] << " " << without[corner + 1] << " " << without[corner + 2]
              << " " << without[corner + 3] << "\n";
    check(without[corner + 3] < 0.01f, "nothing is behind the box once the dome is hidden");
    check(without[middle + 3] > 0.5f && without[middle] > 0.05f, "the dome lights the box all the same");
    check(draw(true)[corner + 3] > 0.5f, "and it is there again once it is shown");
    return failures > 0;
}


int runHydra(const std::function<int()>& test)
{
    const StyleWarnings warnings;
    const int result = test();
    return result == 0 && warnings.count() > 0 ? fail("a style could not be drawn") : result;
}

struct Case
{
    const char* name;
    int (*run)();
};

// With a backend's name after that of the case.
const Case kKernelCases[] = {
    {"watercolor", testKernelsWatercolor}, {"painterly", testKernelsPainterly}, {"all_styles", testKernelsAllStyles},
    {"stylit", testKernelsStylit},         {"smoke", testKernelsSmoke},         {"pixel", testKernelsPixel},
    {"hatching", testKernelsHatching},     {"objects", testKernelsObjects},     {"edges", testKernelsEdges},
    {"cancel", testKernelsCancel},         {"like_cpu", testKernelsLikeCpu},
};
const Case kCases[] = {
    {"palette", testPalette},
    {"image", testImage},
    {"settle_volumes", testSettleVolumes},
    {"object_styles", testObjectStyles},
    {"object_edges", testObjectEdges},
};
const Case kHydraCases[] = {
    {"hydra_unbound", testHydraUnbound},
    {"hydra_objects", testHydraObjects},
    {"hydra_instances", testHydraInstances},
    {"hydra_switch", testHydraSwitch},
    {"hydra_stage_samples", testHydraStageSamples},
    {"hydra_moving", testHydraMoving},
    {"hydra_dome", testHydraDome},
};

}  // namespace

int main(int argc, char** argv)
{
    const std::string which = argc > 1 ? argv[1] : "", with = argc > 2 ? argv[2] : "";
    for (const Case& each : kKernelCases)
        if (which == each.name && !with.empty())
        {
            TfSetenv("USDCC_NPR_STYLE_BACKEND", with.c_str());
            // A machine that has none of them has another one in its place.
            if (with != usdcc_npr::styleBackendName(usdcc_npr::styleBackend()))
                return with == "cpu" ? fail("there is no such backend") : kSkipped;
            return each.run();
        }
    for (const Case& each : kCases)
        if (which == each.name)
            return each.run();
    for (const Case& each : kHydraCases)
        if (which == each.name)
            return runHydra(each.run);
    if (which == "hydra_mode" && !with.empty())
        return runHydra([&] { return testHydraUcr(with); });
    std::cerr << "usage: style_frame_test <case>, or <case> <metal|cuda|cpu> for:";
    for (const Case& each : kKernelCases)
        std::cerr << " " << each.name;
    std::cerr << "\nor hydra_mode <mode>\n";
    return fail("unknown test case");
}
