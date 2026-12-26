#include "core/hand.h"

#include "core/boxtree.h"

#include <pxr/base/gf/math.h>
#include <pxr/base/gf/vec2d.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

using namespace pxr;

namespace ulr {

namespace {

constexpr size_t kStrokesPerTask = 64;
// Pixels between a hidden end and the middle of the line in front of it, at most.
constexpr double kInFront = 1.0;
// How much closer to the camera that line is at least, also in pixels.
constexpr double kInFrontDepth = 4.0;
// Pixels that a stroke may be close to its own end without passing it.
constexpr double kOwnEnd = 4.0;
// Pixels between two points of a line by hand, at least and at most.
constexpr double kClosest = 1.0, kFurthest = 16.0;
// A stroke from corner to corner is at least this long, in widths and in pixels: what is shorter would be
// a blot.
constexpr double kShortestWidths = 4.0, kShortest = 8.0;
// The most of a line's length that each of its ends may grow or shrink by. So a short line does not vanish
// in its gaps, and one that comes out from behind something opens them bit by bit.
constexpr double kMostMoved = 0.25;
// How much further some ends go than others, as a part of `extend`.
constexpr double kVaried = 0.6;
// Copies of a line lie this far apart in the noise, and so do seeds: far enough to have nothing in common.
constexpr double kCopyOffset = 37.7, kSeedOffset = 101.3;

// A number from 0 to 2^32 - 1 without any order.
uint32_t scramble(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    return x ^ (x >> 16);
}

// Perlin's gradient noise, about from -1 to 1, with a cell for every unit.
double noise(const GfVec3d& p, uint32_t key)
{
    const GfVec3d base(std::floor(p[0]), std::floor(p[1]), std::floor(p[2])), offset = p - base;
    // Whole numbers that wrap, so far away places are fine too.
    const auto whole = [](double x) { return uint32_t(int64_t(std::fmod(x, 4294967296.0))); };
    const uint32_t cell[3] = {whole(base[0]), whole(base[1]), whole(base[2])};
    double sum = 0.0;
    for (uint32_t corner = 0; corner < 8; ++corner)
    {
        uint32_t hash = key;
        double weight = 1.0;
        GfVec3d from;
        for (uint32_t i = 0; i < 3; ++i)
        {
            const uint32_t side = corner >> i & 1u;
            hash = scramble(hash ^ (cell[i] + side)) + 0x9e3779b9u;
            from[int(i)] = offset[int(i)] - double(side);
            const double t = 1.0 - std::abs(from[int(i)]);
            weight *= t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
        }
        // One of the middles of a cube's edges.
        const uint32_t axis = hash % 3u;
        const double x = from[int((axis + 1) % 3)], y = from[int((axis + 2) % 3)];
        sum += weight * ((hash >> 8 & 1u ? x : -x) + (hash >> 9 & 1u ? y : -y));
    }
    return std::clamp(1.6 * sum, -1.0, 1.0);
}

// From 0 at a tip to 1 where it ends, quickly at first.
double ease(double x)
{
    x = std::clamp(x, 0.0, 1.0);
    return x * (2.0 - x);
}

struct Ends
{
    bool taper[2] = {false, false};
    double trim[2] = {0.0, 0.0};  // pixels, negative beyond the end
    bool mayVary[2] = {false, false};  // whether each copy ends a little elsewhere
};

using Points = std::vector<StrokePoint>;

bool isSameObject(const StrokePoint& a, const StrokePoint& b)
{
    return a.primId == b.primId && a.instanceId == b.instanceId;
}

void measure(Points* points)
{
    double distance = 0.0;
    for (size_t i = 0; i < points->size(); ++i)
    {
        if (i > 0)
            distance += double(((*points)[i].p - (*points)[i - 1].p).GetLength());
        (*points)[i].distance = float(distance);
    }
}

StrokePoint mix(const StrokePoint& a, const StrokePoint& b, double t)
{
    StrokePoint point = a;
    point.p = a.p + (b.p - a.p) * float(t);
    point.depth = a.depth + (b.depth - a.depth) * float(t);
    point.distance = a.distance + (b.distance - a.distance) * float(t);
    point.place = a.place + (b.place - a.place) * t;
    return point;
}

// The part of measured points between two distances.
Points cut(const Points& points, double from, double to)
{
    Points part;
    for (size_t i = 0; i + 1 < points.size(); ++i)
    {
        const double begin = points[i].distance, end = points[i + 1].distance;
        if (end < from || begin > to || (end == begin && (part.empty() || begin >= to)))
            continue;
        if (part.empty())
            part.push_back(from > begin ? mix(points[i], points[i + 1], (from - begin) / (end - begin)) : points[i]);
        if (end >= to)
        {
            if (to > begin)
                part.push_back(mix(points[i], points[i + 1], (to - begin) / (end - begin)));
            break;
        }
        part.push_back(points[i + 1]);
    }
    return part;
}

class Hand
{
public:
    Hand(const StyleTable& styles, double pixel, const Strokes& strokes)
        : _styles(styles), _pixel(pixel), _in(strokes)
    {
        for (const LineStyle& style : styles.styles())
            _byHand.push_back(style.isByHand());
    }

