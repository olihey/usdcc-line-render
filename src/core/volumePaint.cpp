#include "core/volumePaint.h"

#include "core/noise.h"
#include "core/places.h"
#include "core/shapes.h"
#include "core/toneMap.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_set>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Lengths are pixels in a picture as high as StyleSettings::referenceHeight.

// Shapes and holes with a smaller area are not drawn.
constexpr double kLeastArea = 120.0;
// Between two points of a border.
constexpr float kSpacing = 2.5f;
// The brush that fills an area, if its style does not say, and the one along its border as a part of that.
constexpr float kBrush = 16.0f;
constexpr float kEdge = 0.25f;
// By how much two strokes of an area overlap at least, as a part of the brush.
constexpr float kOverlap = 0.1f;
// The thinnest brush that fills an area, in pixels of the picture. Two strokes overlap by a pixel at least, so those of
// a thinner one hardly get any farther than the ones before them, and below 2 pixels not at all.
constexpr float kLeastBrush = 4.0f;
// Pixels of the picture by which paint stays away from the border of the smoke where a lighter tone lies over it: it
// would shine through where that border covers a part of a pixel.
constexpr float kInset = 1.25f;
// Smoke hides what is behind it if this is what it hides of it.
constexpr double kHides = 0.5;
// How fast a shape's number falls at the border of the smoke. Its tones are cut from numbers from 0 to 1 too.
constexpr float kSteep = 4.0f;
// Smoke would go on behind a border if it hid this much there without the surfaces in it.
constexpr float kGoesOn = 0.65f;
// A tone's border lies on that of the smoke, or on that of a surface in it, if that is not farther away than this, in
// pixels of the picture.
constexpr float kAtRim = 1.0f;
// Points of a part of a border that is worth a line.
constexpr size_t kLeastPoints = 6;
// Pixels of the picture between two places where a line is looked at, and how often a change is looked for more
// closely.
constexpr double kLookEvery = 4.0;
constexpr int kBisections = 8;

// How much each of the two frames beside one counts for its tones. Smoke that hides all but a little is seen if both
// have it and not if only the one between them does, so neither a puff nor a hole shows for one frame.
constexpr double kBeside = 0.3;

// Of strokes that smoke carries, as parts of the brush: how wide those in the shadow are, how much less those in the
// light and the hottest ones, and how long they are for their width.
constexpr float kDarkWidth = 1.25f, kLightWidth = 0.75f, kHotWidth = 0.55f, kStrokeLength = 3.4f;
// Brushes of three sizes, and paint of as many tints.
constexpr float kSizes[3] = {0.75f, 1.0f, 1.3f}, kTints[3] = {0.82f, 1.0f, 1.18f};
// In how many steps the light takes on the color of what is hot, the nearer it is to that, and how many colors there
// are from no heat to all of it.
constexpr int kWarmths = 6, kHeats = 24;
// How many steps a stroke goes to each side of its place.
constexpr int kStrokeSteps = 3;
// Pixels by which the picture is blurred whose forms strokes follow.
constexpr double kFormSmooth = 8.0;
// How far a tone goes on for a stroke that had it, and by how much one in five is off.
constexpr float kToneHold = 0.03f, kToneStray = 0.15f;
// A square of the picture has from 2 to 4 places: so many on average. One that has none yet begins with 3, so that a
// picture does not begin with fewer than it comes to when the smoke or the camera moves.
constexpr size_t kLeastInCell = 2, kFirstInCell = 3, kMostInCell = 4;
constexpr float kUsualInCell = 3.5f;
// A stroke begins where smoke hides at least so much of what is behind it, and where so much is clear before the place.
// It goes when either is less than the second number, so none comes and goes at the limit.
constexpr double kHidesForNew = 0.33, kHidesForOld = 0.25, kClearForNew = 0.3, kClearForOld = 0.08;

// The place in the world of a pixel's, and back.
struct Projection
{
    explicit Projection(const Frame& frame)
        : toClip(frame.view * frame.projection), toWorld(toClip.GetInverse()), window(frame.window)
    {
    }
    // At a depth as an image has it.
    GfVec3d worldAt(const GfVec2f& p, double depth) const
    {
        return toWorld.Transform(GfVec3d(2.0 * (double(p[0]) - window.GetMinX()) / window.GetWidth() - 1.0,
                                         2.0 * (double(p[1]) - window.GetMinY()) / window.GetHeight() - 1.0,
                                         2.0 * depth - 1.0));
    }
    // The pixel of a place. False behind the camera.
    bool pixelOf(const GfVec3d& p, GfVec2f* pixel) const
    {
        if (!(w(p) > 0.0))
            return false;
        const GfVec3d clip = toClip.Transform(p);
        *pixel = GfVec2f(float((clip[0] * 0.5 + 0.5) * window.GetWidth() + window.GetMinX()),
                         float((clip[1] * 0.5 + 0.5) * window.GetHeight() + window.GetMinY()));
        return std::isfinite((*pixel)[0]) && std::isfinite((*pixel)[1]) && clip[2] >= -1.0 && clip[2] <= 1.0;
    }
    double w(const GfVec3d& p) const { return p[0] * toClip[0][3] + p[1] * toClip[1][3] + p[2] * toClip[2][3] + toClip[3][3]; }

    GfMatrix4d toClip, toWorld;
    GfRect2i window;
};

// The smoke of one volume in one frame and in those beside it, and how much each of them counts: 1 for all together.
struct Moments
{
    std::vector<std::pair<std::unique_ptr<Smoke>, double>> all;  // that of the frame itself first

    const Smoke& now() const { return *all.front().first; }
    // What Smoke says of each.
    double clearOn(const GfVec3d& from, const GfVec3d& to) const
    {
        double clear = 0.0;
        for (const auto& [smoke, weight] : all)
            clear += weight * smoke->clearOn(from, to);
        return clear;
    }
};

Moments momentsOf(const VolumeInstance& instance, const Frame& frame)
{
    const VolumePlacement& placement = *instance.placement;
    const GfMatrix4d& place = placement.instances[size_t(instance.index)];
    Moments moments;
    moments.all.emplace_back(std::make_unique<Smoke>(*instance.volume, place, frame, placement.look.strength,
                                                     placement.look.hottest),
                             1.0);
    const double strength = moments.now().strength(), hottest = moments.now().hottest();
    if (strength <= 0.0)
        return moments;
    // The others as this one is seen, or the mix would have steps. One that is missing is taken to be like it.
    for (const Volume* const other : {placement.before.get(), placement.after.get()})
        if (other && other != instance.volume && other->isValid())
        {
            moments.all.emplace_back(std::make_unique<Smoke>(*other, place, frame, strength, hottest), kBeside);
            moments.all.front().second -= kBeside;
        }
    return moments;
}

