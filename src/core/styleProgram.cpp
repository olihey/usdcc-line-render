#include "core/styleProgram.h"

#include "core/pixelPalette.h"
#include "core/styleImage.h"
#include "core/styleUniforms.h"

#include <pxr/base/arch/fileSystem.h>
#include <pxr/base/gf/half.h>
#include <pxr/base/tf/fileUtils.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include <utility>
#include <vector>

namespace usdcc_npr {

namespace {

using Kernel = StyleKernel;

float displayFromLinear(float linear)
{
    return std::pow(std::clamp(linear, 0.0f, 1.0f), 1.0f / 2.2f);
}

HatchingUniforms hatchingUniforms(const HatchingStyle& style)
{
    HatchingUniforms u{};
    for (int c = 0; c < 3; ++c)
    {
        u.ink[c] = displayFromLinear(style.inkColor[c]);
        u.paper[c] = displayFromLinear(style.paperColor[c]);
    }
    u.angle = style.angle * float(3.14159265358979323846 / 180.0);
    u.flow = std::clamp(style.flow, 0.0f, 1.0f);
    u.spacing = std::max(style.spacing, 1.5f);
    u.width = std::clamp(style.width, 0.0f, u.spacing);
    u.tint = std::clamp(style.tint, 0.0f, 1.0f);
    u.outline = std::clamp(style.outline, 0.0f, 1.0f);
    u.layers = std::clamp(style.layers, 1, 4);
    return u;
}

PixelUniforms pixelUniforms(const PixelStyle& style, const std::vector<pxr::GfVec3f>& palette)
{
    PixelUniforms u{};
    u.size = std::max(style.size, 1);
    u.shades = evenShades(style.colors);
    u.count = int32_t(palette.size());
    u.dither = std::clamp(style.dither, 0.0f, 1.0f) *
               (palette.empty() ? 1.0f / float(u.shades - 1) : paletteStep(palette));
    u.outline = std::clamp(style.outline, 0.0f, 1.0f);
    return u;
}

// The colors for the kernel, or one that is not used.
std::vector<PixelColor> paletteColors(const std::vector<pxr::GfVec3f>& palette)
{
    std::vector<PixelColor> colors(std::max<size_t>(palette.size(), 1));
    for (size_t i = 0; i < palette.size(); ++i)
    {
        float c[3];
        for (int k = 0; k < 3; ++k)
        {
            c[k] = std::pow(palette[i][k], 2.2f);
            // As a screen has it, so that a color of a palette is seen as it was written down.
            colors[i].linear[k] = palette[i][k] <= 0.04045f ? palette[i][k] / 12.92f
                                                            : std::pow((palette[i][k] + 0.055f) / 1.055f, 2.4f);
        }
        const float l = std::cbrt(0.4122214708f * c[0] + 0.5363325363f * c[1] + 0.0514459929f * c[2]);
        const float m = std::cbrt(0.2119034982f * c[0] + 0.6806995451f * c[1] + 0.1073969566f * c[2]);
        const float s = std::cbrt(0.0883024619f * c[0] + 0.2817188376f * c[1] + 0.6299787005f * c[2]);
        colors[i].lab[0] = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
        colors[i].lab[1] = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
        colors[i].lab[2] = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
    }
    return colors;
}

// Zeros if there is another number of values than the kernels read.
template <class T>
void upload(const DeviceBufferPtr& buffer, const std::vector<T>& values, size_t count)
{
    if (values.size() == count)
        buffer->write(values.data(), count * sizeof(T));
    else
        buffer->write(std::vector<T>(count).data(), count * sizeof(T));
}

bool hasNonZeroEnergy(const std::vector<float>& v)
{
    const size_t step = std::max<size_t>(v.size() / 4096, 1);
    for (size_t i = 0; i < v.size(); i += step)
        if (v[i] > 1e-5f)
            return true;
    return false;
}

bool isFile(const std::string& path)
{
    return !path.empty() && pxr::TfIsFile(path, true);
}

double timeOf(const std::string& path)
{
    double time = 0.0;
    return !path.empty() && pxr::ArchGetModificationTime(path.c_str(), &time) ? time : 0.0;
}

std::string resolveExemplarPath(const FrameStyleSettings& settings, const std::string& resourceDir)
{
    if (!settings.stylitExemplar.empty())
        return settings.stylitExemplar;
    const std::string preset = settings.stylitPreset.empty() ? "oil_impasto" : settings.stylitPreset;
    if (preset == "custom")
        return settings.stylitExemplar;
    std::vector<std::string> candidates;
    if (!resourceDir.empty())
        candidates.push_back(resourceDir + "/exemplars/" + preset + ".png");
#ifdef USDCC_NPR_EXEMPLARS_DIR
    candidates.push_back(std::string(USDCC_NPR_EXEMPLARS_DIR) + "/" + preset + ".png");
#endif
    for (const std::string& path : candidates)
        if (isFile(path))
            return path;
    return candidates.empty() ? std::string() : candidates.front();
}

// The size of a picture, and that of a smaller one.
std::array<uint32_t, 4> sizes(uint32_t fromW, uint32_t fromH, uint32_t toW, uint32_t toH)
{
    return {fromW, fromH, toW, toH};
}

}  // namespace

StyleProgram::StyleProgram(std::unique_ptr<StyleDevice> device) : _device(std::move(device)) {}

DeviceBufferPtr StyleProgram::_AllocateHalf4(size_t pixels)
{
    return _device->allocate(pixels * _device->half4Size(), false);
}

void StyleProgram::_EnsurePool(size_t pixels)
{
    if (pixels <= _poolPixels)
        return;
    const size_t rgba = pixels * 4 * sizeof(float), rgb = pixels * 3 * sizeof(float), one = pixels * sizeof(float);
    for (DeviceBufferPtr* const buffer : {&_color, &_lines, &_out})
        *buffer = _device->allocate(rgba, true);
    for (DeviceBufferPtr* const buffer : {&_normal, &_albedo, &_direct, &_indirect, &_specular})
        *buffer = _device->allocate(rgb, true);
    for (DeviceBufferPtr* const buffer : {&_depth, &_primId})
        *buffer = _device->allocate(one, true);
    for (DeviceBufferPtr* const buffer : {&_halfA, &_halfB, &_halfC})
        *buffer = _AllocateHalf4(pixels);
    _poolPixels = pixels;
    _uploadedGeneration = 0;
}

void StyleProgram::_Upload(const StyleBuffers& buffers, bool needsLpes)
{
    if (buffers.baseGeneration != 0 && buffers.baseGeneration == _uploadedGeneration &&
        buffers.width == _uploadedWidth && buffers.height == _uploadedHeight && (!needsLpes || _uploadedHasLpes))
        return;
    const size_t pixels = size_t(buffers.width) * size_t(buffers.height);
    upload(_color, buffers.color, pixels * 4);
    upload(_normal, buffers.normal, pixels * 3);
    if (buffers.volumeIds.empty())
    {
        upload(_depth, buffers.depth, pixels);
        upload(_primId, buffers.primId, pixels);
    }
    else
    {
        std::vector<int32_t> primId;
        std::vector<float> depth;
        settleVolumes(buffers, &primId, &depth);
        upload(_depth, depth, pixels);
        upload(_primId, primId, pixels);
    }
    if (needsLpes)
    {
        upload(_albedo, buffers.albedo, pixels * 3);
        upload(_direct, buffers.directDiffuse, pixels * 3);
        upload(_indirect, buffers.indirectDiffuse, pixels * 3);
        upload(_specular, buffers.specular, pixels * 3);
    }
    _uploadedGeneration = buffers.baseGeneration;
    _uploadedWidth = buffers.width;
    _uploadedHeight = buffers.height;
    _uploadedHasLpes = needsLpes;
}

DeviceBufferPtr StyleProgram::_LoadHalf4(const std::string& path, int size, std::string* error)
{
    std::string reason;
    const std::vector<float> rgba = readImage(path, size, size, &reason);
    if (rgba.empty())
    {
        *error = "StyLit: " + reason;
        return nullptr;
    }
    const DeviceBufferPtr buffer = _device->allocate(rgba.size() / 4 * _device->half4Size(), true);
    if (_device->half4Size() == 4 * sizeof(float))
        buffer->write(rgba.data(), rgba.size() * sizeof(float));
    else
    {
        static_assert(sizeof(pxr::GfHalf) == 2);
        const std::vector<pxr::GfHalf> halves(rgba.begin(), rgba.end());
        buffer->write(halves.data(), halves.size() * sizeof(pxr::GfHalf));
    }
    return buffer;
}

bool StyleProgram::_LoadStylitSource(const FrameStyleSettings& settings, const std::string& resourceDir,
                                     std::string* error)
{
    const std::string exemplarPath = resolveExemplarPath(settings, resourceDir);
    if (!isFile(exemplarPath))
    {
        *error = "StyLit exemplar image not found: " + (exemplarPath.empty() ? "(empty path)" : exemplarPath);
        return false;
    }
    const std::string guidePath = isFile(settings.stylitGuide) ? settings.stylitGuide : std::string();
    const double exemplarTime = timeOf(exemplarPath), guideTime = timeOf(guidePath);

    const float patchScale = std::clamp(settings.stylitPatchScale, 0.25f, 4.0f);
    const int baseSize = std::clamp((int(std::round(256.0f / patchScale)) + 4) / 8 * 8, 64, 512);
    if (_source.baseSize == baseSize && _source.exemplarPath == exemplarPath &&
        _source.exemplarTime == exemplarTime && _source.guidePath == guidePath && _source.guideTime == guideTime)
        return true;

    StylitSource source;
    source.style[0] = _LoadHalf4(exemplarPath, baseSize, error);
    if (!source.style[0])
        return false;
    if (!guidePath.empty())
    {
        source.customGuide = _LoadHalf4(guidePath, baseSize, error);
        if (!source.customGuide)
            return false;
    }
    source.baseSize = baseSize;
    source.exemplarPath = exemplarPath;
    source.exemplarTime = exemplarTime;
    source.guidePath = guidePath;
    source.guideTime = guideTime;

    uint32_t size = uint32_t(baseSize);
    for (size_t l = 0; l < size_t(kMaxLevels); ++l)
    {
        source.w[l] = source.h[l] = size;
        const size_t pixels = size_t(size) * size_t(size);
        if (l > 0)
            source.style[l] = _AllocateHalf4(pixels);
        source.g0[l] = _AllocateHalf4(pixels);
        source.g1[l] = _AllocateHalf4(pixels);
        size = std::max<uint32_t>(size / 2, 24u);
    }
    const size_t pixels = size_t(baseSize) * size_t(baseSize);
    source.occ = _device->allocate(pixels * sizeof(uint32_t), false);
    source.occBlur = _device->allocate(pixels * sizeof(float), false);
    source.counts = _device->allocate(4 * sizeof(uint32_t), false);
    _source = std::move(source);
    return true;
}

// The light on the example, as a picture of its own or as on the sphere of exemplars/template_sphere.png, and smaller
// pictures of it all.
void StyleProgram::_BuildStylitSource()
{
    StylitSource& s = _source;
    const std::array<uint32_t, 2> size = {s.w[0], s.h[0]};
    if (s.customGuide)
        _device->run(Kernel::stylit_custom_guides, s.w[0], s.h[0], {s.customGuide, s.g0[0], s.g1[0], size});
    else
        _device->run(Kernel::stylit_canonical_sphere_guides, s.w[0], s.h[0], {s.g0[0], s.g1[0], size});
    for (size_t l = 1; l < size_t(kMaxLevels); ++l)
    {
        const std::array<uint32_t, 4> dims = sizes(s.w[l - 1], s.h[l - 1], s.w[l], s.h[l]);
        const int32_t strictMask = 1;
        _device->run(Kernel::stylit_downsample_half4, s.w[l], s.h[l], {s.style[l - 1], s.style[l], dims});
        _device->run(Kernel::stylit_downsample_half4, s.w[l], s.h[l], {s.g0[l - 1], s.g0[l], dims});
        _device->run(Kernel::stylit_downsample_g1, s.w[l], s.h[l], {s.g1[l - 1], s.g1[l], dims, strictMask});
    }
}

StylizedResult StyleProgram::stylize(const StyleBuffers& buffers, const FrameStyleSettings& settings,
                                     const std::string& resourceDir, bool compositeLines,
                                     const std::function<bool()>& cancelled)
{
    StylizedResult result;
    result.width = buffers.width;
    result.height = buffers.height;
    const size_t pixels = size_t(std::max(buffers.width, 0)) * size_t(std::max(buffers.height, 0));
    if (pixels == 0 || buffers.color.size() != pixels * 4)
    {
        result.error = "Invalid input buffers for the stylizer";
        return result;
    }

    // Another viewport may be at work, and for seconds on a CPU.
    std::unique_lock<std::mutex> lock(_mutex, std::defer_lock);
    while (!lock.try_lock())
    {
        if (cancelled && cancelled())
        {
            result.error = StyleDevice::kCancelled;
            return result;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    const bool isStylit = settings.mode == FrameStyleMode::kStylit;
    if (isStylit && !_LoadStylitSource(settings, resourceDir, &result.error))
        return result;
    _EnsurePool(pixels);
    const bool needsLpes = frameStyleNeedsLpes(settings.mode);
    _Upload(buffers, needsLpes);
    const bool useLines = compositeLines && settings.lineMix > 0.0f && buffers.linesColor.size() == pixels * 4;
    if (useLines)
        upload(_lines, buffers.linesColor, pixels * 4);

    StyleUniforms u{};
    u.width = uint32_t(buffers.width);
    u.height = uint32_t(buffers.height);
    u.brushSize = settings.brushSize;
    u.granulation = settings.granulation;
    u.edgeDarkening = settings.edgeDarkening;
    u.wetness = settings.wetness;
    u.paperScale = settings.paperScale;
    u.lightSteps = settings.lightSteps;
    u.shadowCoolness = settings.shadowCoolness;
    u.seed = settings.seed;
    u.hasLpes =
        needsLpes && (hasNonZeroEnergy(buffers.directDiffuse) || hasNonZeroEnergy(buffers.indirectDiffuse)) ? 1 : 0;
    u.lineMix = useLines ? std::clamp(settings.lineMix, 0.0f, 1.0f) : 0.0f;
    u.hasLines = useLines ? 1 : 0;

    // What a device could not take in has to go there again.
    const auto forget = [&] {
        _uploadedGeneration = 0;
        _source = {};
    };
    if (!_device->begin(cancelled, &result.error))
    {
        forget();
        return result;
    }
    const auto run = [&](Kernel kernel, std::initializer_list<KernelArgument> arguments) {
        _device->run(kernel, u.width, u.height, arguments);
    };
    const int32_t alongRows = 1, alongColumns = 0;

    // The colors, smoothed, in _halfA, and normals with depths in _halfC.
    const auto wash = [&] {
        run(Kernel::wc_prep_display, {_color, _depth, _normal, _halfA, _halfC, u});
        run(Kernel::wc_wash_separable, {_halfA, _halfC, _primId, _halfB, u, alongRows});
        run(Kernel::wc_wash_separable, {_halfB, _halfC, _primId, _halfA, u, alongColumns});
    };
    // The colors in steps of light in _halfA, and the way that strokes go in _halfB.
    const auto relight = [&] {
        run(Kernel::paint_relight_and_tensor,
            {_color, _albedo, _normal, _direct, _indirect, _specular, _depth, _primId, _halfA, u});
        run(Kernel::paint_structure_tensor, {_halfA, _normal, _halfB, u});
        run(Kernel::paint_tensor_blur, {_halfB, _halfC, u, alongRows});
        run(Kernel::paint_tensor_blur, {_halfC, _halfB, u, alongColumns});
    };

    switch (settings.mode)
    {
    case FrameStyleMode::kWatercolor:
    case FrameStyleMode::kSumie:
        wash();
        run(Kernel::wc_bleed, {_halfA, _depth, _halfB, u, _primId});
        run(settings.mode == FrameStyleMode::kSumie ? Kernel::sumie_finish : Kernel::wc_finish,
            {_halfB, _halfC, _primId, _lines, _out, u});
        break;
    case FrameStyleMode::kWoodblock:
    case FrameStyleMode::kPastel:
        wash();
        run(settings.mode == FrameStyleMode::kWoodblock ? Kernel::woodblock_finish : Kernel::pastel_finish,
            {_halfA, _halfC, _primId, _lines, _out, u});
        break;
    case FrameStyleMode::kComic:
        relight();
        run(Kernel::comic_halftone, {_halfA, _halfB, _color, _albedo, _normal, _direct, _indirect, _specular, _depth,
                                     _primId, _lines, _out, u});
        break;
    case FrameStyleMode::kCel:
    case FrameStyleMode::kLigneClaire:
        run(settings.mode == FrameStyleMode::kCel ? Kernel::cel_shade : Kernel::ligne_claire,
            {_color, _albedo, _normal, _direct, _indirect, _specular, _depth, _primId, _lines, _out, u});
        break;
    case FrameStyleMode::kHatching:
        relight();
        run(Kernel::hatching_shade,
            {_halfA, _halfB, _depth, _normal, _primId, _lines, _out, u, hatchingUniforms(settings.hatching)});
        break;
    case FrameStyleMode::kPixel:
    {
        const std::vector<pxr::GfVec3f> palette = pixelPalette(settings.pixel, buffers.color);
        const std::vector<PixelColor> colors = paletteColors(palette);
        // A GPU wants something there even if there is no palette.
        const DeviceBufferPtr paletteBuffer = _device->allocate(colors.size() * sizeof(PixelColor), true);
        paletteBuffer->write(colors.data(), colors.size() * sizeof(PixelColor));
        run(Kernel::pixel_dither,
            {_color, _depth, _primId, _lines, _out, u, pixelUniforms(settings.pixel, palette), paletteBuffer});
        break;
    }
    case FrameStyleMode::kStylit:
    {
        if (!_source.isBuilt)
            _BuildStylitSource();
        const StylitSource& source = _source;

        // Smaller pictures of the target, but none with a side of less than 24 pixels.
        std::array<uint32_t, kMaxLevels> tw{}, th{};
        size_t levels = 1;
        tw[0] = u.width;
        th[0] = u.height;
        while (levels < size_t(kMaxLevels) && tw[levels - 1] / 2 >= 24 && th[levels - 1] / 2 >= 24)
        {
            tw[levels] = tw[levels - 1] / 2;
            th[levels] = th[levels - 1] / 2;
            ++levels;
        }
        for (size_t l = 0; l < levels; ++l)
        {
            StylitTarget& target = _targets[l];
            const size_t count = size_t(tw[l]) * size_t(th[l]);
            if (count <= target.pixels)
                continue;
            for (DeviceBufferPtr* const buffer : {&target.g0, &target.g1, &target.synthA, &target.synthB})
                *buffer = _AllocateHalf4(count);
            target.nnf = _device->allocate(count * 2 * sizeof(uint32_t), false);
            target.pixels = count;
        }

        StylitPrepUniforms prep{};
        prep.width = u.width;
        prep.height = u.height;
        prep.hasLpes = u.hasLpes;
        prep.seed = settings.seed;
        prep.colorPreserve = std::clamp(settings.stylitColorPreserve, 0.0f, 1.0f);
        prep.lineMix = u.lineMix;
        prep.hasLines = u.hasLines;

        // 1. The light on the target, and smaller pictures of it
        run(Kernel::stylit_target_guides, {_color, _albedo, _normal, _direct, _indirect, _specular, _primId,
                                           _targets[0].g0, _targets[0].g1, prep});
        for (size_t l = 1; l < levels; ++l)
        {
            const std::array<uint32_t, 4> dims = sizes(tw[l - 1], th[l - 1], tw[l], th[l]);
            const int32_t strictMask = 0;
            _device->run(Kernel::stylit_downsample_half4, tw[l], th[l], {_targets[l - 1].g0, _targets[l].g0, dims});
            _device->run(Kernel::stylit_downsample_g1, tw[l], th[l],
                         {_targets[l - 1].g1, _targets[l].g1, dims, strictMask});
        }

        // 2. From the smallest to the largest: guided PatchMatch, uniformity and error-weighted voting
        DeviceBufferPtr before;
        for (size_t l = levels; l-- > 0;)
        {
            const StylitTarget& target = _targets[l];
            const DeviceBufferPtr &style = source.style[l], &g0 = source.g0[l], &g1 = source.g1[l];
            const uint32_t sw = source.w[l], sh = source.h[l];
            const bool isSmallest = l == levels - 1;
            DeviceBufferPtr synth = target.synthA, next = target.synthB;

            StylitLevelUniforms lu{};
            lu.tgtW = tw[l];
            lu.tgtH = th[l];
            lu.srcW = sw;
            lu.srcH = sh;
            lu.uniformity = std::clamp(settings.stylitUniformity, 0.0f, 2.0f);
            lu.styleWeight = std::clamp(settings.stylitStyleWeight, 0.0f, 2.0f);
            lu.seed = settings.seed + int(l) * 101;
            const auto runLevel = [&](Kernel kernel, std::initializer_list<KernelArgument> arguments) {
                _device->run(kernel, tw[l], th[l], arguments);
            };

            if (isSmallest)
                runLevel(Kernel::stylit_init_nnf, {target.g0, target.g1, g0, g1, style, target.nnf, synth, lu});
            else
            {
                lu.prevTgtW = tw[l + 1];
                lu.prevTgtH = th[l + 1];
                lu.prevSrcW = source.w[l + 1];
                lu.prevSrcH = source.h[l + 1];
                runLevel(Kernel::stylit_upsample_half4, {before, synth, sizes(tw[l + 1], th[l + 1], tw[l], th[l])});
                runLevel(Kernel::stylit_upsample_nnf,
                         {_targets[l + 1].nnf, target.g0, target.g1, synth, g0, g1, style, target.nnf, lu});
            }

            // Few rounds for a preview, and for a final picture as many as it takes to settle.
            const int rounds = settings.stylitPreview ? (l >= 2 ? 3 : l == 1 ? 2 : 1) : l >= 2 ? 4 : 3;
            const int sweeps = settings.stylitPreview ? 1 : 2;
            const uint32_t sourcePixels = sw * sh;
            const std::array<uint32_t, 2> sourceSize = {sw, sh};
            for (int round = 0; round < rounds; ++round)
            {
                lu.iter = round;
                lu.isFirstIter = isSmallest && round == 0 ? 1 : 0;

                // How often each place of the example is in use
                _device->run(Kernel::stylit_clear_occ, sourcePixels, 1, {source.occ, source.counts, sourcePixels});
                _device->run(Kernel::stylit_count_valid_src, sw, sh, {g1, source.counts, sourceSize});
                runLevel(Kernel::stylit_count_occ, {target.nnf, target.g1, source.occ, source.counts, lu});
                _device->run(Kernel::stylit_blur_occ, sw, sh, {source.occ, source.counts, source.occBlur, sourceSize});

                // PatchMatch, on the black and then on the white squares of a checkerboard
                for (int sweep = 0; sweep < sweeps; ++sweep)
                    for (int parity = 0; parity <= 1; ++parity)
                    {
                        lu.iter = round * sweeps + sweep;
                        lu.parity = parity;
                        runLevel(Kernel::stylit_patchmatch_step,
                                 {target.g0, target.g1, synth, g0, g1, style, source.occBlur, target.nnf, lu});
                    }

                // Voting, among fewer neighbours the last time, which leaves strokes crisp
                lu._pad0 = l == 0 && round == rounds - 1 ? 1 : 0;
                runLevel(Kernel::stylit_vote, {target.nnf, target.g1, style, next, lu});
                std::swap(synth, next);
            }
            before = synth;
        }

        // 3. The colors of the scene, and the lines
        run(Kernel::stylit_finalize, {before, _targets[0].g0, _color, _albedo, _lines, _out, prep});
        break;
    }
    case FrameStyleMode::kGouache:
    case FrameStyleMode::kOil:
    case FrameStyleMode::kPainterly:
    default:
        relight();
        run(settings.mode == FrameStyleMode::kGouache ? Kernel::gouache_finish
            : settings.mode == FrameStyleMode::kOil   ? Kernel::oil_impasto_kuwahara
                                                      : Kernel::paint_anisotropic_kuwahara,
            {_halfA, _halfB, _primId, _lines, _out, u});
        break;
    }
    if (!_device->finish(&result.error))
    {
        if (result.error != StyleDevice::kCancelled)
            forget();
        return result;
    }
    // Not before: one that was cut short has to be made again.
    _source.isBuilt = _source.isBuilt || isStylit;

    result.color.resize(pixels * 4);
    _out->read(result.color.data(), result.color.size() * sizeof(float));
    result.ok = true;
    return result;
}

}  // namespace usdcc_npr
