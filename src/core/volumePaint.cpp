#include "core/volumePaint.h"

#include "core/shapes.h"
#include "core/toneMap.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <utility>

using namespace pxr;

namespace ulr {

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
// From where on smoke is hot.
constexpr float kHot = 0.42f;
// Points of a part of a border that is worth a line.
constexpr size_t kLeastPoints = 6;
// Pixels of the picture between two places where a line is looked at, and how often a change is looked for more
// closely.
constexpr double kLookEvery = 4.0;
constexpr int kBisections = 8;

// How much each of the two frames beside one counts for its tones. Smoke that hides all but a little is seen if both
// have it and not if only the one between them does, so neither a puff nor a hole shows for one frame.
constexpr double kBeside = 0.3;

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
        for (size_t i = 0; i < field.values.size(); ++i)
            field.values[i] *= weight.values[i];
        field = blur(field, smooth);
        for (size_t i = 0; i < field.values.size(); ++i)
            field.values[i] /= std::max(blurred.values[i], 1e-4f);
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
    const size_t count = size_t(frame.width) * size_t(frame.height);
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
        for (size_t p = 0; p < count; ++p)
        {
            const float seen = weight * soft.alpha.values[p], whole = weight * soft.whole.values[p];
            out->alpha.values[p] += seen;
            out->whole.values[p] += whole;
            out->lit.values[p] += whole * soft.lit.values[p];
            out->heat.values[p] += whole * soft.heat.values[p];
            out->depth.values[p] += seen * soft.depth.values[p];
        }
    }
    for (size_t p = 0; p < count; ++p)
    {
        const float seen = std::max(out->alpha.values[p], 1e-4f), whole = std::max(out->whole.values[p], 1e-4f);
        out->lit.values[p] /= whole;
        out->heat.values[p] /= whole;
        out->depth.values[p] /= seen;
    }
    return true;
}

// Shapes as fields that are above 0 inside them. All lie within the first.
struct Shapes
{
    Field smoke;
    std::vector<Field> above, below;  // each of the cuts: what is more lit, and what is less
    Field hot, cold;
    bool hasHot = false;
};

Shapes shapesOf(const Soft& soft, const VolumeLook& look, double scale)
{
    const auto within = [&](auto&& tone) {
        Field field(soft.alpha.width, soft.alpha.height);
        for (size_t i = 0; i < field.values.size(); ++i)
            field.values[i] = std::min(kSteep * (soft.alpha.values[i] - float(kHides)), float(tone(i)));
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
    for (size_t i = 0; i < soft.alpha.values.size() && !shapes.hasHot; ++i)
        shapes.hasHot = soft.alpha.values[i] > float(kHides) && soft.heat.values[i] > kHot;
    if (shapes.hasHot)
    {
        shapes.hot = within([&](size_t i) { return soft.heat.values[i] - kHot; });
        shapes.cold = within([&](size_t i) { return kHot - soft.heat.values[i]; });
    }
    return shapes;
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

    void addLines(const Shapes& shapes, Strokes* out)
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
        if (_styles.draws(crease))
        {
            // What is hot covers the borders of the tones.
            const auto isCovered = [&](const GfVec2f& p) {
                return isAtRim(p) || (shapes.hasHot && shapes.hot.sample(p) > 0.0f);
            };
            for (const Field& tone : shapes.above)
                _addBorders(tone, crease, isCovered, kEndPoint, out);
            if (shapes.hasHot)
                _addBorders(shapes.hot, crease, isAtRim, kEndPoint, out);
        }
        const int outline = base + StyleTable::index(kLineOutline, false);
        // Where a surface ends the smoke that is the surface's outline.
        if (_styles.draws(outline))
            _addBorders(shapes.smoke, outline, [&](const GfVec2f& p) { return _soft.whole.sample(p) > kGoesOn; },
                        kEndHidden, out);
    }

    // `order` is that of the first area, and there are fewer than kAreas.
    static constexpr int kAreas = 64;
    void addPaint(const Shapes& shapes, int order, Strokes* out)
    {
        const VolumeLook& look = _instance.placement->look;
        if (look.fill == VolumeLook::Fill::kNone || look.colors.empty())
            return;
        LineStyle paint;
        paint.width = kBrush * _scale;
        paint = _styles.edited(paint, look.style);
        if (!paint.show || !(paint.width > 0.0f))
            return;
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

        const size_t tones = std::min(shapes.above.size() + 1, size_t(kAreas - 2));
        if (paint.medium != Medium::kWatercolor)
        {
            // From the shadow to the light, each over the ones before it.
            const Field depth = depthInside(shapes.smoke, 0.0f);
            for (size_t tone = 0; tone < tones; ++tone)
            {
                Field shape = tone == 0 ? shapes.smoke : shapes.above[tone - 1];
                for (size_t i = 0; i < shape.values.size(); ++i)
                    if ((tone + 1 < tones && _soft.lit.values[i] > look.cuts[tone]) ||
                        (shapes.hasHot && _soft.heat.values[i] > kHot))
                        shape.values[i] = std::min(shape.values[i], depth.values[i] - kInset);
                _fill(shape, paint, look.colors[tone], order++, out);
            }
            if (shapes.hasHot)
                _fill(shapes.hot, paint, look.hotColor, order, out);
            return;
        }
        // Watercolor goes from light to dark: a pale wash over all of the smoke, and one over the other for what is
        // darker. What is hot stays bare paper. A wash filters the ones below it, so it is paler than its tone.
        Field all = shapes.smoke;
        if (shapes.hasHot)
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
            _fill(isFirst ? all : shapes.below[tone], wash, color, order++, out);
        }
    }