// The strokes, without what is behind any of these. That is drawn as hidden lines are, where they are.
void hideBehind(const std::vector<const Moments*>& smokes, const Projection& projection, const StyleTable& styles,
                Strokes* strokes)
{
    if (smokes.empty() || strokes->strokes.empty())
        return;
    const auto isHidden = [&](const GfVec2f& p, double depth) {
        const GfVec3d from = projection.worldAt(p, 0.0), to = projection.worldAt(p, depth);
        double clear = 1.0;
        for (const Moments* const smoke : smokes)
            clear *= smoke->clearOn(from, to);
        return clear < 1.0 - kHides;
    };
    // Where each stroke goes behind smoke or comes out of it: a number of a point, and the part of the way to the next.
    struct Looked
    {
        bool startsHidden = false;
        std::vector<double> changes;
    };
    std::vector<Looked> looked(strokes->strokes.size());
    WorkParallelForN(looked.size(), [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i)
        {
            const Stroke& stroke = strokes->strokes[i];
            if (StyleTable::isHidden(stroke.style))
                continue;
            const auto hiddenAt = [&](double place) {
                const size_t first = std::min(size_t(place), stroke.end - 2);
                const StrokePoint &a = strokes->points[first], &b = strokes->points[first + 1];
                const double t = place - double(first);
                return isHidden(a.p + (b.p - a.p) * float(t), a.depth + (b.depth - a.depth) * t);
            };
            bool was = looked[i].startsHidden = hiddenAt(double(stroke.begin));
            double before = double(stroke.begin);
            for (size_t p = stroke.begin; p + 1 < stroke.end; ++p)
            {
                const double length = double((strokes->points[p + 1].p - strokes->points[p].p).GetLength());
                const int count = std::max(1, int(std::ceil(length / kLookEvery)));
                for (int k = 1; k <= count; ++k)
                {
                    const double here = double(p) + double(k) / count;
                    if (const bool is = hiddenAt(here); is != was)
                    {
                        double low = before, high = here;
                        for (int step = 0; step < kBisections; ++step)
                        {
                            const double middle = 0.5 * (low + high);
                            (hiddenAt(middle) == was ? low : high) = middle;
                        }
                        looked[i].changes.push_back(0.5 * (low + high));
                        was = is;
                    }
                    before = here;
                }
            }
        }
    });

    Strokes out;
    out.points.reserve(strokes->points.size());
    out.strokes.reserve(strokes->strokes.size());
    // The points of a stroke between two places on it, which are those of another turn of a closed one if `turned`.
    const auto addPoints = [&](double from, double to, float turned) {
        const auto add = [&](StrokePoint point) {
            point.distance += turned;
            // Where two parts of a closed one meet there would be two of them.
            if (out.points.empty() || out.strokes.empty() || out.points.size() == out.strokes.back().begin ||
                out.points.back().p != point.p)
                out.points.push_back(point);
        };
        const auto at = [&](double place, size_t last) {
            const size_t first = std::min(size_t(place), last - 1);
            const double t = place - double(first);
            return t == 0.0 ? strokes->points[first] : mix(strokes->points[first], strokes->points[first + 1], t);
        };
        const size_t last = size_t(std::ceil(to));
        add(at(from, last));
        for (size_t p = size_t(from) + 1; double(p) < to; ++p)
            add(strokes->points[p]);
        add(double(last) == to ? strokes->points[last] : at(to, last));
    };
    for (size_t i = 0; i < looked.size(); ++i)
    {
        const Stroke& stroke = strokes->strokes[i];
        const std::vector<double>& changes = looked[i].changes;
        const int hiddenStyle = StyleTable::isReflection(stroke.style) ? -1 : StyleTable::hiddenOf(stroke.style);
        const auto begin = [&](bool hidden) {
            const int style = hidden ? hiddenStyle : stroke.style;
            if (style < 0 || !styles.draws(style))
                return false;
            Stroke part = stroke;
            part.begin = out.points.size();
            part.style = style;
            out.strokes.push_back(part);
            return true;
        };
        const auto finish = [&](bool hidden) {
            Stroke& part = out.strokes.back();
            part.end = out.points.size();
            if (part.end - part.begin < 2)
            {
                out.points.resize(part.begin);
                out.strokes.pop_back();
                return;
            }
            if (hidden)
                for (size_t p = part.begin; p < part.end; ++p)
                    out.points[p].width = styles.styles()[size_t(part.style)].width;
        };
        if (changes.empty())
        {
            if (looked[i].startsHidden && !begin(true))
                continue;
            if (!looked[i].startsHidden)
            {
                // As it was, whatever its style.
                Stroke same = stroke;
                same.begin = out.points.size();
                out.strokes.push_back(same);
            }
            out.points.insert(out.points.end(), strokes->points.begin() + std::ptrdiff_t(stroke.begin),
                              strokes->points.begin() + std::ptrdiff_t(stroke.end));
            finish(looked[i].startsHidden);
            continue;
        }
        const double first = double(stroke.begin), last = double(stroke.end - 1);
        const float around = strokes->points[stroke.end - 1].distance - strokes->points[stroke.begin].distance;
        bool hidden = looked[i].startsHidden;
        // The first part of a closed stroke is the end of its last one.
        const bool isRound = stroke.closed && changes.size() % 2 == 0;
        for (size_t k = 0; k <= changes.size(); ++k, hidden = !hidden)
        {
            if (k == 0 && isRound)
                continue;
            const double from = k == 0 ? first : changes[k - 1], to = k == changes.size() ? last : changes[k];
            if (!begin(hidden))
                continue;
            Stroke& part = out.strokes.back();
            part.closed = false;
            part.flatStart = k == 0 && stroke.flatStart;
            part.flatEnd = k == changes.size() && stroke.flatEnd;
            part.ends[0] = k == 0 ? stroke.ends[0] : kEndHidden;
            part.ends[1] = k == changes.size() && !isRound ? stroke.ends[1] : kEndHidden;
            addPoints(from, to, 0.0f);
            if (k == changes.size() && isRound)
                addPoints(first, changes[0], around);
            finish(hidden);
        }
    }
    *strokes = std::move(out);
}