    void run(Strokes* out)
    {
        _findPieces();
        std::vector<Strokes> parts((_in.strokes.size() + kStrokesPerTask - 1) / kStrokesPerTask);
        WorkParallelForN(
            parts.size(),
            [&](size_t begin, size_t end) {
                for (size_t part = begin; part < end; ++part)
                {
                    const size_t last = std::min((part + 1) * kStrokesPerTask, _in.strokes.size());
                    for (size_t i = part * kStrokesPerTask; i < last; ++i)
                        _draw(i, &parts[part]);
                }
            },
            1);
        for (const Strokes& part : parts)
        {
            const size_t offset = out->points.size();
            out->points.insert(out->points.end(), part.points.begin(), part.points.end());
            for (Stroke stroke : part.strokes)
            {
                stroke.begin += offset;
                stroke.end += offset;
                stroke.line = out->strokes.size();
                out->strokes.push_back(stroke);
            }
        }
    }

private:
    struct Piece
    {
        size_t stroke, point;
    };

    // The lines that can pass in front of others. Hidden ones do not.
    void _findPieces()
    {
        std::vector<Box> boxes;
        for (size_t s = 0; s < _in.strokes.size(); ++s)
        {
            const Stroke& stroke = _in.strokes[s];
            if (!_styles.draws(stroke.style) || StyleTable::drawOrder(stroke.style) < kLineTypeCount)
                continue;
            for (size_t p = stroke.begin; p + 1 < stroke.end; ++p)
            {
                const GfVec2f &a = _in.points[p].p, &b = _in.points[p + 1].p;
                _pieces.push_back({s, p});
                boxes.push_back({GfVec3f(std::min(a[0], b[0]), std::min(a[1], b[1]), 0.0f),
                                 GfVec3f(std::max(a[0], b[0]), std::max(a[1], b[1]), 0.0f)});
            }
        }
        _tree.build(boxes);
    }

    // What is around the end of a line.
    struct Around
    {
        // The width of the widest line that passes in front of it, or -1 without any. Without one the line
        // ends where its surface turns away, as a fold does that runs out.
        double inFront = -1.0;
        bool meets = false;  // another line there
    };

    // Whether one point lies clearly in front of another one that is next to it on screen.
    bool _isInFront(const StrokePoint& point, const StrokePoint& end) const
    {
        const double inverse = point.place[3], other = end.place[3];
        if (!(inverse > 0.0) || !(other > 0.0))
            return point.depth < end.depth;
        const double distance = 1.0 / other, margin = kInFrontDepth * _pixel * distance;
        if (isSameObject(point, end))
        {
            const GfVec3d a = GfVec3d(point.place[0], point.place[1], point.place[2]) / inverse;
            const GfVec3d b = GfVec3d(end.place[0], end.place[1], end.place[2]) / other;
            if ((a - b).GetLength() <= margin)
                return false;
        }
        // Without a perspective both distances are 1.
        return inverse == other ? point.depth < end.depth - 1e-5f : 1.0 / inverse < distance - margin;
    }

