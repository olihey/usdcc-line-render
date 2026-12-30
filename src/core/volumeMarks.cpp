#include "core/volumeMarks.h"

#include "core/noise.h"
#include "core/paint.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Pixels at the reference height from one point of a line to the next, and the smallest loop of a contour line.
constexpr float kPoints = 2.5f;
constexpr double kLeastArea = 120.0;
// Pixels of the picture: a thinner mark is not drawn.
constexpr float kThinnest = 0.3f;
constexpr size_t kLeastPoints = 4;
// Where the border of the smoke has a line of its own, contour lines leave it out.
constexpr float kOffRim = 0.16f;
// The most of the room between two contour lines that one of them takes.
constexpr float kOfRoom = 0.55f;
// Of engraved lines: how thin they may get, as a part of the widest one, before they are left out, and how dark it is
// where a second set crosses the first one, which is turned by so many degrees.
constexpr float kLeast = 0.08f, kCrossFrom = 0.62f, kCrossTurn = -58.0f;
// Lines that bend do not get closer to each other than this part of the spacing.
constexpr float kClosest = 0.3f;
// Hatching comes in sets, each in darker places than the one before: how dark, how far it is turned, and by how much
// a single stroke is off from that.
constexpr float kHatchFrom[3] = {0.36f, 0.6f, 0.8f}, kHatchTurn[3] = {0.0f, -52.0f, 38.0f}, kHatchStray = 0.09f;
// How long its strokes are for their spacing, and what is left free between two.
constexpr float kHatchLength = 9.0f, kHatchGap = 0.9f;
// Ribbons are this far apart, as a multiple of the spacing.
constexpr float kRibbonCell = 1.9f;

GfVec2f slopeAt(const Field& field, const GfVec2f& p, float apart)
{
    const GfVec2f x(apart, 0.0f), y(0.0f, apart);
    return GfVec2f(field.sample(p + x) - field.sample(p - x), field.sample(p + y) - field.sample(p - y)) /
           (2.0f * apart);
}

uint32_t idOf(int a, int b, uint32_t key) { return scramble(scramble(uint32_t(a) + key * 0x9e3779b9u) + uint32_t(b)); }

class Maker
{
public:
    Maker(const Form& form, const MarkLook& look) : _form(form), _look(look), _step(std::max(kPoints * look.scale, 1.0f)) {}

    void addContours()
    {
        const Field& height = _form.height;
        const float interval = _look.spacing;
        float low = HUGE_VALF, high = -HUGE_VALF;
        for (size_t i = 0; i < height.values.size(); ++i)
            if (_form.inside.values[i] > 0.0f)
            {
                low = std::min(low, height.values[i]);
                high = std::max(high, height.values[i]);
            }
        if (!(low < high))
            return;
        // Levels are the same numbers in every frame, so a line stays where its smoke stays.
        const int first = int(std::ceil(low / interval)), last = int(std::floor(high / interval));
        std::vector<std::vector<Border>> borders(size_t(std::max(last - first + 1, 0)));
        WorkParallelForN(borders.size(), [&](size_t begin, size_t end) {
            for (size_t k = begin; k < end; ++k)
            {
                const float level = float(first + int(k)) * interval;
                Field shape(height.width, height.height);
                // As steep as the height is, or the border of the smoke would draw the line to itself.
                for (size_t i = 0; i < shape.values.size(); ++i)
                    shape.values[i] = std::min(10.0f * interval * _form.inside.values[i], height.values[i] - level);
                borders[k] = findBorders(shape, 0.0f, kLeastArea * double(_look.scale) * double(_look.scale), _step);
            }
        });
        const GfVec2f light = GfVec2f(kLight[0], kLight[1]).GetNormalized();
        for (size_t k = 0; k < borders.size(); ++k)
            for (const Border& border : borders[k])
            {
                const size_t count = border.size();
                std::vector<float> widths(count);  // below 0 for a pale line
                for (size_t i = 0; i < count; ++i)
                {
                    const GfVec2f& p = border[i];
                    if (_form.inside.sample(p) < kOffRim)
                        continue;
                    const GfVec2f along = border[(i + 4) % count] - border[(i + count - 4 % count) % count];
                    const float facing = GfDot(GfVec2f(along[1], -along[0]).GetNormalized(), light);
                    const float part = _look.hasRelief ? std::abs(facing)
                                                       : 0.12f + 0.88f * smoothly(-0.7f, 0.9f, _look.isOfLight ? facing : -facing);
                    // Where it is steep there is no room for wide ones.
                    const float slope = slopeAt(height, p, 2.0f * std::max(_look.scale, 0.5f)).GetLength();
                    const float width = std::min(_look.width * part, kOfRoom * interval / std::max(slope, 1e-4f));
                    widths[i] = _look.hasRelief && facing > 0.0f ? -width : width;
                }
                _addPieces(border, widths, uint32_t(first + int(k)));
            }
    }