// Runs a function for each pixel of a picture: many at once, so it may write to that pixel only.
template <class Do>
void forPixels(const Field& field, Do&& run)
{
    WorkParallelForN(size_t(field.height), [&](size_t begin, size_t end) {
        for (size_t i = begin * size_t(field.width); i < end * size_t(field.width); ++i)
            run(i);
    });
}

// What the tones are cut from: the tone map, blurred a little.
struct Soft
{
    Field alpha, whole, lit, heat, depth;
};

Soft soften(const ToneMap& map, double smooth)
{
    const Field alpha = blur(map.alpha, smooth), whole = blur(map.whole, smooth);
    // With the smoke as the weight, so that nothing gets darker towards the border.
    const auto weighted = [&](Field field, const Field& weight, const Field& blurred) {
        forPixels(field, [&](size_t i) { field.values[i] *= weight.values[i]; });
        field = blur(field, smooth);
        forPixels(field, [&](size_t i) { field.values[i] /= std::max(blurred.values[i], 1e-4f); });
        return field;
    };
    return {alpha, whole, weighted(map.lit, map.whole, whole), weighted(map.heat, map.whole, whole),
            weighted(map.depth, map.alpha, alpha)};
}

// Of the smoke in one frame and in those beside it. False if cancelled.
bool softOf(const Moments& moments, const Frame& frame, const Scene& scene, double smooth,
            const std::function<bool()>& cancelled, Soft* out)
{
    const auto softAt = [&](size_t i, Soft* soft) {
        ToneMap map;
        if (!moments.all[i].first->look(frame, &scene, cancelled, &map))
            return false;
        *soft = soften(map, smooth);
        return true;
    };
    if (moments.all.size() == 1)
        return softAt(0, out);
    *out = Soft();
    for (Field* const field : {&out->alpha, &out->whole, &out->lit, &out->heat, &out->depth})
        *field = Field(frame.width, frame.height);
    for (size_t i = 0; i < moments.all.size(); ++i)
    {
        Soft soft;
        if (!softAt(i, &soft))
            return false;
        // What there is no smoke of has no light and no depth to add.
        const float weight = float(moments.all[i].second);
        forPixels(out->alpha, [&](size_t p) {
            const float seen = weight * soft.alpha.values[p], whole = weight * soft.whole.values[p];
            out->alpha.values[p] += seen;
            out->whole.values[p] += whole;
            out->lit.values[p] += whole * soft.lit.values[p];
            out->heat.values[p] += whole * soft.heat.values[p];
            out->depth.values[p] += seen * soft.depth.values[p];
        });
    }
    forPixels(out->alpha, [&](size_t p) {
        const float seen = std::max(out->alpha.values[p], 1e-4f), whole = std::max(out->whole.values[p], 1e-4f);
        out->lit.values[p] /= whole;
        out->heat.values[p] /= whole;
        out->depth.values[p] /= seen;
    });
    return true;
}

// Shapes as fields that are above 0 inside them. All lie within the first.
struct Shapes
{
    Field smoke;
    std::vector<Field> above, below;  // each of the cuts: what is more lit, and what is less
    std::vector<Field> hot;           // each of the cuts of the heat that something is above: what that is
    Field cold;                       // what is above none of them. Only there if something is hot

    bool isHot(const GfVec2f& p) const { return !hot.empty() && hot.front().sample(p) > 0.0f; }
};

// How many colors what is hot has.
size_t heatsOf(const VolumeLook& look) { return std::min(look.heatColors.size(), look.heatCuts.size()); }

// The color of a heat: that of a cut halfway to the next one, and a mix between two such places.
GfVec3f heatColor(const VolumeLook& look, float heat)
{
    const size_t count = heatsOf(look);
    const auto middle = [&](size_t i) {
        return 0.5f * (look.heatCuts[i] + (i + 1 < count ? look.heatCuts[i + 1] : 1.0f));
    };
    size_t next = 0;
    while (next < count && heat > middle(next))
        ++next;
    if (next == 0 || next == count)
        return next == 0 ? look.heatColors.front() : look.heatColors[count - 1];
    const float from = middle(next - 1), t = (heat - from) / std::max(middle(next) - from, 1e-6f);
    return look.heatColors[next - 1] * (1.0f - t) + look.heatColors[next] * t;
}

Shapes shapesOf(const Soft& soft, const VolumeLook& look, double scale)
{
    const auto within = [&](auto&& tone) {
        Field field(soft.alpha.width, soft.alpha.height);
        forPixels(field, [&](size_t i) {
            field.values[i] = std::min(kSteep * (soft.alpha.values[i] - float(kHides)), float(tone(i)));
        });
        // Before anything is drawn of them, so that no paint is where there is no border.
        return withoutSpecks(std::move(field), kLeastArea * scale * scale);
    };
    Shapes shapes;
    shapes.smoke = within([](size_t) { return 1e9f; });
    const size_t cuts = look.colors.empty() ? 0 : std::min(look.cuts.size(), look.colors.size() - 1);
    for (size_t k = 0; k < cuts; ++k)
    {
        shapes.above.push_back(within([&](size_t i) { return soft.lit.values[i] - look.cuts[k]; }));
        shapes.below.push_back(within([&](size_t i) { return look.cuts[k] - soft.lit.values[i]; }));
    }
    float hottest = 0.0f;
    for (size_t i = 0; i < soft.alpha.values.size(); ++i)
        if (soft.alpha.values[i] > float(kHides))
            hottest = std::max(hottest, soft.heat.values[i]);
    for (size_t k = 0; k < heatsOf(look) && hottest > look.heatCuts[k]; ++k)
        shapes.hot.push_back(within([&](size_t i) { return soft.heat.values[i] - look.heatCuts[k]; }));
    if (!shapes.hot.empty())
        shapes.cold = within([&](size_t i) { return look.heatCuts.front() - soft.heat.values[i]; });
    return shapes;
}

// A place with a stroke, and where the picture has it.
struct Spot
{
    StrokePlace place;
    GfVec2f pixel;
};