    Around _lookAround(size_t index, int side) const
    {
        Around around;
        if (_tree.empty())
            return around;
        const Stroke& own = _in.strokes[index];
        const StrokePoint& end = _in.points[side == 0 ? own.begin : own.end - 1];
        const float reach = float(kInFront);
        std::vector<BoxTree::Node> open = {_tree.root()};
        while (!open.empty())
        {
            const BoxTree::Node node = open.back();
            open.pop_back();
            const Box& box = _tree.box(node);
            if (end.p[0] < box.low[0] - reach || end.p[0] > box.high[0] + reach || end.p[1] < box.low[1] - reach ||
                end.p[1] > box.high[1] + reach)
                continue;
            if (!node.isLeaf())
            {
                open.push_back(_tree.first(node));
                open.push_back(_tree.second(node));
                continue;
            }
            for (size_t i = node.begin; i < node.end; ++i)
            {
                const Piece& piece = _pieces[_tree.order()[i]];
                const Stroke& stroke = _in.strokes[piece.stroke];
                const StrokePoint &a = _in.points[piece.point], &b = _in.points[piece.point + 1];
                const GfVec2f along = b.p - a.p;
                const float square = along.GetLengthSq();
                const float t = square > 0.0f ? std::clamp(GfDot(end.p - a.p, along) / square, 0.0f, 1.0f) : 0.0f;
                if ((end.p - a.p - along * t).GetLength() > reach)
                    continue;
                const float at = a.distance + (b.distance - a.distance) * t;
                if (piece.stroke == index)
                {
                    if (std::abs(at - end.distance) < kOwnEnd)
                        continue;
                }
                // One that ends here too does not pass.
                const bool passes = stroke.closed || piece.stroke == index ||
                                    (at - _in.points[stroke.begin].distance >= reach &&
                                     _in.points[stroke.end - 1].distance - at >= reach);
                if (passes && (own.ends[side] == kEndHidden || _isInFront(mix(a, b, t), end)))
                    around.inFront =
                        std::max(around.inFront, double(_styles.styles()[size_t(stroke.style)].width));
                else
                    around.meets = true;
            }
        }
        return around;
    }

    void _draw(size_t index, Strokes* out) const
    {
        const Stroke& stroke = _in.strokes[index];
        const auto first = _in.points.begin() + std::ptrdiff_t(stroke.begin);
        const auto last = _in.points.begin() + std::ptrdiff_t(stroke.end);
        if (!_byHand[size_t(stroke.style)] || !_styles.draws(stroke.style))
            return _add(stroke, Points(first, last), out);

        const LineStyle& style = _styles.styles()[size_t(stroke.style)];
        Points points(first, last);
        measure(&points);
        if (points.back().distance <= 0.0f)
            return _add(stroke, std::move(points), out);

        Ends ends;
        const double cap = style.flatEnds ? 0.0 : 0.5 * style.width;
        for (int side = 0; side < 2 && !stroke.closed; ++side)
        {
            if (stroke.ends[side] == kEndCut)
                continue;
            // An end that is a point can be hidden too: where edges are shorter than the steps in which
            // hiding is looked for, a whole one is hidden or none of it.
            const Around around = _lookAround(index, side);
            if (around.inFront >= 0.0)
            {
                if (style.gap > 0.0f)
                    ends.trim[side] = double(style.gap) * style.width + 0.5 * around.inFront + cap;
            }
            else if (around.meets)
                _setOpen(style, side, &ends);
            else
                ends.taper[side] = true;
        }

        // From corner to corner.
        std::vector<double> corners = _findCorners(style, points, stroke.closed);
        bool isClosed = stroke.closed;
        if (isClosed && !corners.empty())
        {
            // Starts at the first one.
            Points turned = cut(points, corners[0], points.back().distance);
            const Points rest = cut(points, 0.0, corners[0]);
            turned.insert(turned.end(), rest.begin(), rest.end());
            measure(&turned);
            points = std::move(turned);
            const double start = corners[0];
            for (double& corner : corners)
                corner -= start;
            corners.erase(corners.begin());
            _setOpen(style, 0, &ends);
            _setOpen(style, 1, &ends);
            isClosed = false;
        }
        corners.push_back(points.back().distance);
        double from = 0.0;
        for (size_t i = 0; i < corners.size(); ++i)
        {
            Ends own;
            for (int side = 0; side < 2; ++side)
            {
                if (side == 0 ? i > 0 : i + 1 < corners.size())
                {
                    _setOpen(style, side, &own);
                    continue;
                }
                own.taper[side] = ends.taper[side];
                own.trim[side] = ends.trim[side];
                own.mayVary[side] = ends.mayVary[side];
            }
            Points part = corners.size() == 1 ? points : cut(points, from, corners[i]);
            from = corners[i];
            measure(&part);
            for (int copy = 0; copy < std::max(style.copies, 1); ++copy)
                _drawCopy(stroke, style, part, own, isClosed, copy, out);
        }
    }

