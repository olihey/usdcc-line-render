#include "core/stroke.h"

#include <pxr/base/arch/math.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <tuple>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Segments to one task, unless one group has more.
constexpr size_t kSegmentsPerTask = 4096;
// A pattern that repeats within fewer pixels than this looks like a solid line, and would cut a
// line into a great many dashes.
constexpr double kShortestPeriod = 0.5;

// One end of a segment, at a point.
struct End
{
    int group, style, point;
    int segment, side;
};

bool samePlace(const End& x, const End& y)
{
    return x.group == y.group && x.style == y.style && x.point == y.point;
}

// From an end of a segment into it.
GfVec2f direction(const Segment& segment, int side)
{
    return (segment.p[1 - side] - segment.p[side]).GetNormalized();
}

double angleBetween(const GfVec3d& a, const GfVec3d& b)
{
    return std::atan2(GfCross(a, b).GetLength(), GfDot(a, b));
}

GfVec3d placeOf(const GfVec4d& place)
{
    return GfVec3d(place[0], place[1], place[2]) / place[3];
}

// A little more than a crease's angle is no crease yet, as rounding decides there.
double limitOf(double crease)
{
    return crease + 0.5 * M_PI / 180.0;
}

// Whether a line is at an edge of a surface that has no crease there, and so is its outline.
bool isSoft(const Segment& s, double crease)
{
    return s.normal[0] != GfVec3f(0.0f) && s.normal[1] != GfVec3f(0.0f) &&
           angleBetween(GfVec3d(s.normal[0]), GfVec3d(s.normal[1])) <= limitOf(crease);
}

// Whether a line goes round where it leaves `x` at one side and goes on into `y`.
Round roundAt(const Segment& x, int sideX, const Segment& y, int sideY, double crease)
{
    // How much the surface has to turn, as a part of what the line does. A flat cone does so little.
    constexpr double kLeastBend = 0.15;
    constexpr double kMostTurn = 40.0 * M_PI / 180.0;  // of a line that turns much more than the surface
    constexpr double kMostFlatTurn = 35.0 * M_PI / 180.0;
    constexpr double kStraight = 0.1 * M_PI / 180.0;
    constexpr double kSame = 1e-3;
    const auto isThere = [](const Segment& s, int i) { return s.normal[i] != GfVec3f(0.0f); };
    const auto bend = [&](int i, int k) {
        return isThere(x, i) && isThere(y, k) ? angleBetween(GfVec3d(x.normal[i]), GfVec3d(y.normal[k])) : 0.0;
    };
    // Each face with the one on the same side, which is the more similar one. No face is like none.
    const auto differ = [&](int i, int k) { return isThere(x, i) == isThere(y, k) ? bend(i, k) : M_PI; };
    const bool isCrossed = differ(0, 1) + differ(1, 0) < differ(0, 0) + differ(1, 1);
    const double bends[2] = {bend(0, isCrossed ? 1 : 0), bend(1, isCrossed ? 0 : 1)};
    // The outline of a round surface goes from edge to edge, and may leave out one.
    const bool isOutline = isSoft(x, crease) && isSoft(y, crease);
    const double most = std::max(bends[0], bends[1]);
    if (most > (isOutline ? 2.0 : 1.0) * limitOf(crease))
        return kRoundNot;
    if (isOutline)
        return kRoundOutline;

    if (x.place[0][3] <= 0.0 || y.place[0][3] <= 0.0)
        return kRoundNot;
    const GfVec3d a = placeOf(x.place[1 - sideX]), b = placeOf(x.place[sideX]);
    const GfVec3d c = placeOf(y.place[sideY]), d = placeOf(y.place[1 - sideY]);
    // Named after two objects, they have two places.
    if ((c - b).GetLength() > kSame * ((b - a).GetLength() + (d - c).GetLength()))
        return kRoundNot;
    const double turn = angleBetween(b - a, d - c);
    if (most < kStraight && turn < kStraight)
        return kRoundStraight;
    if (most >= kLeastBend * turn && (turn <= kMostTurn || most >= 0.5 * turn))
        return kRoundEdge;
    return turn <= kMostFlatTurn ? kRoundMaybe : kRoundNot;
}

