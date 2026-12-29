#include "hydra/lineStyle.h"

#include "hydra/renderParam.h"

#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/vt/array.h>
#include <pxr/imaging/hd/dataSource.h>
#include <pxr/imaging/hd/sceneDelegate.h>
#include <pxr/imaging/hd/sceneIndex.h>

#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>
#include <string>

PXR_NAMESPACE_OPEN_SCOPE

TF_DEFINE_PUBLIC_TOKENS(HdUlrLineTokens, HDULR_LINE_TOKENS);

namespace {

// Pixels. More covers any picture, and still counts in whole numbers.
constexpr float kWidest = 1e5f;
// Pixels, of a picture's height.
constexpr float kHighest = 1e6f;
// Widths of a line.
constexpr float kLongest = 1e4f;
constexpr int kMostCopies = 16;
// The most voxels along a side of a volume that one may ask for: that is half a gigabyte.
constexpr int kMostResolution = 512;
constexpr size_t kMostTones = 32;
// Pixels by which the tones of smoke are blurred.
constexpr float kMostSmooth = 100.0f;
// Of strokes over each other.
constexpr float kMostStrokes = 100.0f;
// Units of the scene.
constexpr float kFurthest = 1e30f;

HdContainerDataSourceHandle ReadContainer(HdRenderIndex const& index, SdfPath const& id, TfToken const& name)
{
    const HdSceneIndexBaseRefPtr scene = index.GetTerminalSceneIndex();
    if (!scene)
        return nullptr;
    HdContainerDataSourceHandle const prim = scene->GetPrim(id).dataSource;
    return prim ? HdContainerDataSource::Cast(prim->Get(name)) : nullptr;
}

template <class T>
std::optional<T> Read(VtValue const& value)
{
    const VtValue cast = VtValue::Cast<T>(value);
    return cast.IsHolding<T>() ? std::optional<T>(cast.UncheckedGet<T>()) : std::nullopt;
}

// Numbers with spaces, commas or brackets between them.
std::optional<std::vector<float>> ReadNumbers(std::string text)
{
    std::replace_if(text.begin(), text.end(), [](char c) { return c == ',' || c == '(' || c == ')'; }, ' ');
    std::istringstream stream(text);
    stream.imbue(std::locale::classic());
    std::vector<float> numbers;
    for (float number; stream >> number;)
        numbers.push_back(number);
    return stream.eof() ? std::make_optional(numbers) : std::nullopt;
}

std::optional<std::vector<float>> ReadDashes(VtValue const& value)
{
    if (value.IsHolding<VtFloatArray>())
    {
        const VtFloatArray& dashes = value.UncheckedGet<VtFloatArray>();
        return std::vector<float>(dashes.cbegin(), dashes.cend());
    }
    if (value.IsHolding<VtDoubleArray>())
    {
        const VtDoubleArray& dashes = value.UncheckedGet<VtDoubleArray>();
        return std::vector<float>(dashes.cbegin(), dashes.cend());
    }
    const std::optional<std::string> written = Read<std::string>(value);
    if (!written)
        return std::nullopt;
    std::optional<std::vector<float>> const dashes = ReadNumbers(*written);
    if (!dashes)
        TF_WARN("usdcc Line: '%s' is not a list of dashes and gaps", written->c_str());
    return dashes;
}

std::optional<ulr::Medium> ReadMedium(VtValue const& value)
{
    const std::optional<TfToken> name = Read<TfToken>(value);
    if (!name || name->IsEmpty())
        return std::nullopt;
    if (*name == HdUlrLineTokens->ink)
        return ulr::Medium::kInk;
    if (*name == HdUlrLineTokens->pencil)
        return ulr::Medium::kPencil;
    if (*name == HdUlrLineTokens->oil)
        return ulr::Medium::kOil;
    if (*name == HdUlrLineTokens->watercolor)
        return ulr::Medium::kWatercolor;
    if (*name == HdUlrLineTokens->pastel)
        return ulr::Medium::kPastel;
    if (*name == HdUlrLineTokens->crayon)
        return ulr::Medium::kCrayon;
    if (*name == HdUlrLineTokens->airbrush)
        return ulr::Medium::kAirbrush;
    TF_WARN("usdcc Line: no medium '%s'; there are 'ink', 'pencil', 'pastel', 'crayon', 'oil', 'watercolor' and "
            "'airbrush'",
            name->GetText());
    return std::nullopt;
}

}  // namespace

