#include "hydra/renderSettings.h"

#include "hydra/lineStyle.h"

#include <pxr/base/tf/diagnostic.h>
#include <pxr/imaging/hd/sceneIndex.h>
#include <pxr/imaging/hd/utils.h>

#include <algorithm>
#include <cmath>
#include <string>

PXR_NAMESPACE_OPEN_SCOPE

TF_DEFINE_PUBLIC_TOKENS(HdUlrSettingsTokens, HDULR_SETTINGS_TOKENS);
TF_DEFINE_PUBLIC_TOKENS(HdUlrAovTokens, HDULR_AOV_TOKENS);

namespace {

// "line:width", or for one kind of line "line:outline:width".
TfToken StyleSetting(std::string const& kind, TfToken const& name)
{
    return TfToken("line:" + (kind.empty() ? "" : kind + ":") + name.GetString());
}

// The active RenderSettings prim's data, or nothing.
HdContainerDataSourceHandle FindActivePrim(HdRenderIndex const& index)
{
    HdSceneIndexBaseRefPtr const scene = index.GetTerminalSceneIndex();
    SdfPath active;
    return HdUtils::HasActiveRenderSettingsPrim(scene, &active) ? scene->GetPrim(active).dataSource : nullptr;
}

// Finds the value that counts for a setting.
class SettingFinder
{
public:
    SettingFinder(HdRenderDelegate const& delegate, VtDictionary const& stageSettings)
        : _delegate(delegate), _stageSettings(stageSettings)
    {
    }

    // Empty when nobody has set it, and it has no default.
    VtValue find(TfToken const& key) const
    {
        const VtValue host = _delegate.GetRenderSetting(key);
        if (_isChanged(key, host))
            return host;
        const auto own = _stageSettings.find(key.GetString());
        if (own != _stageSettings.end())
            return own->second;
        // An empty text stands for a setting that is left out: a host's UI has no other way.
        return _isEmptyText(host) ? VtValue() : host;
    }

    // Whether the host or the stage says something else than the default.
    bool isGiven(TfToken const& key) const
    {
        return _isChanged(key, _delegate.GetRenderSetting(key)) || _stageSettings.count(key.GetString()) > 0;
    }

    template <class T>
    T find(TfToken const& key, T const& fallback) const
    {
        const VtValue value = find(key);
        const VtValue cast = VtValue::Cast<T>(value);
        if (!value.IsEmpty() && cast.IsEmpty())
            TF_WARN("usdcc Line: '%s' can't be a %s; it is ignored", key.GetText(), value.GetTypeName().c_str());
        return cast.GetWithDefault<T>(fallback);
    }

private:
    static bool _isEmptyText(VtValue const& value)
    {
        return value.IsHolding<std::string>() && value.UncheckedGet<std::string>().empty();
    }

    // Hydra gives the delegate all defaults as if the host had set them. So one that a host really
    // sets to the default can't be told from one it leaves alone.
    static bool _isChanged(TfToken const& key, VtValue const& host)
    {
        if (host.IsEmpty() || _isEmptyText(host))
            return false;
        static const HdRenderSettingDescriptorList descriptors = HdUlrSettingDescriptors();
        for (HdRenderSettingDescriptor const& descriptor : descriptors)
            if (descriptor.key == key)
                return VtValue::CastToTypeOf(host, descriptor.defaultValue) != descriptor.defaultValue;
        return true;
    }