    // Lines whose width is the tone.
    void addEngraving()
    {
        const Field shift = _shift();
        if (_look.pattern == VolumeLook::Pattern::kSpiral)
        {
            // Around the middle of the picture, as on a plate.
            Border line;
            for (double turn = 0.0;;)
            {
                const double r = double(_look.spacing) * (0.25 + turn / (2.0 * M_PI));
                if (r > double(_look.reach) + double(_look.spacing))
                    break;
                const GfVec2f p = _look.middle + GfVec2f(float(r * std::cos(turn)), float(r * std::sin(turn)));
                line.push_back(p + GfVec2f(0.0f, shift.sample(p)));
                turn += double(_step) / std::max(r, double(_step));
            }
            _addLine(line, 0, [&](const GfVec2f& p, size_t) { return _engravedAt(p, false); });
            return;
        }
        const auto add = [&](float degrees, bool isCross) {
            _forLines(degrees, shift, [&](int k, const Border& line, int) {
                _addLine(line, idOf(k, isCross, 1u), [&](const GfVec2f& p, size_t) { return _engravedAt(p, isCross); });
            });
        };
        add(_look.angle, false);
        if (_look.pattern == VolumeLook::Pattern::kCrossed)
            add(_look.angle + kCrossTurn, true);
    }

    // Strokes of one width: where it is darker there are more of them.
    void addHatching()
    {
        const Field shift = _shift();
        const int sets = _look.pattern == VolumeLook::Pattern::kPlain ? 2 : 3;
        for (int set = 0; set < sets; ++set)
        {
            // A plain one goes the same way with all of its sets, each between the lines of the one before.
            const bool isPlain = _look.pattern == VolumeLook::Pattern::kPlain;
            const float degrees = _look.angle + (isPlain ? 0.0f : kHatchTurn[set]);
            const float offset = isPlain ? 0.5f * float(set) : 0.0f;
            const bool isLoose = _look.pattern == VolumeLook::Pattern::kLoose;
            _forLines(
                degrees, shift,
                [&](int k, const Border& line, int begins) {
                    // Which stroke of its line a point is on. They have their places on the paper.
                    const float length = kHatchLength * _look.spacing;
                    const float start = float(unitOf(uint32_t(k), uint32_t(set), 21u)) * length;
                    int now = INT32_MIN;
                    float from = 0.0f;
                    _addLine(line, idOf(k, set, 2u), [&](const GfVec2f& p, size_t i) {
                        const float at = float(begins + int(i)) * _step + start;
                        const int stroke = int(std::floor(at / length));
                        if (stroke != now)
                        {
                            now = stroke;
                            from = kHatchFrom[set] + kHatchStray * float(2.0 * unitOf(uint32_t(stroke), idOf(k, set, 3u), 0u) - 1.0) *
                                                         (isLoose ? 2.0f : 1.0f);
                        }
                        const float in = at - float(stroke) * length;
                        if (in > length - kHatchGap * _look.spacing)
                            return 0.0f;
                        // It gets thinner towards both ends, and where there is less and less to show.
                        const float ends = smoothly(0.0f, 1.6f * _look.spacing, std::min(in, length - kHatchGap * _look.spacing - in));
                        const float shows = smoothly(from - 0.03f, from + 0.05f, _tone(p)) * smoothly(-0.05f, 0.4f, _form.inside.sample(p));
                        return shows < 0.12f ? 0.0f : _look.width * (0.45f + 0.55f * ends) * shows;
                    });
                },
                offset, isLoose ? 0.35f : 0.0f);
        }
    }