    // An end at a corner.
    static void _setOpen(const LineStyle& style, int side, Ends* ends)
    {
        ends->taper[side] = true;
        ends->trim[side] = -double(style.extend) * style.width;
        ends->mayVary[side] = style.extend != 0.0f;
    }

    static GfVec2d _placeAt(const Points& points, double distance, bool isClosed)
    {
        const double length = points.back().distance;
        if (isClosed)
            distance -= std::floor(distance / length) * length;
        distance = std::clamp(distance, 0.0, length);
        const auto next = std::upper_bound(points.begin() + 1, points.end() - 1, distance,
                                           [](double d, const StrokePoint& p) { return d < double(p.distance); });
        const StrokePoint &a = *(next - 1), &b = *next;
        const double piece = double(b.distance) - a.distance;
        const double t = piece > 0.0 ? std::clamp((distance - a.distance) / piece, 0.0, 1.0) : 0.0;
        return GfVec2d(a.p) + GfVec2d(b.p - a.p) * t;
    }

    // Pixels over which the direction of a line is taken: its points may zigzag a little.
    static double _reachOf(const LineStyle& style) { return std::clamp(double(style.width), 2.0, 4.0); }

    // The distances where a line turns too sharply to be one stroke.
    static std::vector<double> _findCorners(const LineStyle& style, const Points& points, bool isClosed)
    {
        std::vector<double> corners;
        if (style.breakAngle >= 180.0f)
            return corners;
        const double reach = _reachOf(style), least = GfDegreesToRadians(double(style.breakAngle));
        const double length = points.back().distance;
        const double apart = std::max(kShortestWidths * style.width, kShortest);
        double lastTurn = 0.0;
        for (size_t i = isClosed ? 0 : 1; i + 1 < points.size(); ++i)
        {
            const double at = points[i].distance;
            const GfVec2d here(points[i].p);
            const GfVec2d before = here - _placeAt(points, isClosed ? at - reach : std::max(at - reach, 0.0), isClosed);
            const GfVec2d after = _placeAt(points, at + reach, isClosed) - here;
            if (before == GfVec2d(0.0) || after == GfVec2d(0.0))
                continue;
            const double turn =
                std::abs(std::atan2(before[0] * after[1] - before[1] * after[0], GfDot(before, after)));
            if (turn <= least)
                continue;
            if (!isClosed && (at < apart || length - at < apart))
                continue;
            // Of several close to each other the sharpest.
            if (!corners.empty() && at - corners.back() < apart)
            {
                if (turn > lastTurn)
                    corners.back() = at;
                lastTurn = std::max(lastTurn, turn);
                continue;
            }
            if (isClosed && !corners.empty() && corners[0] + length - at < apart)
                continue;
            corners.push_back(at);
            lastTurn = turn;
        }
        return corners;
    }