    HdRenderDelegate const& _delegate;
    VtDictionary const& _stageSettings;
};

ulr::StyleEdits ReadStyle(SettingFinder const& settings, std::string const& kind)
{
    ulr::StyleEdits style =
        HdUlrReadStyle([&](TfToken const& name) { return settings.find(StyleSetting(kind, name)); });
    // But for the line itself, a width of 0 stands for one that is left out.
    if (!kind.empty() && style.width && !(*style.width > 0.0f))
        style.width.reset();
    // One reference height goes for all the settings.
    if (!kind.empty())
        style.referenceHeight.reset();
    return style;
}

// What the settings say about motion: all of it, or only what says when a mesh is asked where it was.
ulr::MotionSettings ReadMotion(SettingFinder const& finder, bool all)
{
    ulr::MotionSettings motion;
    if (const std::optional<ulr::MotionKind> kind = HdUlrReadMotionKind(finder.find(HdUlrSettingsTokens->motion)))
        motion.kind = *kind;
    const auto number = [&](TfToken const& key, float fallback, float low, float high) {
        const float value = finder.find(key, fallback);
        return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
    };
    motion.length = number(HdUlrSettingsTokens->motionLength, motion.length, 0.0f, 100.0f);
    motion.subframes = std::clamp(finder.find(HdUlrSettingsTokens->motionSubframes, motion.subframes), 1, 16);
    if (!all)
        return motion;
    motion.count = std::clamp(finder.find(HdUlrSettingsTokens->motionCount, motion.count), 1, 16);
    motion.threshold = number(HdUlrSettingsTokens->motionThreshold, motion.threshold, 0.0f, 1e6f);
    motion.spacing = number(HdUlrSettingsTokens->motionSpacing, motion.spacing, 0.5f, 1e5f);
    motion.spacingDisarray = number(HdUlrSettingsTokens->motionSpacingDisarray, motion.spacingDisarray, 0.0f, 1.0f);
    motion.group = std::clamp(finder.find(HdUlrSettingsTokens->motionGroup, motion.group), 1, 100);
    motion.groupSpacing = number(HdUlrSettingsTokens->motionGroupSpacing, motion.groupSpacing, 0.0f, 1e3f);
    motion.lengthDisarray = number(HdUlrSettingsTokens->motionLengthDisarray, motion.lengthDisarray, 0.0f, 1.0f);
    motion.offset = number(HdUlrSettingsTokens->motionOffset, motion.offset, 0.0f, 1e5f);
    motion.widthDisarray = number(HdUlrSettingsTokens->motionWidthDisarray, motion.widthDisarray, 0.0f, 1.0f);
    motion.replace = finder.find(HdUlrSettingsTokens->motionReplace, motion.replace);
    motion.whole = finder.find(HdUlrSettingsTokens->motionWhole, motion.whole);
    return motion;
}

// The kind of line that is in a mirror.
const std::string kReflection = "reflection";
// The kind of line that is behind something clear.
const std::string kThrough = "through";
// More mirrors than this take too long.
constexpr int kMostMirrors = 64;
// The color of ulr::Paper, as a text.
const std::string kPaperColor = "0.93 0.92 0.87";

}  // namespace