    // Dots in rows, as in print, or loose ones, as from a pen. The tone is their size.
    void addDots()
    {
        const auto [along, across] = _axes(_look.angle);
        const auto range = _range(along, across, _look.spacing, 2);
        const bool isLoose = _look.pattern == VolumeLook::Pattern::kLoose;
        for (int row = range[2]; row <= range[3]; ++row)
            for (int column = range[0]; column <= range[1]; ++column)
            {
                GfVec2f in = GfVec2f(float(column), float(row));
                if (row & 1)
                    in[0] += 0.5f;
                if (isLoose)
                    in += GfVec2f(float(unitOf(uint32_t(column), uint32_t(row), 31u)) - 0.5f,
                                  float(unitOf(uint32_t(column), uint32_t(row), 32u)) - 0.5f) * 0.8f;
                const GfVec2f p = _look.anchor + (along * in[0] + across * in[1]) * _look.spacing;
                if (!_isNear(p))
                    continue;
                // So much of the paper is covered: that goes with the square of the size.
                const float part = std::sqrt(_tone(p)) * smoothly(0.0f, 0.4f, _form.inside.sample(p));
                const float width = _look.width * part;
                if (part < 0.2f || width < kThinnest)
                    continue;
                _marks.push_back({{p, p + GfVec2f(0.01f, 0.0f)}, {width, width}, false, idOf(column, row, 4u)});
            }
    }

    // Long strokes that go where the smoke goes, wide in the middle and thin at both ends.
    void addRibbons(const std::function<GfVec2f(const GfVec2f&)>& wayAt)
    {
        const GfVec2f right(1.0f, 0.0f), up(0.0f, 1.0f);
        const float cell = kRibbonCell * _look.spacing;
        const auto range = _range(right, up, cell, 1);
        const int columns = range[1] - range[0] + 1, rows = range[3] - range[2] + 1;
        std::vector<Mark> found(size_t(std::max(columns, 0)) * size_t(std::max(rows, 0)));
        WorkParallelForN(found.size(), [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
            {
                const int column = range[0] + int(i % size_t(columns)), row = range[2] + int(i / size_t(columns));
                const auto random = [&](uint32_t key) { return float(unitOf(uint32_t(column), uint32_t(row), key)); };
                const GfVec2f start =
                    _look.anchor + GfVec2f(float(column) + random(41u), float(row) + random(42u)) * cell;
                if (!_isNear(start) || _form.inside.sample(start) <= 0.0f)
                    continue;
                const float half = 0.5f * ribbonLength(_look.spacing, _look.scale) * (0.55f + 0.45f * random(43u));
                const float step = 2.0f * _step;
                const int steps = std::max(int(half / step), 2);
                Mark& mark = found[i];
                mark.points = {start};
                for (const float side : {-1.0f, 1.0f})
                {
                    GfVec2f here = start, way = wayAt(start) * side;
                    for (int k = 0; k < steps && way != GfVec2f(0.0f); ++k)
                    {
                        // Halfway first, so that it goes around an eddy and not out of it.
                        const GfVec2f middle = _along(wayAt, here + way * (0.5f * step), way);
                        here += middle * step;
                        way = _along(wayAt, here, middle);
                        mark.points.insert(side > 0.0f ? mark.points.end() : mark.points.begin(), here);
                    }
                }
                const size_t count = mark.points.size();
                // One that has not come far is not there yet, or no more.
                const float all = std::min(float(count - 1) / float(2 * steps), 1.0f);
                for (size_t k = 0; k < count; ++k)
                {
                    const GfVec2f& p = mark.points[k];
                    const float t = float(k) / float(std::max(count, size_t(2)) - 1);
                    const float round = std::pow(std::max(4.0f * t * (1.0f - t), 0.0f), 0.7f);
                    const float in = smoothly(-0.1f, 0.6f, _form.inside.sample(p));
                    mark.widths.push_back(_look.width * (0.5f + 0.5f * random(44u)) * round * in * all *
                                          (0.45f + 0.55f * _tone(p)));
                }
                mark.id = idOf(column, row, 5u);
            }
        });
        for (Mark& mark : found)
            if (mark.points.size() >= kLeastPoints)
                _addPieces(mark.points, mark.widths, mark.id, false);
        // In an order that does not go by where they are: else those above would lie over those below.
        std::stable_sort(_marks.begin(), _marks.end(), [](const Mark& a, const Mark& b) { return a.id < b.id; });
    }