std::optional<GfVec3f> HdUlrReadColor(VtValue const& value)
{
    if (!value.IsHolding<std::string>())
        return Read<GfVec3f>(value);
    std::string const& text = value.UncheckedGet<std::string>();
    std::optional<std::vector<float>> const numbers = ReadNumbers(text);
    if (numbers && numbers->size() == 3)
        return GfVec3f(numbers->data());
    if (!numbers || !numbers->empty())
        TF_WARN("usdcc Line: '%s' is not a color: red, green and blue from 0 to 1", text.c_str());
    return std::nullopt;
}

ulr::StyleEdits HdUlrReadStyle(std::function<VtValue(TfToken const&)> const& get)
{
    ulr::StyleEdits style;
    style.show = Read<bool>(get(HdUlrLineTokens->show));
    style.width = Read<float>(get(HdUlrLineTokens->width));
    if (style.width)
        style.width = std::min(*style.width, kWidest);
    style.color = HdUlrReadColor(get(HdUlrLineTokens->color));
    style.opacity = Read<float>(get(HdUlrLineTokens->opacity));
    if (style.opacity)
        style.opacity = std::clamp(*style.opacity, 0.0f, 1.0f);
    style.dashes = ReadDashes(get(HdUlrLineTokens->dashes));

    // Nothing useful is outside the limits, and some of it would take very long.
    const auto number = [&](TfToken const& name, float low, float high) {
        std::optional<float> const value = Read<float>(get(name));
        return value && std::isfinite(*value) ? std::make_optional(std::clamp(*value, low, high)) : std::nullopt;
    };
    style.referenceHeight = number(HdUlrLineTokens->referenceHeight, 0.0f, kHighest);
    style.taper = number(HdUlrLineTokens->taper, 0.0f, kLongest);
    style.tip = number(HdUlrLineTokens->tip, 0.0f, 1.0f);
    style.gap = number(HdUlrLineTokens->gap, 0.0f, kLongest);
    style.extend = number(HdUlrLineTokens->extend, -kLongest, kLongest);
    style.breakAngle = number(HdUlrLineTokens->breakAngle, 1.0f, 180.0f);
    style.pressure = number(HdUlrLineTokens->pressure, 0.0f, 1.0f);
    style.wobble = number(HdUlrLineTokens->wobble, 0.0f, kLongest);
    style.wobbleLength = number(HdUlrLineTokens->wobbleLength, 1.0f, kLongest);
    style.nibAngle = number(HdUlrLineTokens->nibAngle, -360.0f, 360.0f);
    style.nibContrast = number(HdUlrLineTokens->nibContrast, 0.0f, 1.0f);
    style.distanceWeight = number(HdUlrLineTokens->distanceWeight, 0.0f, 1.0f);
    style.fullDistance = number(HdUlrLineTokens->fullDistance, 0.0f, kFurthest);
    style.shapeWeight = number(HdUlrLineTokens->shapeWeight, -1.0f, 1.0f);
    style.copies = Read<int>(get(HdUlrLineTokens->copies));
    if (style.copies)
        style.copies = std::clamp(*style.copies, 1, kMostCopies);
    style.seed = Read<int>(get(HdUlrLineTokens->seed));
    style.flatEnds = Read<bool>(get(HdUlrLineTokens->flatEnds));
    style.buildup = Read<bool>(get(HdUlrLineTokens->buildup));
    style.medium = ReadMedium(get(HdUlrLineTokens->medium));
    style.touch = number(HdUlrLineTokens->touch, 0.0f, 1.0f);
    style.darkness = number(HdUlrLineTokens->darkness, 0.0f, 1.0f);
    style.smudge = number(HdUlrLineTokens->smudge, 0.0f, 1.0f);
    style.smudgeLength = number(HdUlrLineTokens->smudgeLength, 0.0f, 20.0f);
    style.load = number(HdUlrLineTokens->load, 0.0f, 4.0f);
    style.runOut = number(HdUlrLineTokens->runOut, 0.0f, 1.0f);
    style.bristles = number(HdUlrLineTokens->bristles, 0.0f, 1.0f);
    style.relief = number(HdUlrLineTokens->relief, 0.0f, 4.0f);
    style.gloss = number(HdUlrLineTokens->gloss, 0.0f, 1.0f);
    style.mix = number(HdUlrLineTokens->mix, 0.0f, 1.0f);
    style.granulation = number(HdUlrLineTokens->granulation, 0.0f, 1.0f);
    style.softness = number(HdUlrLineTokens->softness, 0.0f, 1.0f);
    style.speckle = number(HdUlrLineTokens->speckle, 0.0f, 1.0f);
    style.bleed = number(HdUlrLineTokens->bleed, 0.0f, 4.0f);
    style.wetInWet = Read<bool>(get(HdUlrLineTokens->wetInWet));
    style.mixColor = HdUlrReadColor(get(HdUlrLineTokens->mixColor));
    // Paint is mixed from it, and what is no color would spread.
    if (style.mixColor)
    {
        GfVec3f& c = *style.mixColor;
        if (std::isfinite(c[0]) && std::isfinite(c[1]) && std::isfinite(c[2]))
            c = GfVec3f(std::clamp(c[0], 0.0f, 1.0f), std::clamp(c[1], 0.0f, 1.0f), std::clamp(c[2], 0.0f, 1.0f));
        else
            style.mixColor.reset();
    }
    return style;
}