class Joiner
{
public:
    Joiner(const Segment* segments, size_t count, const StyleTable& styles, double crease, Strokes* out)
        : _segments(segments), _count(count), _styles(styles), _crease(crease), _out(out)
    {
    }

    void run()
    {
        _pairEnds();
        std::vector<char> used(_count, 0);
        // The strokes with two ends first: what is left then are rings.
        for (const bool rings : {false, true})
            for (size_t i = 0; i < _count; ++i)
            {
                if (used[i])
                    continue;
                if (rings)
                    _follow(int(i), 0, &used);
                else if (_next[2 * i] < 0)
                    _follow(int(i), 0, &used);
                else if (_next[2 * i + 1] < 0)
                    _follow(int(i), 1, &used);
            }
    }

private:
    // _next[2 * s + side] becomes the end that goes on from that side of segment s, or -1.
    void _pairEnds()
    {
        _next.assign(2 * _count, -1);
        std::vector<End> ends;
        ends.reserve(2 * _count);
        for (size_t i = 0; i < _count; ++i)
            for (int side = 0; side < 2; ++side)
                if (_segments[i].point[side] >= 0)
                    ends.push_back({_segments[i].group, _segments[i].style, _segments[i].point[side], int(i), side});
        std::sort(ends.begin(), ends.end(), [](const End& x, const End& y) {
            return std::tie(x.group, x.style, x.point, x.segment, x.side) <
                   std::tie(y.group, y.style, y.point, y.segment, y.side);
        });
        for (size_t begin = 0; begin < ends.size();)
        {
            size_t end = begin + 1;
            while (end < ends.size() && samePlace(ends[begin], ends[end]))
                ++end;
            if (end - begin == 2)
                _join(ends[begin], ends[begin + 1]);
            else if (end - begin > 2)
                _pairStraightest(&ends[begin], end - begin);
            begin = end;
        }
    }

    void _pairStraightest(const End* ends, size_t count)
    {
        struct Pair
        {
            float cosine;
            size_t a, b;
        };
        std::vector<Pair> pairs;
        // A fan with a great many edges: every pair of them would take too long, and none of its
        // edges goes on into another one more than into the rest.
        if (count > 64)
            return;
        for (size_t a = 0; a < count; ++a)
            for (size_t b = a + 1; b < count; ++b)
            {
                const float cosine = GfDot(direction(_segments[size_t(ends[a].segment)], ends[a].side),
                                           direction(_segments[size_t(ends[b].segment)], ends[b].side));
                // Not back the way it came.
                if (cosine < 0.0f)
                    pairs.push_back({cosine, a, b});
            }
        std::sort(pairs.begin(), pairs.end(), [](const Pair& x, const Pair& y) {
            return std::tie(x.cosine, x.a, x.b) < std::tie(y.cosine, y.a, y.b);
        });
        std::vector<char> taken(count, 0);
        for (const Pair& pair : pairs)
        {
            if (taken[pair.a] || taken[pair.b])
                continue;
            taken[pair.a] = taken[pair.b] = 1;
            _join(ends[pair.a], ends[pair.b]);
        }
    }

    void _join(const End& x, const End& y)
    {
        _next[size_t(2 * x.segment + x.side)] = 2 * y.segment + y.side;
        _next[size_t(2 * y.segment + y.side)] = 2 * x.segment + x.side;
    }

    // The stroke that starts at one side of a segment.
    void _follow(int first, int side, std::vector<char>* used)
    {
        Stroke stroke;
        stroke.begin = _out->points.size();
        stroke.style = _segments[size_t(first)].style;
        stroke.line = _out->strokes.size();
        stroke.flatStart = stroke.flatEnd = false;
        const float width = _styles.styles()[size_t(stroke.style)].width;
        const auto endOf = [&](int s, int at) {
            const Segment& piece = _segments[size_t(s)];
            return piece.point[at] >= 0 ? kEndPoint : piece.isCut[at] ? kEndCut : kEndHidden;
        };
        stroke.ends[0] = endOf(first, side);
        double distance = 0.0;
        int segment = first, from = side;
        Round roundHere = kRoundNot;
        for (;;)
        {
            const Segment& s = _segments[size_t(segment)];
            (*used)[size_t(segment)] = 1;
            const int to = 1 - from;
            const bool soft = isSoft(s, _crease);
            const auto add = [&](int at) {
                _out->points.push_back(
                    {s.p[at], s.depth[at], width, float(distance), s.primId, s.instanceId, s.elementId, s.place[at],
                     s.turn, soft, kRoundNot, s.mirror});
            };
            add(from);
            _out->points.back().round = roundHere;
            distance += (s.p[to] - s.p[from]).GetLength();
            const int next = _next[size_t(2 * segment + to)];
            const Round round =
                next < 0 ? kRoundNot : roundAt(s, to, _segments[size_t(next / 2)], next % 2, _crease);
            if (next < 0 || (*used)[size_t(next / 2)])
            {
                add(to);
                _out->points.back().round = _out->points[stroke.begin].round = round;
                stroke.closed = next >= 0;
                stroke.ends[1] = endOf(segment, to);
                break;
            }
            segment = next / 2;
            from = next % 2;
            roundHere = round;
        }
        stroke.end = _out->points.size();
        _out->strokes.push_back(stroke);
    }