    std::vector<Mark> take() { return std::move(_marks); }

private:
    static GfVec2f _along(const std::function<GfVec2f(const GfVec2f&)>& wayAt, const GfVec2f& p, const GfVec2f& before)
    {
        const GfVec2f way = wayAt(p);
        if (way == GfVec2f(0.0f))
            return before;
        return GfDot(way, before) < 0.0f ? -way : way;
    }

    float _tone(const GfVec2f& p) const
    {
        const float dark = std::clamp(_form.dark.sample(p), 0.0f, 1.0f);
        return _look.isOfLight ? 1.0f - dark : dark;
    }

    float _engravedAt(const GfVec2f& p, bool isCross) const
    {
        const float much = _tone(p);
        const float part = isCross ? smoothly(kCrossFrom, 1.0f, much) * 0.8f : std::pow(much, 1.25f);
        return part < kLeast ? 0.0f : _look.width * part * smoothly(-0.12f, 0.4f, _form.inside.sample(p));
    }

    // How far lines move up at a pixel.
    Field _shift() const
    {
        Field shift(_form.height.width, _form.height.height);
        if (_look.bend == 0.0f)
            return shift;
        Field in = _form.inside;
        for (float& value : in.values)
            value = smoothly(-0.8f, 0.8f, value);
        const Field broad = blurWithin(_form.height, in, kBroad * double(_look.scale), 0.0f);
        for (size_t i = 0; i < shift.values.size(); ++i)
            shift.values[i] = _look.bend * in.values[i] * (_form.height.values[i] - broad.values[i]);
        return shift;
    }

    bool _isNear(const GfVec2f& p) const
    {
        return p[0] >= 0.0f && p[1] >= 0.0f && p[0] <= float(_form.inside.width) && p[1] <= float(_form.inside.height);
    }

    static std::pair<GfVec2f, GfVec2f> _axes(float degrees)
    {
        const float angle = degrees * float(M_PI) / 180.0f;
        const GfVec2f along(std::cos(angle), std::sin(angle));
        return {along, GfVec2f(-along[1], along[0])};
    }

    // Which cells along two axes the picture reaches, counted from the anchor: the first and the last of each.
    std::array<int, 4> _range(const GfVec2f& along, const GfVec2f& across, float cell, int more) const
    {
        const float w = float(_form.inside.width), h = float(_form.inside.height);
        float low[2] = {HUGE_VALF, HUGE_VALF}, high[2] = {-HUGE_VALF, -HUGE_VALF};
        for (const GfVec2f& corner : {GfVec2f(0.0f, 0.0f), GfVec2f(w, 0.0f), GfVec2f(0.0f, h), GfVec2f(w, h)})
            for (int i = 0; i < 2; ++i)
            {
                const float x = GfDot(corner - _look.anchor, i == 0 ? along : across) / cell;
                low[i] = std::min(low[i], x);
                high[i] = std::max(high[i], x);
            }
        return {int(std::floor(low[0])) - more, int(std::ceil(high[0])) + more, int(std::floor(low[1])) - more,
                int(std::ceil(high[1])) + more};
    }