// The places of a frame: those it began with that are still seen, but not more than a square of the picture has room
// for, and new ones where one has too few. `brush` is how wide a stroke is in the middle, in pixels.
//
// All goes by the whole picture and not by the image, which may be a part of it: every part has the same places then.
std::vector<Spot> findSpots(const StrokePlaces& began, const Smoke& smoke, const GfMatrix4d& toWorld,
                            const Frame& frame, const Projection& projection, float brush, float strokes, uint32_t key)
{
    const float cell = std::max(brush * std::sqrt(kUsualInCell * kStrokeLength / strokes), 2.0f);
    // The picture and the image, with those around them that reach into them. The squares begin with the picture.
    const float reach = kStrokeLength * brush;
    const GfRect2i image(GfVec2i(0), frame.width, frame.height);
    const GfRect2i all = frame.window.GetUnion(image);
    const GfVec2i corner = frame.window.GetMin();
    const auto squares = [&](float way) { return int(std::ceil((way + reach) / cell)); };
    const int left = squares(float(corner[0] - all.GetMinX())), below = squares(float(corner[1] - all.GetMinY()));
    const int columns = left + squares(float(all.GetMaxX() + 1 - corner[0]));
    const int rows = below + squares(float(all.GetMaxY() + 1 - corner[1]));
    const GfVec2f origin(float(corner[0]) - float(left) * cell, float(corner[1]) - float(below) * cell);

    const GfMatrix4d toObject = toWorld.GetInverse();
    struct Seen
    {
        Spot spot;
        int cell = -1;
        double clear = 0.0;
    };
    std::vector<Seen> old(began.size());
    WorkParallelForN(old.size(), [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i)
        {
            Seen& seen = old[i];
            seen.spot.place = began[i];
            const GfVec3d world = toWorld.Transform(GfVec3d(began[i].at));
            if (!projection.pixelOf(world, &seen.spot.pixel))
                continue;
            const GfVec2f in = (seen.spot.pixel - origin) / cell;
            if (!(in[0] >= 0.0f && in[1] >= 0.0f && in[0] < float(columns) && in[1] < float(rows)))
                continue;
            const GfVec3d front = projection.worldAt(seen.spot.pixel, 0.0);
            const GfVec3d back = projection.worldAt(seen.spot.pixel, 1.0);
            seen.clear = smoke.clearOn(front, world);
            if (smoke.densityAt(world) > 0.0 && seen.clear >= kClearForOld &&
                smoke.clearOn(front, back) <= 1.0 - kHidesForOld)
                seen.cell = int(in[1]) * columns + int(in[0]);
        }
    });
    std::vector<std::vector<size_t>> cells(size_t(columns) * size_t(rows));
    for (size_t i = 0; i < old.size(); ++i)
        if (old[i].cell >= 0)
            cells[size_t(old[i].cell)].push_back(i);
    // Of too many, those that lie deepest go.
    for (std::vector<size_t>& inside : cells)
        if (inside.size() > kMostInCell)
        {
            std::stable_sort(inside.begin(), inside.end(),
                             [&](size_t a, size_t b) { return old[a].clear > old[b].clear; });
            for (size_t k = kMostInCell; k < inside.size(); ++k)
                old[inside[k]].cell = -1;
            inside.resize(kMostInCell);
        }
    std::vector<Spot> spots;
    for (const Seen& seen : old)
        if (seen.cell >= 0)
            spots.push_back(seen.spot);

    std::vector<std::vector<Spot>> added(cells.size());
    WorkParallelForN(cells.size(), [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i)
        {
            const int column = int(i % size_t(columns)), row = int(i / size_t(columns));
            const size_t wanted = cells[i].empty() ? kFirstInCell : kLeastInCell;
            for (size_t k = cells[i].size(); k < wanted; ++k)
            {
                // The same numbers for a square of the picture, wherever the image begins.
                const uint32_t square = scramble(scramble(key + uint32_t(column - left)) + uint32_t(row - below));
                const uint32_t own = scramble(square + uint32_t(k));
                Spot spot;
                const GfVec2f in(float(column + unitOf(own, 1u, 0u)), float(row + unitOf(own, 2u, 0u)));
                spot.pixel = origin + in * cell;
                const GfVec3d front = projection.worldAt(spot.pixel, 0.0), back = projection.worldAt(spot.pixel, 1.0);
                const double hides = 1.0 - smoke.clearOn(front, back);
                const double clear = 1.0 - unitOf(own, 3u, 0u) * std::min(hides, 1.0 - kClearForNew);
                GfVec3d world;
                if (hides < kHidesForNew || !smoke.findClear(front, back, clear, &world))
                    continue;
                spot.place.at = GfVec3f(toObject.Transform(world));
                spot.place.id = std::max(own, 1u);
                added[i].push_back(spot);
            }
        }
    });
    for (const std::vector<Spot>& more : added)
        spots.insert(spots.end(), more.begin(), more.end());
    // In an order that does not change from frame to frame: strokes that lie over each other would jump.
    std::stable_sort(spots.begin(), spots.end(), [](const Spot& a, const Spot& b) { return a.place.id < b.place.id; });
    return spots;
}

// How far places go in a frame, in the space of the volume's object.
std::vector<GfVec3f> stepsOf(const std::vector<Spot>& spots, const Volume& volume, double seconds)
{
    if (!volume.flow.isValid())
        return {};
    const GfMatrix4d toVoxels = volume.toObject.GetInverse();
    const auto flowAt = [&](const GfVec3d& p) { return GfVec3d(volume.flow.at(toVoxels.Transform(p))); };
    std::vector<GfVec3f> steps;
    steps.reserve(spots.size());
    for (const Spot& spot : spots)
    {
        const GfVec3d at(spot.place.at), step = flowAt(at + flowAt(at) * (0.5 * seconds)) * seconds;
        const bool isFinite = std::isfinite(step[0]) && std::isfinite(step[1]) && std::isfinite(step[2]);
        steps.push_back(isFinite ? GfVec3f(step) : GfVec3f(0.0f));
    }
    return steps;
}

// Draws one volume. Its tones are found on a picture that is `margin` larger on all sides than the frame's, so that
// nothing ends with the picture.
class Painter
{
public:
    Painter(const VolumeInstance& instance, const Projection& projection, const Soft& soft, int margin, double scale,
            StyleTable* styles)
        : _instance(instance), _projection(projection), _soft(soft), _margin(margin), _scale(float(scale)),
          _styles(*styles)
    {
        const GfMatrix4d& transform = instance.placement->instances[size_t(instance.index)];
        _toPlace = transform.RemoveScaleShear().GetInverse();
    }