ulr::StyleBinding HdUlrReadBinding(HdRenderIndex const& index, SdfPath const& id)
{
    ulr::StyleBinding binding;
    HdContainerDataSourceHandle const container = ReadContainer(index, id, HdUlrLineTokens->lineBinding);
    if (!container)
        return binding;
    const auto read = [&](TfToken const& name) {
        auto const source = HdTypedSampledDataSource<VtArray<SdfPath>>::Cast(container->Get(name));
        const VtArray<SdfPath> targets = source ? source->GetTypedValue(0.0f) : VtArray<SdfPath>();
        // A relationship without a target asks for no style.
        return !source ? SdfPath() : targets.empty() ? SdfPath::AbsoluteRootPath() : targets.cfront();
    };
    binding.all = read(HdUlrLineTokens->style);
    binding.hidden = read(HdUlrLineTokens->hiddenStyle);
    binding.under = read(HdUlrLineTokens->underStyle);
    binding.reflection = read(HdUlrLineTokens->reflectionStyle);
    binding.through = read(HdUlrLineTokens->throughStyle);
    for (int t = 0; t < ulr::kLineTypeCount; ++t)
        binding.types[size_t(t)] = read(TfToken(std::string(ulr::lineTypeName(ulr::LineType(t))) + ":style"));
    return binding;
}

std::optional<ulr::MotionKind> HdUlrReadMotionKind(VtValue const& value)
{
    const std::optional<TfToken> name = Read<TfToken>(value);
    if (!name || name->IsEmpty())
        return std::nullopt;
    // A smear is not drawn with lines: a filter before every renderer makes the mesh long (see src/smear). The
    // places of such a mesh at earlier frames would be those of the long one too.
    if (*name == HdUlrLineTokens->none || *name == HdUlrLineTokens->smear)
        return ulr::MotionKind::kNone;
    if (*name == HdUlrLineTokens->lines)
        return ulr::MotionKind::kLines;
    if (*name == HdUlrLineTokens->multiples)
        return ulr::MotionKind::kMultiples;
    TF_WARN("usdcc Line: no motion '%s'; there are 'none', 'lines', 'multiples' and 'smear'", name->GetText());
    return std::nullopt;
}

HdUlrMotion HdUlrReadMotion(HdRenderIndex const& index, SdfPath const& id)
{
    HdUlrMotion motion;
    HdContainerDataSourceHandle const container = ReadContainer(index, id, HdUlrLineTokens->lineBinding);
    if (!container)
        return motion;
    const auto read = [&](TfToken const& name) {
        auto const source = HdSampledDataSource::Cast(container->Get(name));
        return source ? source->GetValue(0.0f) : VtValue();
    };
    motion.kind = HdUlrReadMotionKind(read(HdUlrLineTokens->motion));
    motion.joints = read(HdUlrLineTokens->motionJoints).GetWithDefault<VtTokenArray>();
    motion.figure = read(HdUlrLineTokens->motionFigure).GetWithDefault<SdfPath>();
    return motion;
}