    // Parallel lines over all of the picture, each with its number and that of its first point along it. Those are
    // counted from the anchor, so a part of a picture has the points of the whole.
    template <class Do>
    void _forLines(float degrees, const Field& shift, Do&& run, float offset = 0.0f, float stray = 0.0f)
    {
        const std::pair<GfVec2f, GfVec2f> axes = _axes(degrees);
        const GfVec2f &along = axes.first, &across = axes.second;
        const std::array<int, 4> columns = _range(along, across, _step, 1);
        float most = 0.0f;
        for (const float value : shift.values)
            most = std::max(most, std::abs(value));
        const std::array<int, 4> rows = _range(along, across, _look.spacing, 2 + int(std::ceil(most / _look.spacing)));
        std::vector<float> before(size_t(columns[1] - columns[0] + 1), -HUGE_VALF);
        for (int k = rows[2]; k <= rows[3]; ++k)
        {
            const float base = (float(k) + offset + stray * float(2.0 * unitOf(uint32_t(k), 51u, 0u) - 1.0)) * _look.spacing;
            Border line(before.size());
            for (size_t i = 0; i < line.size(); ++i)
            {
                const GfVec2f on = _look.anchor + along * (float(columns[0] + int(i)) * _step);
                // Lines never run through each other.
                before[i] = std::max(base + shift.sample(on + across * base), before[i] + kClosest * _look.spacing);
                line[i] = on + across * before[i];
            }
            run(k, line, columns[0]);
        }
    }

    // The parts of a line where `widthAt` a point says that it has a width.
    template <class WidthAt>
    void _addLine(const Border& line, uint32_t id, WidthAt&& widthAt)
    {
        std::vector<float> widths(line.size());
        for (size_t i = 0; i < line.size(); ++i)
            widths[i] = _isNear(line[i]) ? widthAt(line[i], i) : 0.0f;
        _addPieces(line, widths, id, false);
    }

    // Parts of one color, without those that have no width. The first point follows the last one if it is `closed`.
    void _addPieces(const Border& border, const std::vector<float>& widths, uint32_t id, bool closed = true)
    {
        const size_t count = border.size();
        const auto kind = [&](size_t i) {
            const float width = widths[i % count];
            return std::abs(width) < kThinnest ? 0 : width < 0.0f ? -1 : 1;
        };
        // From where there is another one before it, if that is anywhere.
        size_t first = 0;
        while (closed && first < count && kind(first) == kind(first + count - 1))
            ++first;
        first %= std::max(count, size_t(1));
        Mark mark;
        int now = 0;
        const auto finish = [&]() {
            if (now != 0 && mark.points.size() >= kLeastPoints)
            {
                mark.isPale = now < 0;
                mark.id = id;
                _marks.push_back(mark);
            }
            mark.points.clear();
            mark.widths.clear();
        };
        for (size_t i = first; i < first + count + (closed ? 1 : 0); ++i)
        {
            if (kind(i) != now)
            {
                finish();
                now = kind(i);
            }
            mark.points.push_back(border[i % count]);
            mark.widths.push_back(std::abs(widths[i % count]));
        }
        finish();
    }

    const Form& _form;
    const MarkLook& _look;
    float _step;
    std::vector<Mark> _marks;
};

}  // namespace

Field blurWithin(Field field, const Field& weight, double sigma, float outside)
{
    for (size_t i = 0; i < field.values.size(); ++i)
        field.values[i] *= weight.values[i];
    field = blur(field, sigma);
    const Field all = blur(weight, sigma);
    for (size_t i = 0; i < field.values.size(); ++i)
        field.values[i] = all.values[i] > 1e-5f ? field.values[i] / all.values[i] : outside;
    return field;
}

std::vector<Mark> findMarks(const Form& form, const MarkLook& look,
                            const std::function<GfVec2f(const GfVec2f&)>& wayAt)
{
    Maker maker(form, look);
    if (!(look.spacing > 0.0f) || !(look.width > 0.0f) ||
        std::none_of(form.inside.values.begin(), form.inside.values.end(), [](float x) { return x > 0.0f; }))
        return {};
    switch (look.marks)
    {
    case VolumeLook::Marks::kNone: break;
    case VolumeLook::Marks::kContours: maker.addContours(); break;
    case VolumeLook::Marks::kEngraving: maker.addEngraving(); break;
    case VolumeLook::Marks::kHatching: maker.addHatching(); break;
    case VolumeLook::Marks::kDots: maker.addDots(); break;
    case VolumeLook::Marks::kRibbons: maker.addRibbons(wayAt); break;
    }
    return maker.take();
}

}  // namespace usdcc_npr