HdRenderSettingDescriptorList HdUlrSettingDescriptors()
{
    const ulr::Settings defaults;
    const ulr::LineStyle& line = defaults.styles.line;
    const std::string solid;
    // A text: OpenUSD's engine shows a host no settings of any other type but numbers and flags.
    const std::string black = "0 0 0";
    HdRenderSettingDescriptorList list = {
        {"Line Width", StyleSetting("", HdUlrLineTokens->width), VtValue(line.width)},
        {"Reference Height (of the picture in which widths are pixels; 0: of any)",
         StyleSetting("", HdUlrLineTokens->referenceHeight), VtValue(defaults.styles.referenceHeight)},
        {"Line Color (linear red, green, blue)", StyleSetting("", HdUlrLineTokens->color), VtValue(black)},
        {"Line Opacity", StyleSetting("", HdUlrLineTokens->opacity), VtValue(line.opacity)},
        {"Line Dashes", StyleSetting("", HdUlrLineTokens->dashes), VtValue(solid)},
    };
    const std::pair<const char*, ulr::LineType> types[] = {{"Motion", ulr::kLineMotion},
                                                           {"Outline", ulr::kLineOutline},
                                                           {"Crease", ulr::kLineCrease},
                                                           {"Border", ulr::kLineBorder},
                                                           {"Authored", ulr::kLineAuthored},
                                                           {"Intersection", ulr::kLineIntersection}};
    for (const auto& [label, type] : types)
    {
        const std::string kind = ulr::lineTypeName(type);
        list.push_back({std::string("Show ") + label + " Lines", StyleSetting(kind, HdUlrLineTokens->show),
                        VtValue(true)});
        list.push_back({std::string(label) + " Width (0: Line Width)", StyleSetting(kind, HdUlrLineTokens->width),
                        VtValue(0.0f)});
    }
    list.push_back({"Show Hidden Lines", StyleSetting("hidden", HdUlrLineTokens->show), VtValue(false)});
    list.push_back({"Hidden Width (0: half the Line Width)", StyleSetting("hidden", HdUlrLineTokens->width),
                    VtValue(0.0f)});
    list.push_back({"Show Lines in Mirrors", StyleSetting(kReflection, HdUlrLineTokens->show), VtValue(false)});
    list.push_back({"Width in Mirrors (0: as outside)", StyleSetting(kReflection, HdUlrLineTokens->width),
                    VtValue(0.0f)});
    list.push_back({"Opacity in Mirrors", StyleSetting(kReflection, HdUlrLineTokens->opacity), VtValue(0.5f)});
    list.push_back({"Most Mirrors", HdUlrSettingsTokens->mirrors, VtValue(defaults.mirrors)});
    list.push_back({"Show Lines behind Clear Surfaces", StyleSetting(kThrough, HdUlrLineTokens->show), VtValue(false)});
    list.push_back({"Width behind Clear Surfaces (0: as outside)", StyleSetting(kThrough, HdUlrLineTokens->width),
                    VtValue(0.0f)});
    list.push_back({"Fade behind Clear Surfaces (0: not at all, 1: by what they hold back)",
                    HdUlrSettingsTokens->throughFade, VtValue(defaults.styles.throughFade)});
    list.push_back({"Paper Grain (pixels at the reference height)", HdUlrSettingsTokens->grainSize, VtValue(defaults.styles.paper.grain)});
    list.push_back({"Grain Stays On (paper, line)", HdUlrSettingsTokens->grainAnchor,
                    VtValue(HdUlrSettingsTokens->paper)});
    list.push_back({"Paper (plain, coldPressed, rough, laid, canvas)", HdUlrSettingsTokens->paperKind,
                    VtValue(HdUlrSettingsTokens->plain)});
    list.push_back({"Show Paper", HdUlrSettingsTokens->paperShow, VtValue(defaults.styles.paper.show)});
    list.push_back({"Paper Color (linear red, green, blue)", HdUlrSettingsTokens->paperColor, VtValue(kPaperColor)});
    list.push_back({"Crease Angle", HdUlrSettingsTokens->creaseAngle, VtValue(defaults.creaseAngle)});
    list.push_back({"Curve Tolerance (pixels of the picture)", HdUlrSettingsTokens->curveTolerance, VtValue(defaults.curveTolerance)});
    list.push_back({"Round Coarse Meshes (svg, always, never)", HdUlrSettingsTokens->roundMeshes,
                    VtValue(HdUlrSettingsTokens->svg)});
    list.push_back({"Hide Occluded Lines", HdUlrSettingsTokens->hideOccluded, VtValue(defaults.hideOccluded)});
    list.push_back({"Visibility (rounding, clip)", HdUlrSettingsTokens->visibility,
                    VtValue(HdUlrSettingsTokens->rounding)});
    list.push_back({"Depth of Field (as the camera's f-stop and focus distance)", HdUlrSettingsTokens->depthOfField,
                    VtValue(defaults.depthOfField)});
    list.push_back({"Preview (faster: coarser curves, no depth of field)", HdUlrSettingsTokens->preview,
                    VtValue(defaults.preview)});
    // On, unlike in the core: a host's viewport is where someone clicks.
    list.push_back({"Pick Surfaces (in a viewport: ids and depth between the lines too)",
                    HdUlrSettingsTokens->pickSurfaces, VtValue(true)});
    const ulr::MotionSettings& motion = defaults.motion;
    list.push_back({"Motion (none, lines, multiples)", HdUlrSettingsTokens->motion, VtValue(HdUlrLineTokens->none)});
    list.push_back({"Motion Length (frames)", HdUlrSettingsTokens->motionLength, VtValue(motion.length)});
    list.push_back({"Motion Subframes", HdUlrSettingsTokens->motionSubframes, VtValue(motion.subframes)});
    list.push_back({"Motion Threshold (pixels a frame, at the reference height)", HdUlrSettingsTokens->motionThreshold,
                    VtValue(motion.threshold)});
    list.push_back({"Motion Line Spacing (pixels at the reference height)", HdUlrSettingsTokens->motionSpacing, VtValue(motion.spacing)});
    list.push_back({"Motion Lines Replace the Rear Outline", HdUlrSettingsTokens->motionReplace,
                    VtValue(motion.replace)});
    list.push_back({"Motion of Whole Figures", HdUlrSettingsTokens->motionWhole, VtValue(motion.whole)});
    list.push_back({"Multiples", HdUlrSettingsTokens->motionCount, VtValue(motion.count)});
    list.push_back({"File for Write SVG", HdUlrSettingsTokens->svgFile, VtValue(std::string())});
    return list;
}