private:
    // An area of paint from strokes laid side by side, as a painter fills a shape: a thin one inside its border, then
    // wider ones further in, each along the one before it. Only where the shape is thinner than the first does paint
    // get beyond it.
    void _fill(const Field& shape, LineStyle paint, const GfVec3f& color, int order, Strokes* out)
    {
        paint.color = color;
        const float brush = paint.width, edge = std::max(kEdge * brush, std::min(brush, 1.0f));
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
        for (float covered = edge; covered < deepest + 1.0f;)
        {
            const float middle = covered - std::min(overlap, 0.4f * covered), width = std::min(brush, 2.0f * middle);
            for (const Border& border : findBorders(depth, middle, 0.0, std::max(_spacing(), 0.2f * width)))
                _add(border, true, styleOf(width), kEndPoint, out);
            covered = middle + 0.5f * width;
        }
    }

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

bool addVolumes(const Scene& scene, const Frame& frame, const std::function<bool()>& cancelled, StyleTable* styles,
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
    for (size_t rank = 0; rank < order.size(); ++rank)
    {
        const VolumeInstance& instance = volumes[order[rank]];
        const VolumeLook& look = instance.placement->look;
        const double smooth = std::max(double(look.smooth), 0.0) * scale;
        const int margin = int(std::ceil(2.0 * double(kBrush) * scale + 3.0 * smooth)) + 2;
        Frame wider = frame;
        wider.width += 2 * margin;
        wider.height += 2 * margin;
        wider.window.Translate(GfVec2i(margin));
        Soft soft;
        if (!softOf(smokes[order[rank]], wider, scene, smooth, cancelled, &soft))
            return false;
        const Shapes shapes = shapesOf(soft, look, scale);
        if (cancelled())
            return false;
        Painter painter(instance, projection, soft, margin, scale, styles);
        Strokes lines, areas;
        painter.addPaint(shapes, int(rank) * Painter::kAreas, &areas);
        painter.addLines(shapes, &lines);
        if (hides)
        {
            std::vector<const Moments*> others = seen;
            others.erase(std::find(others.begin(), others.end(), &smokes[order[rank]]));
            hideBehind(others, projection, *styles, &lines);
        }
        stats->lines += lines.strokes.size();
        stats->areas += areas.strokes.size();
        append(std::move(areas), strokes);
        append(std::move(lines), strokes);
        if (cancelled())
            return false;
    }
    return true;
}

}  // namespace ulr