    // The noise at a point, for one of several uses.
    double _noiseAt(const LineStyle& style, const StrokePoint& point, int copy, uint32_t use) const
    {
        const double inverse = point.place[3];
        if (!(inverse > 0.0))
            return 0.0;
        // Two cells make one wave.
        const double cell = 0.5 * std::max(double(style.wobbleLength) * style.width, 1.0) * _pixel / inverse;
        // Cells double in size from one level to the next, so a zoom moves smoothly through them.
        const double level = std::log2(std::max(cell, 1e-300)), whole = std::floor(level), rest = level - whole;
        const GfVec3d place = GfVec3d(point.place[0], point.place[1], point.place[2]) / inverse;
        const uint32_t key =
            scramble(scramble(uint32_t(point.primId)) + uint32_t(point.instanceId)) + use * 0x51ed270bu;
        const double offset = kCopyOffset * copy + kSeedOffset * style.seed;
        double sum = 0.0;
        for (int i = 0; i < 2; ++i)
        {
            const double weight = i == 0 ? 1.0 - rest : rest;
            if (weight > 0.0)
                sum += weight * noise(place / std::exp2(whole + i) + GfVec3d(offset + 0.31, 0.47, 0.73),
                                      key + uint32_t(int32_t(whole) + i));
        }
        // As strong between two levels as at one.
        return std::clamp(sum / std::sqrt((1.0 - rest) * (1.0 - rest) + rest * rest), -1.0, 1.0);
    }

    // The noise along a line. Where that goes from one object to the next it would jump: both sides are bent
    // towards each other there.
    std::vector<double> _noiseAlong(const LineStyle& style, const Points& points, bool isClosed, int copy,
                                    uint32_t use) const
    {
        std::vector<double> values;
        for (const StrokePoint& point : points)
            values.push_back(_noiseAt(style, point, copy, use));
        const double reach = 0.5 * std::max(double(style.wobbleLength) * style.width, 1.0);
        const auto bend = [&](size_t begin, size_t end, double from, double by) {
            for (size_t i = begin; i < end; ++i)
                values[i] += by * std::max(1.0 - std::abs(points[i].distance - from) / reach, 0.0);
        };
        for (size_t i = 0; i + 1 < points.size(); ++i)
        {
            if (isSameObject(points[i], points[i + 1]) || points[i].distance != points[i + 1].distance)
                continue;
            const double jump = values[i + 1] - values[i], at = points[i].distance;
            bend(0, i + 1, at, 0.5 * jump);
            bend(i + 1, points.size(), at, -0.5 * jump);
        }
        if (isClosed)
        {
            const double jump = values.front() - values.back();
            const size_t half = points.size() / 2;
            bend(half, points.size(), points.back().distance, 0.5 * jump);
            bend(0, half, 0.0, -0.5 * jump);
            values.back() = values.front();
        }
        return values;
    }