HdRenderSettingsSchema HdUlrFindRenderSettings(HdRenderIndex const& index)
{
    HdContainerDataSourceHandle const prim = FindActivePrim(index);
    return prim ? HdRenderSettingsSchema::GetFromParent(prim) : HdRenderSettingsSchema(nullptr);
}

VtDictionary HdUlrReadStageSettings(HdRenderIndex const& index)
{
    VtDictionary settings;
    HdContainerDataSourceHandle const prim = FindActivePrim(index);
    // The delegate's own adapter puts them there. Hydra has them too, but says 0 for one without a value.
    auto const all = prim ? HdContainerDataSource::Cast(prim->Get(HdUlrLineTokens->line)) : nullptr;
    if (!all)
        return settings;
    for (TfToken const& name : all->GetNames())
        if (auto const source = HdSampledDataSource::Cast(all->Get(name)))
            settings["line:" + name.GetString()] = source->GetValue(0.0f);
    return settings;
}

ulr::Lens HdUlrReadLens(HdCamera const* camera, HdRenderIndex const& index)
{
    // UsdGeomCamera: an f-stop of 0 is no defocusing. Of the lengths, Hydra has all in the scene's unit.
    const auto isSet = [](float value) { return std::isfinite(value) && value > 0.0f; };
    if (!camera || camera->GetProjection() != HdCamera::Perspective || !isSet(camera->GetFStop()) ||
        !isSet(camera->GetFocusDistance()) || !isSet(camera->GetFocalLength()))
        return {};
    if (HdRenderSettingsSchema const settings = HdUlrFindRenderSettings(index))
        if (auto const disabled = settings.GetDisableDepthOfField(); disabled && disabled->GetTypedValue(0.0f))
            return {};
    return {0.5 * double(camera->GetFocalLength()) / double(camera->GetFStop()), double(camera->GetFocusDistance())};
}