    const Segment* _segments;
    size_t _count;
    const StyleTable& _styles;
    double _crease;
    Strokes* _out;
    std::vector<int> _next;
};

StrokePoint between(const StrokePoint& a, const StrokePoint& b, double distance)
{
    const float length = b.distance - a.distance;
    const float t = length > 0.0f ? std::clamp(float(distance - a.distance) / length, 0.0f, 1.0f) : 0.0f;
    StrokePoint point = a;
    point.round = kRoundNot;
    point.p = a.p + (b.p - a.p) * t;
    point.depth = a.depth + (b.depth - a.depth) * t;
    point.width = a.width + (b.width - a.width) * t;
    point.part = a.part + (b.part - a.part) * t;
    point.place = a.place + (b.place - a.place) * double(t);
    point.distance = float(distance);
    return point;
}

void cutStroke(const Strokes& in, const Stroke& stroke, const std::vector<double>& lengths, Strokes* out)
{
    const StrokePoint* const points = in.points.data();
    size_t at = stroke.begin;  // the piece that a dash starts on
    const double first = points[stroke.begin].distance, last = points[stroke.end - 1].distance;
    for (const Dash& found : findDashes(lengths, first, last))
    {
        Stroke dash;
        dash.begin = out->points.size();
        dash.style = stroke.style;
        dash.line = stroke.line;
        dash.color = stroke.color;
        dash.mixColor = stroke.mixColor;
        dash.isFilling = stroke.isFilling;
        dash.closed = false;
        const bool isDot = found.begin == found.end;
        dash.flatStart = found.flatStart || (stroke.flatStart && !isDot && found.begin <= first);
        dash.flatEnd = found.flatEnd || (stroke.flatEnd && !isDot && found.end >= last);
        while (at + 2 < stroke.end && points[at + 1].distance <= found.begin)
            ++at;
        out->points.push_back(between(points[at], points[at + 1], found.begin));
        while (at + 2 < stroke.end && points[at + 1].distance < found.end)
            out->points.push_back(points[++at]);
        out->points.push_back(between(points[at], points[at + 1], found.end));
        dash.end = out->points.size();
        out->strokes.push_back(dash);
    }
}

void append(const Strokes& part, Strokes* all)
{
    const size_t offset = all->points.size();
    all->points.insert(all->points.end(), part.points.begin(), part.points.end());
    for (Stroke stroke : part.strokes)
    {
        stroke.begin += offset;
        stroke.end += offset;
        stroke.line = all->strokes.size();
        all->strokes.push_back(stroke);
    }
}

}  // namespace

StrokePoint mix(const StrokePoint& a, const StrokePoint& b, double t)
{
    StrokePoint point = a;
    point.round = kRoundNot;
    point.p = a.p + (b.p - a.p) * float(t);
    point.depth = a.depth + (b.depth - a.depth) * float(t);
    point.width = a.width + (b.width - a.width) * float(t);
    point.part = a.part + (b.part - a.part) * float(t);
    point.distance = a.distance + (b.distance - a.distance) * float(t);
    point.place = a.place + (b.place - a.place) * t;
    return point;
}

