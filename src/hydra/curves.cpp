#include "hydra/curves.h"

#include "hydra/instancer.h"
#include "hydra/material.h"
#include "hydra/points.h"
#include "hydra/renderParam.h"

#include "core/locks.h"

#include <pxr/base/gf/half.h>
#include <pxr/base/gf/math.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/work/loops.h>
#include <pxr/imaging/hd/basisCurvesTopology.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/sceneDelegate.h>
#include <pxr/imaging/hd/tokens.h>

#include <algorithm>
#include <cmath>
#include <utility>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

using usdcc_npr::CurveKind;
using usdcc_npr::CurveWrap;

CurveKind KindOf(HdBasisCurvesTopology const& topology)
{
    TfToken const& basis = topology.GetCurveBasis();
    return topology.GetCurveType() != HdTokens->cubic ? CurveKind::kLinear
           : basis == HdTokens->bezier                ? CurveKind::kBezier
           : basis == HdTokens->bspline               ? CurveKind::kBSpline
                                                      : CurveKind::kCatmullRom;
}

CurveWrap WrapOf(HdBasisCurvesTopology const& topology)
{
    TfToken const& wrap = topology.GetCurveWrap();
    return wrap == HdTokens->periodic ? CurveWrap::kClosed
           : wrap == HdTokens->pinned ? CurveWrap::kPinned
                                      : CurveWrap::kOpen;
}

// Of a color that changes along a strand, so many are kept.
constexpr size_t kColorsOfStrand = 6;

// How many numbers a curve of so many points has that go from the start of one piece to the start of the next.
size_t VaryingCount(size_t points, CurveKind kind, CurveWrap wrap)
{
    if (kind == CurveKind::kLinear)
        return points;
    const size_t step = kind == CurveKind::kBezier ? 3 : 1;
    if (wrap == CurveWrap::kClosed)
        return points / step;
    if (wrap == CurveWrap::kPinned && kind != CurveKind::kBezier)
        return points;
    return points < 4 ? 0 : (points - 4) / step + 2;
}

// What a primvar says to each strand, in numbers. One number is in all four places.
struct ValuesOfStrands
{
    std::vector<GfVec4f> values;
    bool isEach = false;   // one for each curve
    bool isAlong = false;  // several along each
    // Of values along curves: where those of each strand start and how many there are, and which one is meant where
    // the points of curves have indices.
    std::vector<std::pair<size_t, size_t>> ranges;
    VtIntArray indices;

    bool hasAny() const { return !values.empty(); }
    // `along`: from 0 where the strand starts to 1.
    GfVec4f at(usdcc_npr::Strands const& strands, size_t strand, double along) const
    {
        if (isEach)
            return _value(size_t(strands.curveOf(strand)));
        if (!isAlong)
            return values[0];
        const size_t first = ranges[strand].first, count = ranges[strand].second;
        const double place = count > 0 ? double(count - 1) * along : 0.0;
        const size_t before = size_t(place);
        const auto one = [&](size_t k) {
            const size_t at = first + std::min(k, count > 0 ? count - 1 : 0);
            return _value(at < indices.size() ? size_t(std::max(indices.cdata()[at], 0)) : at);
        };
        return GfLerp(place - double(before), one(before), one(before + 1));
    }

private:
    GfVec4f const& _value(size_t at) const { return values[std::min(at, values.size() - 1)]; }
};

GfVec4f Wide(GfVec4f const& value) { return value; }
GfVec4f Wide(GfVec3f const& value) { return GfVec4f(value[0], value[1], value[2], 1.0f); }
GfVec4f Wide(GfVec2f const& value) { return GfVec4f(value[0], value[1], 0.0f, 1.0f); }
GfVec4f Wide(float value) { return GfVec4f(value); }
GfVec4f Wide(double value) { return GfVec4f(float(value)); }
GfVec4f Wide(GfHalf value) { return GfVec4f(float(value)); }
GfVec4f Wide(int value) { return GfVec4f(float(value)); }

template <class T>
bool Append(VtValue const& value, std::vector<GfVec4f>* wide)
{
    if (value.IsHolding<T>())
        wide->push_back(Wide(value.UncheckedGet<T>()));
    else if (value.IsHolding<VtArray<T>>())
        for (T const& each : value.UncheckedGet<VtArray<T>>())
            wide->push_back(Wide(each));
    return !wide->empty();
}