    // Strokes do not end where a tone does, so there is no line between two tones then.
    void addLines(const Shapes& shapes, bool isCarried, Strokes* out)
    {
        const VolumePlacement& placement = *_instance.placement;
        const int base = _styles.add(placement.styles[size_t(placement.instanceStyles[size_t(_instance.index)])]);
        const int crease = base + StyleTable::index(kLineCrease, false);
        const auto isAtRim = [&](const GfVec2f& p) {
            for (const GfVec2f& way : {GfVec2f(1, 0), GfVec2f(0, 1), GfVec2f(-1, 0), GfVec2f(0, -1)})
                if (shapes.smoke.sample(p + way * kAtRim) <= 0.0f)
                    return true;
            return false;
        };
        if (_styles.draws(crease) && !isCarried)
        {
            // What is hot covers the borders of the tones.
            const auto isCovered = [&](const GfVec2f& p) {
                return isAtRim(p) || shapes.isHot(p);
            };
            for (const Field& tone : shapes.above)
                _addBorders(tone, crease, isCovered, kEndPoint, out);
            for (const Field& hot : shapes.hot)
                _addBorders(hot, crease, isAtRim, kEndPoint, out);
        }
        const int outline = base + StyleTable::index(kLineOutline, false);
        // Where a surface ends the smoke that is the surface's outline.
        if (_styles.draws(outline))
            _addBorders(shapes.smoke, outline, [&](const GfVec2f& p) { return _soft.whole.sample(p) > kGoesOn; },
                        kEndHidden, out);
    }

    // `order` is that of the first area, and there are fewer than kAreas.
    static constexpr int kAreas = 128;
    // With strokes over areas of both.
    static constexpr size_t kMostHeats = 16, kMostTones = kAreas / 2 - kMostHeats;

    // A stroke at each place, over areas of the same tones: nothing is open between two strokes. What a place has of
    // its stroke is set.
    void addStrokes(const Shapes& shapes, const LineStyle& paint, int order, std::vector<Spot>* spots, Strokes* out)
    {
        const VolumeLook& look = _instance.placement->look;
        // What is hot goes on where the tones end.
        const size_t tones = std::min(shapes.above.size() + 1, kMostTones);
        const size_t heats = std::min(shapes.hot.size(), kMostHeats), allHeats = heatsOf(look);
        // Those are flat, so that nothing of a brush is seen there that has another place in every frame.
        LineStyle under;
        under.width = paint.width;
        under.opacity = paint.opacity;
        addPaint(shapes, under, order, out);
        order += int(tones + heats);

        // Strokes go along the forms: across the way in which smoke and light change.
        Field form = _soft.alpha;
        forPixels(form, [&](size_t i) { form.values[i] *= 1.0f + 1.5f * _soft.lit.values[i]; });
        form = blur(form, kFormSmooth * double(_scale));
        const float apart = std::max(3.0f * _scale, 1.0f);
        const auto alongAt = [&](const GfVec2f& p) {
            const GfVec2f x(apart, 0.0f), y(0.0f, apart);
            const GfVec2f along(form.sample(p - y) - form.sample(p + y), form.sample(p + x) - form.sample(p - x));
            const float length = along.GetLength();
            return length > 1e-6f ? along / length : GfVec2f(0.0f);
        };
        // They end before a surface in the smoke, and do not go over it.
        Field open;
        for (size_t i = 0; i < _soft.alpha.values.size() && open.values.empty(); ++i)
            if (_isCut(i))
            {
                open = Field(_soft.alpha.width, _soft.alpha.height, 1.0f);
                for (size_t k = i; k < open.values.size(); ++k)
                    open.values[k] = _isCut(k) ? -1.0f : 1.0f;
                open = depthInside(open, 0.0f);
            }
        const auto roomAt = [&](const GfVec2f& p) { return open.values.empty() ? HUGE_VALF : open.sample(p); };

        std::map<std::tuple<size_t, int, int, int>, int> known;  // styles, by tone, tint, width and warmth
        const auto styleOf = [&](size_t tone, int tint, int width, int warmth) {
            const auto [found, isNew] = known.emplace(std::make_tuple(tone, tint, width, warmth), 0);
            if (isNew)
            {
                LineStyle style = paint;
                const bool isHot = tone >= tones;
                const GfVec3f color = isHot ? heatColor(look, float(warmth) / kHeats) : look.colors[tone];
                for (int i = 0; i < 3; ++i)
                    style.color[i] = std::min(color[i] * kTints[tint], 1.0f);
                if (look.style.IsEmpty() || !_styles.says(look.style, &StyleEdits::mixColor))
                    // Some of the next lighter tone is on the brush too, and for the lightest some of what is hot by it.
                    // Only by it: else all the light in a picture would change with a fire that comes into it.
                    style.oil.mixColor =
                        isHot              ? look.heatColors[std::min(tone - tones + 1, allHeats - 1)]
                        : tone + 1 < tones ? look.colors[tone + 1]
                        : allHeats == 0    ? style.color
                                           : style.color + (look.heatColors.front() - style.color) *
                                                               (float(warmth) / kWarmths);
                style.width = float(width);
                found->second = _styles.addArea(style, order + int(tone));
            }
            return found->second;
        };

        const auto toneOf = [&](float lit) {
            size_t tone = 0;
            while (tone + 1 < tones && lit > look.cuts[tone])
                ++tone;
            return tone;
        };
        const GfVec2f margin{float(_margin)};
        for (Spot& spot : *spots)
        {
            StrokePlace& place = spot.place;
            const GfVec2f start = spot.pixel + margin;
            if (!(start[0] >= 0.0f && start[1] >= 0.0f && start[0] < float(form.width) &&
                  start[1] < float(form.height)) ||
                shapes.smoke.sample(start) <= 0.0f)
                continue;
            size_t heat = 0;  // how many of the cuts it is above
            while (heat < heats && shapes.hot[heat].sample(start) > 0.0f)
                ++heat;
            size_t tone = tones + heat - 1;
            if (heat == 0)
            {
                float lit = _soft.lit.sample(start);
                // The shapes of the tones stay, but a painter is not that exact.
                if (unitOf(place.id, 13u, 0u) < 0.2)
                    lit += kToneStray * float(2.0 * unitOf(place.id, 14u, 0u) - 1.0);
                tone = toneOf(lit);
                // One that was there before keeps its tone where that is close.
                if (place.tone >= 0 && size_t(place.tone) < tones && size_t(place.tone) != tone)
                    tone = toneOf(lit + (size_t(place.tone) > tone ? kToneHold : -kToneHold));
            }
            const Field& area = heat > 0 ? shapes.hot[heat - 1] : tone == 0 ? shapes.smoke : shapes.above[tone - 1];
            const float share = tones > 1 ? float(std::min(tone, tones - 1)) / float(tones - 1) : 0.5f;
            const float size = kSizes[std::min(int(unitOf(place.id, 11u, 0u) * 3.0), 2)];
            const float usual = heat > 0 ? 1.0f + (kHotWidth - 1.0f) * float(heat) / float(allHeats)
                                         : kDarkWidth + (kLightWidth - kDarkWidth) * share;
            const int width = int(std::lround(std::min(usual * size * paint.width, 2.0f * roomAt(start))));
            if (width < 1)
                continue;

            // Smoke rises, and so does a stroke. One that was there before goes on as it went, and turns slowly.
            const bool isOld = place.way.GetLength() > 0.5f;
            const GfVec2f rises = isOld ? place.way : GfVec2f(0.0f, 1.0f);
            GfVec2f first = alongAt(start);
            if (GfDot(first, rises) < 0.0f)
                first = -first;
            if (isOld || first == GfVec2f(0.0f))
                first = first + rises;
            first = first.GetNormalized();
            place.way = first;
            place.tone = int32_t(tone);
            // From a little behind the place to a little before it, and no farther than its tone goes.
            const float step = 0.5f * kStrokeLength * usual * size * paint.width / float(kStrokeSteps);
            Border points = {start};
            for (const float side : {1.0f, -1.0f})
            {
                GfVec2f here = start, way = first * side;
                for (int i = 0; i < kStrokeSteps; ++i)
                {
                    if (i > 0)
                    {
                        // A brush does not turn on the spot.
                        GfVec2f along = alongAt(here);
                        if (GfDot(along, way) < 0.0f)
                            along = -along;
                        way = (way * 0.6f + along * 0.4f).GetNormalized();
                    }
                    const GfVec2f next = here + way * step;
                    if (roomAt(next) < 0.5f * float(width))
                        break;
                    here = next;
                    // The first step is always taken: the shortest stroke still has a way.
                    if (i > 0 && area.sample(here) < 0.0f)
                        break;
                    points.insert(side > 0.0f ? points.end() : points.begin(), here);
                }
            }
            if (points.size() < 2)
                continue;
            const int tint = std::min(int(unitOf(place.id, 12u, 0u) * 3.0), 2);
            const float felt = std::clamp(_soft.heat.sample(start), 0.0f, 1.0f);
            int warmth = 0;
            if (heat > 0)
                warmth = allHeats > 1 ? int(std::lround(felt * float(kHeats))) : 0;
            else if (tone + 1 == tones && allHeats > 0)
                warmth = int(std::lround(std::min(felt / std::max(look.heatCuts.front(), 1e-6f), 1.0f) * kWarmths));
            _add(points, false, styleOf(tone, tint, width, warmth), kEndPoint, out);
            out->strokes.back().brush = place.id;
        }
    }