void addUnderlines(const StyleTable& styles, Strokes* strokes)
{
    size_t lines = 0;
    for (const Stroke& stroke : strokes->strokes)
        lines = std::max(lines, stroke.line + 1);
    for (size_t i = 0, count = strokes->strokes.size(); i < count; ++i)
    {
        Stroke stroke = strokes->strokes[i];
        if (!StyleTable::isVisible(stroke.style))
            continue;
        const int style = StyleTable::underOf(stroke.style);
        if (!styles.draws(style))
            continue;
        const size_t begin = strokes->points.size();
        for (size_t p = stroke.begin; p < stroke.end; ++p)
        {
            StrokePoint point = strokes->points[p];
            point.width = styles.styles()[size_t(style)].width * point.part;
            strokes->points.push_back(point);
        }
        stroke.begin = begin;
        stroke.end = strokes->points.size();
        stroke.style = style;
        stroke.line += lines;
        strokes->strokes.push_back(stroke);
    }
}

std::vector<double> dashPattern(const LineStyle& style)
{
    std::vector<double> lengths;
    double period = 0.0, gaps = 0.0;
    // As in SVG, an odd number of lengths is repeated to make it even.
    const size_t count = style.dashes.size() * (style.dashes.size() % 2 + 1);
    for (size_t i = 0; i < count; ++i)
    {
        const double length = double(style.dashes[i % style.dashes.size()]) * style.width;
        if (!(length >= 0.0) || !std::isfinite(length))
            return {};
        lengths.push_back(length);
        period += length;
        gaps += i % 2 ? length : 0.0;
    }
    if (gaps <= 0.0 || period < kShortestPeriod)
        return {};
    return lengths;
}

std::vector<Dash> findDashes(const std::vector<double>& pattern, double first, double last)
{
    std::vector<Dash> dashes;
    const double period = std::accumulate(pattern.begin(), pattern.end(), 0.0);
    double start = std::floor(first / period) * period;
    for (size_t i = 0;; i = (i + 1) % pattern.size())
    {
        const double end = std::min(start + pattern[i], last);
        // The rest of what the stroke starts in.
        if (end > first || start >= first)
            start = std::max(start, first);
        if (i % 2 == 0 && start >= first)
        {
            // A dash without a length is a round dot. The ends of the line itself stay as they are, also
            // where a ring closes.
            const bool isDot = pattern[i] == 0.0;
            dashes.push_back({start, end, !isDot && start > first, !isDot && end < last});
        }
        if (end >= last)
            return dashes;
        start = end;
    }
}

void joinSegments(const std::vector<Segment>& segments, const StyleTable& styles, Strokes* strokes,
                  double creaseAngle)
{
    strokes->points.clear();
    strokes->strokes.clear();
    // Whole groups to a task: nothing joins two of them.
    std::vector<size_t> starts;
    for (size_t i = 0; i < segments.size(); ++i)
        if (starts.empty() ||
            (i - starts.back() >= kSegmentsPerTask && segments[i].group != segments[i - 1].group))
            starts.push_back(i);
    std::vector<Strokes> parts(starts.size());
    WorkParallelForN(
        starts.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
            {
                const size_t last = i + 1 < starts.size() ? starts[i + 1] : segments.size();
                Joiner(segments.data() + starts[i], last - starts[i], styles,
                       creaseAngle * M_PI / 180.0, &parts[i])
                    .run();
            }
        },
        1);
    strokes->points.reserve(2 * segments.size());
    for (const Strokes& part : parts)
        append(part, strokes);
}

void cutDashes(const StyleTable& styles, Strokes* strokes)
{
    std::vector<std::vector<double>> patterns;
    bool any = false;
    for (const LineStyle& style : styles.styles())
    {
        patterns.push_back(dashPattern(style));
        any = any || !patterns.back().empty();
    }
    if (!any)
        return;
    Strokes out;
    out.points.reserve(2 * strokes->points.size());
    for (const Stroke& stroke : strokes->strokes)
    {
        const std::vector<double>& lengths = patterns[size_t(stroke.style)];
        if (!lengths.empty())
        {
            cutStroke(*strokes, stroke, lengths, &out);
            continue;
        }
        Stroke copy = stroke;
        copy.begin = out.points.size();
        out.points.insert(out.points.end(), strokes->points.begin() + std::ptrdiff_t(stroke.begin),
                          strokes->points.begin() + std::ptrdiff_t(stroke.end));
        copy.end = out.points.size();
        out.strokes.push_back(copy);
    }
    *strokes = std::move(out);
}

}  // namespace usdcc_npr