// Empty if the curves have none of that name, or something else than numbers.
ValuesOfStrands ReadValues(HdSceneDelegate* sceneDelegate, SdfPath const& id, TfToken const& name,
                           HdBasisCurvesTopology const& topology, usdcc_npr::Strands const& strands)
{
    VtIntArray const& counts = topology.GetCurveVertexCounts();
    const CurveKind kind = KindOf(topology);
    const CurveWrap wrap = WrapOf(topology);
    ValuesOfStrands read;
    for (const HdInterpolation interpolation : {HdInterpolationConstant, HdInterpolationUniform, HdInterpolationVarying,
                                                HdInterpolationVertex})
        for (HdPrimvarDescriptor const& primvar : sceneDelegate->GetPrimvarDescriptors(id, interpolation))
        {
            if (primvar.name != name || read.hasAny())
                continue;
            VtValue const value = sceneDelegate->Get(id, name);
            std::vector<GfVec4f>* const wide = &read.values;
            if (!Append<float>(value, wide) && !Append<GfVec3f>(value, wide) && !Append<GfVec2f>(value, wide) &&
                !Append<GfVec4f>(value, wide) && !Append<double>(value, wide) && !Append<GfHalf>(value, wide) &&
                !Append<int>(value, wide))
                continue;
            // Curves of pairs are more strands than there are counts, and have the first one.
            if (interpolation == HdInterpolationConstant || wide->size() == 1 ||
                (topology.GetCurveWrap() == HdTokens->segmented && kind == CurveKind::kLinear))
                continue;
            read.isEach = interpolation == HdInterpolationUniform;
            read.isAlong = !read.isEach;
            if (read.isEach)
                continue;
            if (interpolation == HdInterpolationVertex)
                read.indices = topology.GetCurveIndices();
            // Where the numbers of each curve start.
            std::vector<size_t> firsts{0};
            for (const int count : counts)
            {
                const size_t size = size_t(std::max(count, 0));
                firsts.push_back(firsts.back() +
                                 (interpolation == HdInterpolationVertex ? size : VaryingCount(size, kind, wrap)));
            }
            for (size_t strand = 0; strand < strands.count(); ++strand)
            {
                const size_t curve = size_t(strands.curveOf(strand));
                const size_t next = strand + 1 < strands.count() ? size_t(strands.curveOf(strand + 1)) : counts.size();
                read.ranges.emplace_back(firsts[curve], firsts[next] - firsts[curve]);
            }
        }
    return read;
}

// The color of each strand, by what `colorOf` makes of its values: null for a source that has none.
template <class ColorOf>
std::shared_ptr<const usdcc_npr::StrandColors> ColorsOf(std::vector<ValuesOfStrands> const& sources,
                                                        usdcc_npr::Strands const& strands, ColorOf const& colorOf)
{
    const auto has = [&](bool ValuesOfStrands::*what) {
        return std::any_of(sources.begin(), sources.end(), [&](ValuesOfStrands const& each) { return each.*what; });
    };
    auto colors = std::make_shared<usdcc_npr::StrandColors>();
    colors->each = has(&ValuesOfStrands::isAlong) ? kColorsOfStrand : 1;
    const size_t count = colors->each > 1 || has(&ValuesOfStrands::isEach) ? strands.count() : 1;
    colors->colors.resize(count * colors->each);
    constexpr size_t kStrandsAtOnce = 256;
    WorkParallelForN(
        count,
        [&](size_t begin, size_t end) {
            std::vector<GfVec4f> values(sources.size()), scratch;
            std::vector<GfVec4f const*> told(sources.size(), nullptr);
            for (size_t strand = begin; strand < end; ++strand)
                for (size_t k = 0; k < colors->each; ++k)
                {
                    const double along = colors->each > 1 ? double(k) / double(colors->each - 1) : 0.0;
                    for (size_t i = 0; i < sources.size(); ++i)
                        if (sources[i].hasAny())
                        {
                            values[i] = sources[i].at(strands, strand, along);
                            told[i] = &values[i];
                        }
                    colors->colors[strand * colors->each + k] = colorOf(told, &scratch);
                }
        },
        kStrandsAtOnce);
    return colors;
}