ulr::Settings HdUlrReadSettings(HdRenderDelegate const& delegate, VtDictionary const& stageSettings)
{
    const SettingFinder finder(delegate, stageSettings);
    ulr::Settings settings;
    const ulr::StyleEdits line = ReadStyle(finder, "");
    line.apply(&settings.styles.line);
    if (line.referenceHeight)
        settings.styles.referenceHeight = *line.referenceHeight;
    for (int t = 0; t < ulr::kLineTypeCount; ++t)
        settings.styles.types[size_t(t)] = ReadStyle(finder, ulr::lineTypeName(ulr::LineType(t)));
    settings.styles.hidden = ReadStyle(finder, "hidden");
    settings.styles.under = ReadStyle(finder, "under");
    settings.styles.reflection = ReadStyle(finder, kReflection);
    // The default is for a line over a picture only.
    if (!finder.isGiven(StyleSetting(kReflection, HdUlrLineTokens->opacity)))
        settings.styles.reflection.opacity.reset();
    settings.mirrors = std::clamp(finder.find(HdUlrSettingsTokens->mirrors, settings.mirrors), 0, kMostMirrors);
    settings.styles.through = ReadStyle(finder, kThrough);
    if (const float fade = finder.find(HdUlrSettingsTokens->throughFade, settings.styles.throughFade);
        std::isfinite(fade))
        settings.styles.throughFade = std::clamp(fade, 0.0f, 1.0f);
    ulr::Paper& paper = settings.styles.paper;
    const float grain = finder.find(HdUlrSettingsTokens->grainSize, paper.grain);
    if (std::isfinite(grain))
        paper.grain = std::clamp(grain, 0.1f, 100.0f);
    paper.seed = finder.find(HdUlrSettingsTokens->grainSeed, paper.seed);
    const TfToken anchor = finder.find(HdUlrSettingsTokens->grainAnchor, HdUlrSettingsTokens->paper);
    paper.isOnLines = anchor == HdUlrSettingsTokens->line;
    if (!paper.isOnLines && anchor != HdUlrSettingsTokens->paper)
        TF_WARN("usdcc Line: grain can't stay on '%s'; using 'paper'", anchor.GetText());
    const TfToken kind = finder.find(HdUlrSettingsTokens->paperKind, HdUlrSettingsTokens->plain);
    const std::pair<TfToken, ulr::PaperKind> kinds[] = {{HdUlrSettingsTokens->plain, ulr::PaperKind::kPlain},
                                                        {HdUlrSettingsTokens->coldPressed, ulr::PaperKind::kColdPressed},
                                                        {HdUlrSettingsTokens->rough, ulr::PaperKind::kRough},
                                                        {HdUlrSettingsTokens->laid, ulr::PaperKind::kLaid},
                                                        {HdUlrSettingsTokens->canvas, ulr::PaperKind::kCanvas}};
    const auto found =
        std::find_if(std::begin(kinds), std::end(kinds), [&](auto const& k) { return k.first == kind; });
    if (found != std::end(kinds))
        paper.kind = found->second;
    else
        TF_WARN("usdcc Line: no paper '%s'; using 'plain'", kind.GetText());
    paper.show = finder.find(HdUlrSettingsTokens->paperShow, paper.show);
    if (const std::optional<GfVec3f> color = HdUlrReadColor(finder.find(HdUlrSettingsTokens->paperColor)))
        if (std::isfinite((*color)[0]) && std::isfinite((*color)[1]) && std::isfinite((*color)[2]))
            paper.color = GfVec3f(std::clamp((*color)[0], 0.0f, 1.0f), std::clamp((*color)[1], 0.0f, 1.0f),
                                  std::clamp((*color)[2], 0.0f, 1.0f));
    settings.creaseAngle =
        std::clamp(finder.find(HdUlrSettingsTokens->creaseAngle, settings.creaseAngle), 0.0f, 180.0f);
    // Finer than this is not to be seen, and takes a long time.
    settings.curveTolerance =
        std::max(finder.find(HdUlrSettingsTokens->curveTolerance, settings.curveTolerance), 0.001f);
    const TfToken round = finder.find(HdUlrSettingsTokens->roundMeshes, HdUlrSettingsTokens->svg);
    if (round == HdUlrSettingsTokens->always)
        settings.roundMeshes = ulr::RoundMeshes::kAlways;
    else if (round == HdUlrSettingsTokens->never)
        settings.roundMeshes = ulr::RoundMeshes::kNever;
    else if (round != HdUlrSettingsTokens->svg)
        TF_WARN("usdcc Line: no way '%s' to round meshes; using 'svg'", round.GetText());
    settings.hideOccluded = finder.find(HdUlrSettingsTokens->hideOccluded, settings.hideOccluded);
    settings.depthOfField = finder.find(HdUlrSettingsTokens->depthOfField, settings.depthOfField);
    settings.preview = finder.find(HdUlrSettingsTokens->preview, settings.preview);
    settings.pickSurfaces = finder.find(HdUlrSettingsTokens->pickSurfaces, true);
    const TfToken method = finder.find(HdUlrSettingsTokens->visibility, HdUlrSettingsTokens->rounding);
    if (method == HdUlrSettingsTokens->clip)
        settings.visibility = ulr::Visibility::kClip;
    else if (method != HdUlrSettingsTokens->rounding)
        TF_WARN("usdcc Line: no visibility method '%s'; using 'rounding'", method.GetText());
    settings.motion = ReadMotion(finder, true);
    return settings;
}

ulr::MotionSettings HdUlrReadMotionSampling(HdRenderDelegate const& delegate, HdRenderIndex const& index)
{
    VtDictionary stage;
    HdContainerDataSourceHandle const prim = FindActivePrim(index);
    if (auto const all = prim ? HdContainerDataSource::Cast(prim->Get(HdUlrLineTokens->line)) : nullptr)
        for (TfToken const& key : {HdUlrSettingsTokens->motion, HdUlrSettingsTokens->motionLength,
                                   HdUlrSettingsTokens->motionSubframes})
            if (auto const source = HdSampledDataSource::Cast(all->Get(TfToken(key.GetString().substr(5)))))
                stage[key.GetString()] = source->GetValue(0.0f);
    return ReadMotion(SettingFinder(delegate, stage), false);
}

PXR_NAMESPACE_CLOSE_SCOPE