    // Nothing if nothing is painted.
    static std::optional<LineStyle> paintOf(const VolumeLook& look, const StyleTable& styles, float scale)
    {
        if (look.fill == VolumeLook::Fill::kNone || look.colors.empty())
            return std::nullopt;
        LineStyle paint;
        paint.width = kBrush * scale;
        if (look.fill == VolumeLook::Fill::kStrokes)
        {
            // Of paint that shows its brush: strokes of ink would be an area again.
            paint.medium = Medium::kOil;
            paint.oil.runOut = 0.4f;
            paint.oil.bristles = 0.6f;
            paint.oil.mix = 0.3f;
        }
        paint = styles.edited(paint, look.style);
        if (!paint.show || !(paint.width > 0.0f))
            return std::nullopt;
        // Strokes that fill an area leave nothing open between them, so no hand may move them.
        const LineStyle plain;
        paint.dashes.clear();
        paint.taper = plain.taper;
        paint.tip = plain.tip;
        paint.gap = plain.gap;
        paint.extend = plain.extend;
        paint.breakAngle = plain.breakAngle;
        paint.pressure = plain.pressure;
        paint.wobble = plain.wobble;
        paint.nibContrast = plain.nibContrast;
        paint.distanceWeight = plain.distanceWeight;
        paint.shapeWeight = plain.shapeWeight;
        paint.copies = plain.copies;
        paint.flatEnds = plain.flatEnds;
        return paint;
    }

    // Whether a volume has strokes of its own. Watercolor has none: where washes lie over each other they get darker.
    static bool isCarried(const VolumeLook& look, const std::optional<LineStyle>& paint)
    {
        return paint && look.fill == VolumeLook::Fill::kStrokes && paint->medium != Medium::kWatercolor;
    }