// A width for each point, from as many as the curves have in whatever way. None if they have none.
std::vector<float> WidthsOf(VtFloatArray const& widths, usdcc_npr::StrandsInput const& input)
{
    const size_t points = input.points.size();
    std::vector<float> each;
    if (widths.empty() || points == 0)
        return each;
    if (widths.size() == points)
        return std::vector<float>(widths.cbegin(), widths.cend());
    each.reserve(points);
    if (widths.size() == input.counts.size() && widths.size() > 1)
    {
        for (size_t curve = 0; curve < input.counts.size(); ++curve)
            each.insert(each.end(), size_t(std::max(input.counts[curve], 0)), widths[curve]);
        each.resize(points, widths[widths.size() - 1]);
        return each;
    }
    size_t varying = 0;
    for (const int count : input.counts)
        varying += VaryingCount(size_t(std::max(count, 0)), input.kind, input.wrap);
    if (widths.size() == varying)
    {
        // Along each curve, the same part of the way along its points as along its numbers.
        size_t first = 0;
        for (const int count : input.counts)
        {
            const size_t size = size_t(std::max(count, 0)), numbers = VaryingCount(size, input.kind, input.wrap);
            for (size_t i = 0; i < size; ++i)
            {
                if (numbers == 0)
                {
                    each.push_back(0.0f);
                    continue;
                }
                const float at = size > 1 ? float(i) / float(size - 1) * float(numbers - 1) : 0.0f;
                const size_t low = std::min(size_t(at), numbers - 1), high = std::min(low + 1, numbers - 1);
                each.push_back(widths[first + low] + (widths[first + high] - widths[first + low]) * (at - float(low)));
            }
            first += numbers;
        }
        each.resize(points, widths[widths.size() - 1]);
        return each;
    }
    // One for all, or something that fits nothing.
    each.assign(points, widths[0]);
    return each;
}

}  // namespace

HdDirtyBits HdUsdccNprCurves::GetInitialDirtyBitsMask() const
{
    return HdChangeTracker::InitRepr | HdChangeTracker::DirtyPrimID | HdChangeTracker::DirtyRenderTag |
           HdChangeTracker::DirtyTransform | HdChangeTracker::DirtyVisibility | HdChangeTracker::DirtyPrimvar |
           HdChangeTracker::DirtyInstancer | HdChangeTracker::DirtyInstanceIndex | HdChangeTracker::DirtyTopology |
           HdChangeTracker::DirtyPoints | HdChangeTracker::DirtyWidths | HdChangeTracker::DirtyMaterialId;
}

void HdUsdccNprCurves::Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits,
                            TfToken const&)
{
    SdfPath const& id = GetId();
    HdRenderIndex& index = sceneDelegate->GetRenderIndex();
    // The scene index reports a change of the styles, and of how strands are drawn, as one of a primvar.
    if (HdChangeTracker::IsPrimvarDirty(*dirtyBits, id, HdUsdccNprLineTokens->lineBinding))
    {
        _styles = HdUsdccNprReadBinding(index, id);
        _placement.look = HdUsdccNprReadStrandLook(index, id);
    }
    _UpdateVisibility(sceneDelegate, dirtyBits);
    _UpdateInstancer(sceneDelegate, dirtyBits);
    HdInstancer::_SyncInstancerAndParents(index, GetInstancerId());

    const bool isTopologyDirty = HdChangeTracker::IsTopologyDirty(*dirtyBits, id);
    if (!_strands || isTopologyDirty || HdChangeTracker::IsPrimvarDirty(*dirtyBits, id, HdTokens->points) ||
        HdChangeTracker::IsPrimvarDirty(*dirtyBits, id, HdTokens->widths))
    {
        _Read(sceneDelegate, _strands && !isTopologyDirty);
        if (isTopologyDirty)
        {
            _placement.guides = nullptr;
            _placement.locks = nullptr;
        }
    }
    using Draw = usdcc_npr::StrandLook::Draw;
    if (_placement.look.draw != Draw::kFlow)
        _placement.guides = nullptr;
    if (_placement.look.draw != Draw::kLocks || _placement.look.lockSize != _lockSize)
        _placement.locks = nullptr;
    const bool hasFound = _placement.guides || _placement.locks;
    if (usdcc_npr::isLongHair(_placement.look.draw) &&
        (!hasFound || HdChangeTracker::IsAnyPrimvarDirty(*dirtyBits, id)))
        _FindLongHair(sceneDelegate);
    _SyncColors(sceneDelegate, renderParam, *dirtyBits);

    const GfMatrix4d transform = sceneDelegate->GetTransform(id);
    _placement.instances.clear();
    _placement.styles.clear();
    _placement.instanceStyles.clear();
    if (IsVisible() && GetInstancerId().IsEmpty())
    {
        _placement.instances.push_back(transform);
        _placement.styles.push_back(_styles);
        _placement.instanceStyles.push_back(0);
    }
    else if (IsVisible())
        if (auto const* const instancer = static_cast<HdUsdccNprInstancer*>(index.GetInstancer(GetInstancerId())))
        {
            HdUsdccNprInstances instances = instancer->ComputeInstances(id);
            for (GfMatrix4d const& instance : instances.transforms)
                _placement.instances.push_back(transform * instance);
            for (usdcc_npr::StyleBinding const& above : instances.styles)
                _placement.styles.push_back(_styles.over(above));
            _placement.instanceStyles = std::move(instances.instanceStyles);
        }
    _placement.primId = GetPrimId();
    _placement.renderTag = GetRenderTag();
    _isSynced = true;
    _Place(renderParam);

    *dirtyBits &= HdChangeTracker::Varying;
}