ulr::VolumeLook HdUlrReadVolumeLook(HdRenderIndex const& index, SdfPath const& id, HdUlrVolumeReading* reading)
{
    ulr::VolumeLook look;
    *reading = {};
    HdContainerDataSourceHandle const container = ReadContainer(index, id, HdUlrLineTokens->lineBinding);
    if (!container)
        return look;
    const auto read = [&](TfToken const& name) {
        auto const source = HdSampledDataSource::Cast(container->Get(name));
        return source ? source->GetValue(0.0f) : VtValue();
    };
    if (const std::optional<TfToken> fill = Read<TfToken>(read(HdUlrLineTokens->volumeFill)); fill && !fill->IsEmpty())
    {
        if (*fill == HdUlrLineTokens->shapes)
            look.fill = ulr::VolumeLook::Fill::kShapes;
        else if (*fill == HdUlrLineTokens->strokes)
            look.fill = ulr::VolumeLook::Fill::kStrokes;
        else if (*fill != HdUlrLineTokens->none)
            TF_WARN("usdcc Line: no fill '%s' for a volume; there are 'none', 'shapes' and 'strokes'", fill->GetText());
    }
    const VtArray<SdfPath> styles = read(HdUlrLineTokens->volumeFillStyle).GetWithDefault<VtArray<SdfPath>>();
    if (!styles.empty())
        look.style = styles.cfront();
    // Numbers that are none would go on into every pixel.
    const auto readNumber = [&](TfToken const& name, float least, float most) {
        const std::optional<float> value = Read<float>(read(name));
        return value && std::isfinite(*value) ? std::optional<float>(std::clamp(*value, least, most)) : std::nullopt;
    };
    const auto isColor = [](GfVec3f const& c) {
        return std::isfinite(c[0]) && std::isfinite(c[1]) && std::isfinite(c[2]);
    };
    if (const std::optional<VtVec3fArray> colors = Read<VtVec3fArray>(read(HdUlrLineTokens->volumeColors));
        colors && !colors->empty() && std::all_of(colors->cbegin(), colors->cend(), isColor))
        look.colors.assign(colors->cbegin(), colors->cbegin() + std::min(colors->size(), kMostTones));
    if (const std::optional<GfVec3f> hot = HdUlrReadColor(read(HdUlrLineTokens->volumeHotColor)); hot && isColor(*hot))
        look.hotColor = *hot;
    const size_t cuts = look.colors.size() - 1;
    const std::optional<VtFloatArray> asked = Read<VtFloatArray>(read(HdUlrLineTokens->volumeCuts));
    const bool fits = asked && asked->size() == cuts &&
                      std::all_of(asked->cbegin(), asked->cend(), [](float cut) { return std::isfinite(cut); });
    if (fits)
    {
        look.cuts.assign(asked->cbegin(), asked->cend());
        std::sort(look.cuts.begin(), look.cuts.end());
    }
    else
    {
        if (asked && !asked->empty())
            TF_WARN("usdcc Line: <%s> has %zu tones and needs %zu cuts between them, not %zu", id.GetText(),
                    look.colors.size(), cuts, asked->size());
        // As far from each other as the default ones, which are around the same middle, or closer if there are many.
        look.cuts.resize(cuts);
        const float step = std::min(0.2f, 0.8f / float(cuts + 1));
        for (size_t i = 0; i < cuts; ++i)
            look.cuts[i] = 0.4f + step * (float(i) - 0.5f * float(cuts - 1));
    }
    look.strength = double(readNumber(HdUlrLineTokens->volumeStrength, 0.0f, kFurthest).value_or(0.0f));
    look.hottest = double(readNumber(HdUlrLineTokens->volumeHottest, 0.0f, kFurthest).value_or(0.0f));
    look.smooth = readNumber(HdUlrLineTokens->volumeSmooth, 0.0f, kMostSmooth).value_or(look.smooth);
    look.strokes = readNumber(HdUlrLineTokens->volumeStrokes, 0.1f, kMostStrokes).value_or(look.strokes);
    // The path is whole, whether or not the file is there yet (see lineStyleAdapter.cpp).
    if (const std::optional<SdfAssetPath> places = Read<SdfAssetPath>(read(HdUlrLineTokens->volumePlaces)))
        look.places = places->GetAssetPath();
    if (const std::optional<int> most = Read<int>(read(HdUlrLineTokens->volumeResolution)))
        reading->resolution = std::clamp(*most, 2, kMostResolution);
    reading->isOverTime = Read<int>(read(HdUlrLineTokens->volumeFrames)).value_or(1) > 1;
    return look;
}

void HdUlrLineStyle::Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits)
{
    HdContainerDataSourceHandle const container =
        ReadContainer(sceneDelegate->GetRenderIndex(), GetId(), HdUlrLineTokens->line);
    const ulr::StyleEdits style = HdUlrReadStyle([&](TfToken const& name) {
        auto const source = container ? HdSampledDataSource::Cast(container->Get(name)) : nullptr;
        return source ? source->GetValue(0.0f) : VtValue();
    });
    static_cast<HdUlrRenderParam*>(renderParam)->EditScene()->setStyle(GetId(), style);
    *dirtyBits = HdChangeTracker::Clean;
}

void HdUlrLineStyle::Finalize(HdRenderParam* renderParam)
{
    static_cast<HdUlrRenderParam*>(renderParam)->EditScene()->removeStyle(GetId());
}

PXR_NAMESPACE_CLOSE_SCOPE