    void addPaint(const Shapes& shapes, const LineStyle& paint, int order, Strokes* out)
    {
        const VolumeLook& look = _instance.placement->look;
        const size_t tones = std::min(shapes.above.size() + 1, kMostTones);
        const size_t heats = std::min(shapes.hot.size(), kMostHeats);
        if (paint.medium != Medium::kWatercolor)
        {
            // From the shadow to the light, each over the ones before it.
            const Field depth = depthInside(shapes.smoke, 0.0f);
            for (size_t tone = 0; tone < tones; ++tone)
            {
                Field shape = tone == 0 ? shapes.smoke : shapes.above[tone - 1];
                forPixels(shape, [&](size_t i) {
                    if ((tone + 1 < tones && _soft.lit.values[i] > look.cuts[tone]) ||
                        (heats > 0 && _soft.heat.values[i] > look.heatCuts.front()))
                        shape.values[i] = std::min(shape.values[i], depth.values[i] - kInset);
                });
                _fill(shape, paint, look.colors[tone], order++, out);
            }
            for (size_t heat = 0; heat < heats; ++heat)
            {
                Field shape = shapes.hot[heat];
                if (heat + 1 < heats)
                    forPixels(shape, [&](size_t i) {
                        if (_soft.heat.values[i] > look.heatCuts[heat + 1])
                            shape.values[i] = std::min(shape.values[i], depth.values[i] - kInset);
                    });
                _fill(shape, paint, look.heatColors[heat], order++, out);
            }
            return;
        }
        // Watercolor goes from light to dark: a pale wash over all of the smoke, and one over the other for what is
        // darker. A wash filters the ones below it, so it is paler than its tone. What is hot has washes beside those,
        // or it would be dark. If it has one color only it stays bare paper.
        Field all = shapes.smoke;
        if (heats > 0)
            for (size_t i = 0; i < all.values.size(); ++i)
                all.values[i] = std::min(all.values[i], shapes.cold.values[i]);
        for (size_t tone = tones; tone-- > 0;)
        {
            const bool isFirst = tone + 1 == tones;
            LineStyle wash = paint;
            wash.watercolor.wetInWet = paint.watercolor.wetInWet && !isFirst;
            GfVec3f color = look.colors[tone];
            for (int i = 0; i < 3 && !isFirst; ++i)
                color[i] = std::min(tone == 0 ? color[i] * 2.2f + 0.1f : color[i] * 1.25f + 0.12f, 1.0f);
            Field shape = isFirst ? all : shapes.below[tone];
            if (!isFirst && heats > 0 && heatsOf(look) > 1)
                forPixels(shape, [&](size_t i) { shape.values[i] = std::min(shape.values[i], shapes.cold.values[i]); });
            _fill(shape, wash, color, order++, out);
        }
        for (size_t heat = 0; heat < heats && heatsOf(look) > 1; ++heat)
        {
            Field shape = shapes.hot[heat];
            if (heat + 1 < heats)
                forPixels(shape, [&](size_t i) {
                    shape.values[i] = std::min(shape.values[i], look.heatCuts[heat + 1] - _soft.heat.values[i]);
                });
            _fill(shape, paint, look.heatColors[heat], order++, out);
        }
    }

private:
    // An area of paint from strokes laid side by side, as a painter fills a shape: a thin one inside its border, then
    // wider ones further in, each along the one before it. Only where the shape is thinner than the first does paint
    // get beyond it.
    void _fill(const Field& shape, LineStyle paint, const GfVec3f& color, int order, Strokes* out)
    {
        paint.color = color;
        const float brush = std::max(paint.width, kLeastBrush), edge = std::max(kEdge * brush, 1.0f);
        const float overlap = std::max(kOverlap * brush, 1.0f);
        // Paint takes the width of its brush from the style.
        std::map<float, int> known;
        const auto styleOf = [&](float width) {
            const auto [found, isNew] = known.emplace(width, 0);
            if (isNew)
            {
                paint.width = width;
                found->second = _styles.addArea(paint, order);
            }
            return found->second;
        };
        for (const Border& border : findBorders(shape, 0.0f, _leastArea(), _spacing()))
            _add(_inside(border, 0.5f * edge), true, styleOf(edge), kEndPoint, out);
        const Field depth = blur(depthInside(shape, 0.0f), 0.7);
        const float deepest = depth.values.empty() ? 0.0f : *std::max_element(depth.values.begin(), depth.values.end());
        // The middle of a stroke is well within what the one before it covers, so wherever something is left open
        // there is a place for the next one. The blur has taken up to a pixel from where the shape is deepest.
        struct Layer
        {
            float middle, width;
            std::vector<Border> borders;
        };
        std::vector<Layer> layers;
        for (float covered = edge; covered < deepest + 1.0f;)
        {
            const float middle = covered - std::min(overlap, 0.4f * covered), width = std::min(brush, 2.0f * middle);
            layers.push_back({middle, width, {}});
            covered = middle + 0.5f * width;
        }
        WorkParallelForN(layers.size(), [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                layers[i].borders =
                    findBorders(depth, layers[i].middle, 0.0, std::max(_spacing(), 0.2f * layers[i].width));
        });
        for (const Layer& layer : layers)
            for (const Border& border : layer.borders)
                _add(border, true, styleOf(layer.width), kEndPoint, out);
    }

    // Whether a surface in the smoke, or before it, takes the smoke away at a pixel.
    bool _isCut(size_t i) const { return _soft.whole.values[i] > kGoesOn && _soft.alpha.values[i] <= float(kHides); }

    // A border moved into its shape, which is to the left of it.
    static Border _inside(const Border& border, float way)
    {
        Border out(border.size());
        for (size_t i = 0; i < border.size(); ++i)
        {
            const GfVec2f along = border[(i + 1) % border.size()] - border[(i + border.size() - 1) % border.size()];
            out[i] = border[i] + GfVec2f(-along[1], along[0]).GetNormalized() * way;
        }
        return out;
    }

    // Shapes have no specks any more, so this only keeps out what rounding makes of one that was just large enough.
    double _leastArea() const { return 0.5 * kLeastArea * _scale * _scale; }

    // The borders of a shape without the parts where `isOff` says so. `end` is why a line ends there.
    template <class IsOff>
    void _addBorders(const Field& shape, int style, IsOff&& isOff, StrokeEnd end, Strokes* out)
    {
        for (const Border& border : findBorders(shape, 0.0f, _leastArea(), _spacing()))
        {
            const size_t count = border.size();
            // From a point that is off, if there is one, so that no part is cut in two.
            size_t first = 0;
            while (first < count && !isOff(border[first]))
                ++first;
            if (first == count)
            {
                _add(border, true, style, kEndPoint, out);
                continue;
            }
            Border run;
            for (size_t i = first; i <= first + count; ++i)
            {
                if (!isOff(border[i % count]))
                {
                    run.push_back(border[i % count]);
                    continue;
                }
                if (run.size() >= kLeastPoints)
                    _add(run, false, style, end, out);
                run.clear();
            }
        }
    }