usdcc_npr::StrandsInput HdUsdccNprCurves::_Input(HdSceneDelegate* sceneDelegate, VtVec3fArray const& points)
{
    SdfPath const& id = GetId();
    const HdBasisCurvesTopology topology = GetBasisCurvesTopology(sceneDelegate);
    VtIntArray const& counts = topology.GetCurveVertexCounts();
    VtIntArray const& indices = topology.GetCurveIndices();

    usdcc_npr::StrandsInput input;
    input.kind = KindOf(topology);
    input.wrap = WrapOf(topology);
    // With indices a curve's points are the ones those name.
    if (indices.empty())
        input.points.assign(points.cbegin(), points.cend());
    else
        for (const int at : indices)
            input.points.push_back(at >= 0 && size_t(at) < points.size() ? points[size_t(at)] : GfVec3f(0.0f));
    if (topology.GetCurveWrap() == HdTokens->segmented && input.kind == CurveKind::kLinear)
    {
        // Every two points are a line of their own.
        size_t first = 0;
        std::vector<GfVec3f> pairs;
        for (const int count : counts)
        {
            const size_t size = size_t(std::max(count, 0));
            for (size_t i = 0; i + 1 < size && first + i + 1 < input.points.size(); i += 2)
            {
                pairs.push_back(input.points[first + i]);
                pairs.push_back(input.points[first + i + 1]);
                input.counts.push_back(2);
            }
            first += size;
        }
        input.points = std::move(pairs);
    }
    else
    {
        input.counts.assign(counts.cbegin(), counts.cend());
        // Widths go by the points as the curves have them.
        if (indices.empty())
            input.widths = WidthsOf(sceneDelegate->Get(id, HdTokens->widths).GetWithDefault<VtFloatArray>(), input);
    }
    if (input.widths.empty())
        if (const VtFloatArray widths = sceneDelegate->Get(id, HdTokens->widths).GetWithDefault<VtFloatArray>();
            !widths.empty())
            input.widths.assign(input.points.size(), widths[0]);
    return input;
}

void HdUsdccNprCurves::_Read(HdSceneDelegate* sceneDelegate, bool sameTopology)
{
    _points = HdUsdccNprReadPoints(sceneDelegate, GetId());
    _strands = std::make_shared<const usdcc_npr::Strands>(_Input(sceneDelegate, _points),
                                                          sameTopology && _strands ? _strands->areas() : nullptr);
}