    void _drawCopy(const Stroke& source, const LineStyle& style, const Points& line, const Ends& ends, bool isClosed,
                   int copy, Strokes* out) const
    {
        const double width = style.width, length = line.back().distance;
        if (length <= 0.0)
            return;
        double trim[2] = {ends.trim[0], ends.trim[1]};
        for (int side = 0; side < 2; ++side)
        {
            const StrokePoint& end = side == 0 ? line.front() : line.back();
            if (ends.mayVary[side])
                trim[side] *= 1.0 + kVaried * _noiseAt(style, end, copy, 3);
            trim[side] = std::clamp(trim[side], -kMostMoved * length, kMostMoved * length);
        }
        const double from = std::max(trim[0], 0.0), to = length - std::max(trim[1], 0.0);
        Points points = isClosed ? line : cut(line, from, to);
        if (points.size() < 2)
            return;
        for (int side = 0; side < 2; ++side)
            if (trim[side] < 0.0)
            {
                const double reach = std::min(_reachOf(style), length);
                const double at = side == 0 ? 0.0 : length;
                const GfVec2d end = _placeAt(line, at, false);
                const GfVec2d way = (end - _placeAt(line, side == 0 ? reach : length - reach, false)).GetNormalized();
                StrokePoint beyond = side == 0 ? points.front() : points.back();
                beyond.p = GfVec2f(end + way * -trim[side]);
                points.insert(side == 0 ? points.begin() : points.end(), beyond);
            }
        measure(&points);
        const double drawn = points.back().distance;
        const double taper = std::min(double(style.taper) * width, 0.5 * drawn);
        points = _addPoints(style, points, taper);

        const bool wobbles = style.wobble > 0.0f, presses = style.pressure > 0.0f;
        std::vector<double> x, y, press;
        if (wobbles)
        {
            x = _noiseAlong(style, points, isClosed, copy, 0);
            y = _noiseAlong(style, points, isClosed, copy, 1);
        }
        if (presses)
            press = _noiseAlong(style, points, isClosed, copy, 2);
        std::vector<double> widths(points.size(), width);
        for (size_t i = 0; i < points.size(); ++i)
        {
            const double at = points[i].distance;
            double& w = widths[i];
            if (style.nibContrast > 0.0f)
            {
                const double reach = _reachOf(style);
                const GfVec2d along = _placeAt(points, isClosed ? at + reach : std::min(at + reach, drawn), isClosed) -
                                      _placeAt(points, isClosed ? at - reach : std::max(at - reach, 0.0), isClosed);
                const double angle = std::atan2(along[1], along[0]) - GfDegreesToRadians(double(style.nibAngle));
                const double thin = (1.0 - style.nibContrast) * std::cos(angle);
                w *= std::sqrt(std::sin(angle) * std::sin(angle) + thin * thin);
            }
            if (presses)
                w *= 1.0 + style.pressure * press[i];
            double thinned = 1.0;
            if (taper > 0.0 && !isClosed)
            {
                if (ends.taper[0])
                    thinned = std::min(thinned, ease(at / taper));
                if (ends.taper[1])
                    thinned = std::min(thinned, ease((drawn - at) / taper));
            }
            w *= style.tip + (1.0 - style.tip) * thinned;
        }
        for (size_t i = 0; i < points.size(); ++i)
        {
            points[i].width = float(widths[i]);
            if (wobbles)
                points[i].p += GfVec2f(float(x[i]), float(y[i])) * float(style.wobble * width);
        }
        if (isClosed)
        {
            points.back().p = points.front().p;
            points.back().width = points.front().width;
        }
        measure(&points);
        Stroke stroke = source;
        stroke.closed = isClosed;
        stroke.flatStart = stroke.flatEnd = style.flatEnds && !isClosed;
        _add(stroke, std::move(points), out);
    }

    // Enough points to follow what changes along a line.
    static Points _addPoints(const LineStyle& style, const Points& points, double taper)
    {
        double step = 1e30;
        if (style.wobble > 0.0f || style.pressure > 0.0f)
            step = std::min(step, double(style.wobbleLength) * style.width / 16.0);
        if (taper > 0.0)
            step = std::min(step, taper / 8.0);
        if (style.nibContrast > 0.0f)
            step = std::min(step, _reachOf(style));
        if (step >= 1e30)
            return points;
        step = std::clamp(step, kClosest, kFurthest);
        Points more = {points[0]};
        for (size_t i = 0; i + 1 < points.size(); ++i)
        {
            const int count = std::max(int(std::ceil((points[i + 1].distance - points[i].distance) / step)), 1);
            for (int k = 1; k < count; ++k)
                more.push_back(mix(points[i], points[i + 1], double(k) / count));
            more.push_back(points[i + 1]);
        }
        return more;
    }

    static void _add(Stroke stroke, const Points& points, Strokes* out)
    {
        stroke.begin = out->points.size();
        out->points.insert(out->points.end(), points.begin(), points.end());
        stroke.end = out->points.size();
        out->strokes.push_back(stroke);
    }

    const StyleTable& _styles;
    const double _pixel;
    const Strokes& _in;
    std::vector<char> _byHand;  // for each style
    std::vector<Piece> _pieces;
    BoxTree _tree;
};

}  // namespace

void drawByHand(const StyleTable& styles, double pixel, Strokes* strokes)
{
    if (strokes->strokes.empty() || !styles.hasHand())
        return;
    Strokes out;
    out.points.reserve(2 * strokes->points.size());
    out.strokes.reserve(strokes->strokes.size());
    Hand(styles, pixel, *strokes).run(&out);
    *strokes = std::move(out);
}

}  // namespace ulr