    void _add(const Border& border, bool closed, int style, StrokeEnd end, Strokes* out)
    {
        Stroke stroke{out->points.size(), 0, style, out->strokes.size(), closed, false, false, {end, end}};
        const float width = _styles.styles()[size_t(style)].width;
        float distance = 0.0f;
        for (size_t i = 0; i < border.size() + (closed ? 1 : 0); ++i)
        {
            const GfVec2f& p = border[i % border.size()];
            if (i > 0)
                distance += (p - border[i - 1]).GetLength();
            StrokePoint point;
            point.p = p - GfVec2f(float(_margin));
            point.depth = std::clamp(_soft.depth.sample(p), 0.0f, 1.0f);
            point.width = width;
            point.distance = distance;
            point.primId = _instance.placement->primId;
            point.instanceId = _instance.index;
            point.elementId = -1;
            const GfVec3d world = _projection.worldAt(point.p, point.depth), place = _toPlace.Transform(world);
            point.place = GfVec4d(place[0], place[1], place[2], 1.0) / _projection.w(world);
            out->points.push_back(point);
        }
        stroke.end = out->points.size();
        out->strokes.push_back(stroke);
    }

    float _spacing() const { return std::max(kSpacing * _scale, 1.0f); }

    const VolumeInstance& _instance;
    const Projection& _projection;
    const Soft& _soft;
    int _margin;
    float _scale;
    StyleTable& _styles;
    GfMatrix4d _toPlace;
};

void append(Strokes&& more, Strokes* strokes)
{
    size_t lines = 0;
    for (const Stroke& stroke : strokes->strokes)
        lines = std::max(lines, stroke.line + 1);
    const size_t points = strokes->points.size();
    strokes->points.insert(strokes->points.end(), more.points.begin(), more.points.end());
    for (Stroke stroke : more.strokes)
    {
        stroke.begin += points;
        stroke.end += points;
        stroke.line += lines;
        strokes->strokes.push_back(stroke);
    }
}

}  // namespace

bool addVolumes(Scene& scene, const Frame& frame, const std::function<bool()>& cancelled, StyleTable* styles,
                Strokes* strokes, VolumeStats* stats)
{
    const std::vector<VolumeInstance>& volumes = scene.volumes();
    if (volumes.empty())
        return true;
    const Projection projection(frame);
    std::vector<Moments> smokes;
    smokes.reserve(volumes.size());
    std::vector<size_t> order;  // the farthest first
    std::vector<const Moments*> seen;
    for (size_t i = 0; i < volumes.size(); ++i)
    {
        smokes.push_back(momentsOf(volumes[i], frame));
        const Smoke& now = smokes[i].now();
        stats->strengths.emplace(*volumes[i].id, now.strength());
        if (now.hottest() > 0.0)
            stats->hottest.emplace(*volumes[i].id, now.hottest());
        if (cancelled())
            return false;
        if (now.strength() <= 0.0)
            continue;
        order.push_back(i);
        seen.push_back(&smokes[i]);
    }
    stats->volumes = order.size();
    const auto heightOf = [&](size_t i) { return frame.view.Transform(smokes[i].now().middle())[2]; };
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return heightOf(a) < heightOf(b); });
    const bool hides = frame.settings.hideOccluded;
    if (hides)
        hideBehind(seen, projection, *styles, strokes);

    const double scale = styles->scale();
    // What the places of the strokes come to, once the frame is drawn.
    struct Ended
    {
        PlaceBook::Key key;
        const std::string* file;
        PlaceBook::Opened began;
        StrokePlaces places;
        std::vector<GfVec3f> steps;
    };
    std::vector<Ended> ended;
    for (size_t rank = 0; rank < order.size(); ++rank)
    {
        const VolumeInstance& instance = volumes[order[rank]];
        const Moments& smoke = smokes[order[rank]];
        const VolumeLook& look = instance.placement->look;
        const std::optional<LineStyle> paint = Painter::paintOf(look, *styles, float(scale));
        const bool isCarried = Painter::isCarried(look, paint);
        const double smooth = std::max(double(look.smooth), 0.0) * scale;
        const double reach = isCarried ? kStrokeLength * double(paint->width) + 3.0 * kFormSmooth * scale
                                       : 2.0 * double(kBrush) * scale;
        const int margin = int(std::ceil(reach + 3.0 * smooth)) + 2;
        Frame wider = frame;
        wider.width += 2 * margin;
        wider.height += 2 * margin;
        wider.window.Translate(GfVec2i(margin));
        Soft soft;
        if (!softOf(smoke, wider, scene, smooth, cancelled, &soft))
            return false;
        const Shapes shapes = shapesOf(soft, look, scale);
        if (cancelled())
            return false;
        Painter painter(instance, projection, soft, margin, scale, styles);
        Strokes lines, areas;
        const int first = int(rank) * Painter::kAreas;
        if (isCarried)
        {
            const PlaceBook::Key key(*instance.id, instance.index);
            PlaceBook::Opened began = scene.places().open(key, frame.time, frame.framesPerSecond, look.places);
            const uint32_t random = scramble(uint32_t(std::llround(frame.time.value_or(0.0) * 1000.0)) + 1u);
            std::vector<Spot> spots =
                findSpots(began.places, smoke.now(), instance.placement->instances[size_t(instance.index)], frame,
                          projection, paint->width, std::max(look.strokes, 0.1f), random);
            painter.addStrokes(shapes, *paint, first, &spots, &areas);
            stats->carried += spots.size();
            stats->anew += began.start == PlaceBook::Start::kAnew;
            Ended& end = ended.emplace_back(Ended{key, &look.places, {}, {}, {}});
            size_t old = 0;
            std::unordered_set<uint32_t> before;
            for (const StrokePlace& place : began.places)
                before.insert(place.id);
            for (const Spot& spot : spots)
            {
                end.places.push_back(spot.place);
                old += before.count(spot.place.id);
            }
            stats->fresh += spots.size() - old;
            end.began = std::move(began);
            end.steps = stepsOf(spots, *instance.volume, 1.0 / std::max(frame.framesPerSecond, 1e-3));
        }
        else if (paint)
            painter.addPaint(shapes, *paint, first, &areas);
        painter.addLines(shapes, isCarried, &lines);
        if (hides)
        {
            std::vector<const Moments*> others = seen;
            others.erase(std::find(others.begin(), others.end(), &smoke));
            hideBehind(others, projection, *styles, &lines);
        }
        stats->lines += lines.strokes.size();
        stats->areas += areas.strokes.size();
        append(std::move(areas), strokes);
        append(std::move(lines), strokes);
        if (cancelled())
            return false;
    }
    for (Ended& end : ended)
        scene.places().close(end.key, frame.time, *end.file, frame.writesPlaces, std::move(end.began),
                             std::move(end.places), std::move(end.steps), &stats->problem);
    return true;
}

}  // namespace usdcc_npr