void HdUsdccNprCurves::_FindLongHair(HdSceneDelegate* sceneDelegate)
{
    bool isMissed = false;
    VtVec3fArray rest = HdUsdccNprReadRest(sceneDelegate->GetRenderIndex(), GetId(), _points, &isMissed);
    if (rest.empty())
        rest = _points;
    if ((_placement.guides || _placement.locks) && rest == _rest)
        return;
    if (isMissed)
        TF_WARN("usdcc NPR: the lines of the hair <%s> do not stay on their strands while it moves: its curves change, and "
                "it has no primvar Pref or rest with its points at rest", GetId().GetText());
    const usdcc_npr::Strands atRest(_Input(sceneDelegate, rest), _strands->areas());
    if (_placement.look.draw == usdcc_npr::StrandLook::Draw::kLocks)
    {
        _lockSize = _placement.look.lockSize;
        _placement.locks = usdcc_npr::findHairLocks(atRest, double(_lockSize));
    }
    else
        _placement.guides = usdcc_npr::findHairGuides(atRest);
    _rest = std::move(rest);
}

void HdUsdccNprCurves::_SyncColors(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits dirtyBits)
{
    SdfPath const& id = GetId();
    // Nothing else of curves needs a material.
    if (!_placement.look.hasStrandColor)
    {
        _placement.material = SdfPath();
        _placement.colors = nullptr;
        _askedColors.reset();
        return;
    }
    HdUsdccNprRenderParam* const param = static_cast<HdUsdccNprRenderParam*>(renderParam);
    param->AskForMaterials();
    if (!_askedColors || (dirtyBits & HdChangeTracker::DirtyMaterialId))
        _placement.material = sceneDelegate->GetMaterialId(id);
    const HdUsdccNprRenderParam::Coordinates asked =
        _placement.material.IsEmpty() ? HdUsdccNprRenderParam::Coordinates() : param->GetCoordinates(_placement.material);
    // Points that move have the colors they had.
    if (_askedColors && *_askedColors == asked && !HdChangeTracker::IsTopologyDirty(dirtyBits, id) &&
        !(dirtyBits & HdChangeTracker::DirtyPrimvar))
        return;
    _askedColors = asked;
    _placement.colors = nullptr;
    _placement.areColorsOfMaterial = false;
    const HdBasisCurvesTopology topology = GetBasisCurvesTopology(sceneDelegate);
    // The program of the material, if the curves have something that it asks for. What they don't have counts as it says.
    if (asked.strands)
    {
        std::vector<ValuesOfStrands> sources;
        for (TfToken const& name : asked.strands->Primvars())
            sources.push_back(ReadValues(sceneDelegate, id, name, topology, *_strands));
        if (std::any_of(sources.begin(), sources.end(), [](ValuesOfStrands const& each) { return each.hasAny(); }) &&
            asked.strands->Load())
        {
            _placement.colors = ColorsOf(sources, *_strands, [&](std::vector<GfVec4f const*> const& values,
                                                                 std::vector<GfVec4f>* scratch) {
                return asked.strands->At(values, scratch);
            });
            _placement.areColorsOfMaterial = true;
            return;
        }
    }
    const ValuesOfStrands shown = ReadValues(sceneDelegate, id, HdTokens->displayColor, topology, *_strands);
    if (shown.hasAny())
        _placement.colors = ColorsOf({shown}, *_strands, [](std::vector<GfVec4f const*> const& values, std::vector<GfVec4f>*) {
            GfVec3f color;
            for (int i = 0; i < 3; ++i)
                color[i] = std::isfinite((*values[0])[i]) ? std::max((*values[0])[i], 0.0f) : 0.0f;
            return color;
        });
}

void HdUsdccNprCurves::_Place(HdRenderParam* renderParam)
{
    usdcc_npr::Scene* const edits = static_cast<HdUsdccNprRenderParam*>(renderParam)->EditScene();
    if (_strands && _strands->count() > 0 && !_placement.instances.empty())
        edits->setStrands(GetId(), _strands, _placement);
    else
        edits->removeStrands(GetId());
}

void HdUsdccNprCurves::UpdateRenderTag(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam)
{
    HdRprim::UpdateRenderTag(sceneDelegate, renderParam);
    // The first Sync() reads it too.
    if (!_isSynced || GetRenderTag() == _placement.renderTag)
        return;
    _placement.renderTag = GetRenderTag();
    _Place(renderParam);
}

void HdUsdccNprCurves::Finalize(HdRenderParam* renderParam)
{
    static_cast<HdUsdccNprRenderParam*>(renderParam)->EditScene()->removeStrands(GetId());
}

PXR_NAMESPACE_CLOSE_SCOPE
