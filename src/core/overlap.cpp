#include "core/overlap.h"

#include "core/boxtree.h"

#include <pxr/base/gf/vec2d.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

constexpr size_t kStrokesPerTask = 64;
// A stroke is only cut for a part that is this many tolerances long. Lines that cross at a narrow
// angle are close to each other for a shorter while.
constexpr double kShortestPart = 20.0;
// The direction of a stroke at its end is that of its last so many tolerances: the ends that meet are
// not exactly at one place, and a short last piece may point anywhere.
constexpr double kDirectionLength = 10.0;
// With more ends than this at one place, none goes on into another one more than into the rest.
constexpr size_t kMostEnds = 64;

// A place on a stroke is the number of its piece, and how far along that piece it is, from 0 to 1.
struct Part
{
    double begin, end;
};

// Where a piece of one stroke is close to a piece of another one.
struct Contact
{
    Part part;
    int other;  // the rank of the other stroke
    Part otherPart;  // begins at the place next to part.begin, so it may run backwards
};

struct Look
{
    int layer = -1;  // of the drawing, or -1 for one that leaves no mark
    int rank = 0;    // hidden lines have the lowest, then those in mirrors, then those behind clear surfaces
    float width = 0.0f, opacity = 1.0f;
    int pattern = 0;  // the same for the same dashes, and 0 without any
    int hand = 0;     // the same for lines drawn by the same hand, and 0 for plain ones
};

std::vector<Look> findLooks(const StyleTable& styles)
{
    std::vector<Look> looks(styles.styles().size());
    std::map<std::vector<double>, int> patterns = {{{}, 0}};
    std::vector<LineStyle> hands = {LineStyle()};
    const std::vector<StyleLayer> layers = styles.layers();
    for (size_t layer = 0; layer < layers.size(); ++layer)
        for (const int style : layers[layer].styles)
        {
            const LineStyle& line = styles.styles()[size_t(style)];
            Look& look = looks[size_t(style)];
            look.layer = int(layer);
            look.rank = StyleTable::isHidden(style)       ? 0
                        : StyleTable::isReflection(style) ? 1
                        : StyleTable::isThrough(style)    ? 2
                                                          : 3;
            look.width = line.width;
            look.opacity = layers[layer].opacity;
            const auto hand = std::find_if(hands.begin(), hands.end(),
                                           [&](const LineStyle& other) { return line.hasHandOf(other); });
            look.hand = int(hand - hands.begin());
            if (hand == hands.end())
                hands.push_back(line);
            look.pattern = patterns.emplace(dashPattern(line), int(patterns.size())).first->second;
        }
    return looks;
}

// Whether nothing shows of a line `below` that lies on the line `above`.
bool covers(const Look& above, const Look& below)
{
    if (above.layer < below.layer || (above.layer > below.layer && above.opacity < 1.0f))
        return false;
    if (above.rank < below.rank)
        return false;
    if (above.pattern != 0 && (above.pattern != below.pattern || above.width != below.width))
        return false;
    // One drawn by hand does not keep to its place, so only another one of its kind can do without it.
    if (above.hand != 0 && above.hand != below.hand)
        return false;
    return above.width >= below.width;
}

// The part of the line from a to b, from 0 to 1, that is within a distance of the line from c to d.
// It is one part, as a line and what is close to it are convex.
bool findClose(const GfVec2d& a, const GfVec2d& b, const GfVec2d& c, const GfVec2d& d, double distance, Part* close)
{
    const GfVec2d along = b - a;
    const double square = along.GetLengthSq();
    double begin = 2.0, end = -1.0;
    const auto add = [&](double from, double to) {
        from = std::max(from, 0.0);
        to = std::min(to, 1.0);
        if (from <= to)
        {
            begin = std::min(begin, from);
            end = std::max(end, to);
        }
    };
    // Around the ends of the other line.
    for (const GfVec2d& center : {c, d})
    {
        const GfVec2d offset = a - center;
        const double rest = offset.GetLengthSq() - distance * distance;
        if (square == 0.0)
        {
            if (rest <= 0.0)
                add(0.0, 1.0);
            continue;
        }
        const double half = GfDot(offset, along) / square;
        const double root = half * half - rest / square;
        if (root >= 0.0)
            add(-half - std::sqrt(root), -half + std::sqrt(root));
    }
    // Beside it.
    const double length = (d - c).GetLength();
    if (length > 0.0)
    {
        const GfVec2d axis = (d - c) / length, side(-axis[1], axis[0]);
        double from = 0.0, to = 1.0;
        const auto limit = [&](const GfVec2d& direction, double low, double high) {
            const double start = GfDot(a - c, direction), slope = GfDot(along, direction);
            if (slope == 0.0)
            {
                if (start < low || start > high)
                    to = -1.0;
                return;
            }
            const double x = (low - start) / slope, y = (high - start) / slope;
            from = std::max(from, std::min(x, y));
            to = std::min(to, std::max(x, y));
        };
        limit(axis, 0.0, length);
        limit(side, -distance, distance);
        add(from, to);
    }
    *close = {begin, end};
    return begin <= end;
}

// How far along the line from c to d the place next to p is, from 0 to 1.
double project(const GfVec2d& p, const GfVec2d& c, const GfVec2d& d)
{
    const double square = (d - c).GetLengthSq();
    return square > 0.0 ? std::clamp(GfDot(p - c, d - c) / square, 0.0, 1.0) : 0.0;
}

class Remover
{
public:
    Remover(const StyleTable& styles, double tolerance, const Strokes& strokes)
        : _looks(findLooks(styles)), _tolerance(tolerance), _in(strokes)
    {
    }

    void run(Strokes* out)
    {
        _rank();
        _findPieces();
        std::vector<std::vector<Contact>> contacts((_order.size() + kStrokesPerTask - 1) / kStrokesPerTask);
        std::vector<size_t> starts(_order.size() + 1, 0);
        WorkParallelForN(
            contacts.size(),
            [&](size_t begin, size_t end) {
                for (size_t task = begin; task < end; ++task)
                {
                    const size_t last = std::min((task + 1) * kStrokesPerTask, _order.size());
                    for (size_t rank = task * kStrokesPerTask; rank < last; ++rank)
                    {
                        starts[rank] = contacts[task].size();
                        _findContacts(int(rank), &contacts[task]);
                    }
                }
            },
            1);

        // One after the other: only what is still there covers anything. Otherwise a row of lines,
        // each close to the next one, would vanish.
        _covered.resize(_order.size());
        for (size_t rank = 0; rank < _order.size(); ++rank)
        {
            const std::vector<Contact>& list = contacts[rank / kStrokesPerTask];
            const bool isLast = (rank + 1) % kStrokesPerTask == 0 || rank + 1 == _order.size();
            const size_t end = isLast ? list.size() : starts[rank + 1];
            _findCovered(int(rank), list.data() + starts[rank], list.data() + end);
        }

        std::vector<int> ranks(_in.strokes.size(), -1);
        for (size_t rank = 0; rank < _order.size(); ++rank)
            ranks[_order[rank]] = int(rank);
        for (size_t i = 0; i < _in.strokes.size(); ++i)
            if (ranks[i] >= 0)
                _write(_in.strokes[i], _covered[size_t(ranks[i])], out);
    }

private:
    const Stroke& _stroke(int rank) const { return _in.strokes[_order[size_t(rank)]]; }
    const Look& _look(int rank) const { return _looks[size_t(_stroke(rank).style)]; }
    GfVec2d _point(size_t index) const { return GfVec2d(_in.points[index].p); }

    // Strokes that may cover others before those. None is covered by a later one.
    void _rank()
    {
        std::vector<double> lengths(_in.strokes.size(), 0.0);
        for (size_t i = 0; i < _in.strokes.size(); ++i)
        {
            const Stroke& stroke = _in.strokes[i];
            for (size_t p = stroke.begin; p + 1 < stroke.end; ++p)
                lengths[i] += (_point(p + 1) - _point(p)).GetLength();
            if (_looks[size_t(stroke.style)].layer >= 0)
                _order.push_back(i);
        }
        const auto key = [&](size_t i) {
            const int style = _in.strokes[i].style;
            const Look& look = _looks[size_t(style)];
            return std::make_tuple(-look.layer, -look.rank, -look.width, look.pattern != 0,
                                   -StyleTable::drawOrder(style), -lengths[i], i);
        };
        std::sort(_order.begin(), _order.end(), [&](size_t x, size_t y) { return key(x) < key(y); });
    }

    void _findPieces()
    {
        std::vector<Box> boxes;
        for (size_t rank = 0; rank < _order.size(); ++rank)
        {
            const Stroke& stroke = _stroke(int(rank));
            for (size_t p = stroke.begin; p + 1 < stroke.end; ++p)
            {
                _pieces.push_back({int(rank), p});
                boxes.push_back(_boxOf(p, 0.0f));
            }
        }
        _tree.build(boxes);
    }

    Box _boxOf(size_t p, float margin) const
    {
        const GfVec2f& a = _in.points[p].p;
        const GfVec2f& b = _in.points[p + 1].p;
        return {GfVec3f(std::min(a[0], b[0]) - margin, std::min(a[1], b[1]) - margin, 0.0f),
                GfVec3f(std::max(a[0], b[0]) + margin, std::max(a[1], b[1]) + margin, 0.0f)};
    }

    static bool _touch(const Box& x, const Box& y)
    {
        return x.low[0] <= y.high[0] && y.low[0] <= x.high[0] && x.low[1] <= y.high[1] && y.low[1] <= x.high[1];
    }

    void _findContacts(int rank, std::vector<Contact>* contacts) const
    {
        const Stroke& stroke = _stroke(rank);
        const Look& look = _look(rank);
        std::vector<BoxTree::Node> open;
        for (size_t p = stroke.begin; p + 1 < stroke.end; ++p)
        {
            const Box box = _boxOf(p, float(_tolerance));
            const GfVec2d a = _point(p), b = _point(p + 1);
            open.assign(1, _tree.root());
            while (!open.empty())
            {
                const BoxTree::Node node = open.back();
                open.pop_back();
                if (!_touch(box, _tree.box(node)))
                    continue;
                if (!node.isLeaf())
                {
                    open.push_back(_tree.first(node));
                    open.push_back(_tree.second(node));
                    continue;
                }
                for (size_t i = node.begin; i < node.end; ++i)
                {
                    const Piece& other = _pieces[_tree.order()[i]];
                    if (other.rank >= rank || !covers(_look(other.rank), look))
                        continue;
                    const GfVec2d c = _point(other.point), d = _point(other.point + 1);
                    Part close;
                    if (!findClose(a, b, c, d, _tolerance, &close))
                        continue;
                    const double at = double(p - stroke.begin);
                    const double otherAt = double(other.point - _stroke(other.rank).begin);
                    contacts->push_back({{at + close.begin, at + close.end},
                                         other.rank,
                                         {otherAt + project(a + (b - a) * close.begin, c, d),
                                          otherAt + project(a + (b - a) * close.end, c, d)}});
                }
            }
        }
    }

    double _length(const Stroke& stroke, const Part& part) const
    {
        double length = 0.0;
        for (double at = part.begin; at < part.end;)
        {
            const double piece = std::floor(at), next = std::min(piece + 1.0, part.end);
            const size_t p = stroke.begin + size_t(piece);
            length += (next - at) * (_point(p + 1) - _point(p)).GetLength();
            at = next;
        }
        return length;
    }

    // Leaves out what the other stroke has lost itself.
    void _addPresent(const Contact& contact, std::vector<Part>* parts) const
    {
        const Part& at = contact.otherPart;
        const double low = std::min(at.begin, at.end), high = std::max(at.begin, at.end);
        const auto add = [&](double from, double to) {
            if (high - low < 1e-9)
                return parts->push_back(contact.part);
            // Back to places on this stroke.
            const double scale = (contact.part.end - contact.part.begin) / (at.end - at.begin);
            const double x = contact.part.begin + (from - at.begin) * scale;
            const double y = contact.part.begin + (to - at.begin) * scale;
            parts->push_back({std::min(x, y), std::max(x, y)});
        };
        double from = low;
        for (const Part& lost : _covered[size_t(contact.other)])
        {
            if (lost.end < from)
                continue;
            if (lost.begin > high)
                break;
            if (lost.begin > from)
                add(from, lost.begin);
            from = lost.end;
            if (from >= high)
                return;
        }
        add(from, high);
    }

    void _findCovered(int rank, const Contact* begin, const Contact* end)
    {
        if (begin == end)
            return;
        const Stroke& stroke = _stroke(rank);
        std::vector<Part> parts;
        for (const Contact* contact = begin; contact != end; ++contact)
            _addPresent(*contact, &parts);
        std::sort(parts.begin(), parts.end(),
                  [](const Part& x, const Part& y) { return std::tie(x.begin, x.end) < std::tie(y.begin, y.end); });

        // What is left between two parts, or at an end, must be longer than the tolerance.
        const double last = double(stroke.end - stroke.begin - 1);
        std::vector<Part> joined;
        for (const Part& part : parts)
        {
            const double before = joined.empty() ? 0.0 : joined.back().end;
            if (part.begin <= before || _length(stroke, {before, part.begin}) <= _tolerance)
            {
                if (joined.empty())
                    joined.push_back({0.0, part.end});
                joined.back().end = std::max(joined.back().end, part.end);
            }
            else
                joined.push_back(part);
        }
        if (joined.empty())
            return;
        if (_length(stroke, {joined.back().end, last}) <= _tolerance)
            joined.back().end = last;

        std::vector<Part>& covered = _covered[size_t(rank)];
        if (joined.size() == 1 && joined[0].begin == 0.0 && joined[0].end == last)
        {
            covered = joined;
            return;
        }
        const double shortest = std::max(kShortestPart * _tolerance, double(_look(rank).width));
        // The parts at both ends of a ring are one.
        const bool isRound = stroke.closed && joined.front().begin == 0.0 && joined.back().end == last;
        const double around = isRound ? _length(stroke, joined.front()) + _length(stroke, joined.back()) : 0.0;
        for (const Part& part : joined)
        {
            const bool isAtStart = part.begin == 0.0 || part.end == last;
            if ((isRound && isAtStart ? around : _length(stroke, part)) >= shortest)
                covered.push_back(part);
        }
    }

    // A part goes on a bit beyond where the lines come apart. This is that place, from one of the
    // part's ends back into it: a corner of the stroke if there is one, or where the other line ends.
    double _findBorder(const Stroke& stroke, double at, bool isEnd) const
    {
        const double corner = isEnd ? std::ceil(at) - 1.0 : std::floor(at) + 1.0;
        const size_t p = stroke.begin + size_t(isEnd ? corner : corner - 1.0);
        const double length = (_point(p + 1) - _point(p)).GetLength(), rest = std::abs(at - corner) * length;
        return rest <= 3.0 * _tolerance ? corner : at + (isEnd ? -1.0 : 1.0) * _tolerance / length;
    }

    void _write(const Stroke& stroke, const std::vector<Part>& covered, Strokes* out) const
    {
        const double last = double(stroke.end - stroke.begin - 1);
        std::vector<Part> left;
        double at = 0.0;
        for (const Part& part : covered)
        {
            if (part.begin > at)
                left.push_back({at, _findBorder(stroke, part.begin, false)});
            at = part.end < last ? _findBorder(stroke, part.end, true) : last;
        }
        if (at < last || covered.empty())
            left.push_back({at, last});

        const bool isWhole = covered.empty();
        // A ring goes on across its start, but its dashes do not.
        const bool isSolid = _looks[size_t(stroke.style)].pattern == 0;
        const bool isRound =
            isSolid && stroke.closed && left.size() > 1 && left.front().begin == 0.0 && left.back().end == last;
        for (size_t i = isRound ? 1 : 0; i < left.size(); ++i)
        {
            Stroke copy = stroke;
            copy.begin = out->points.size();
            copy.line = out->strokes.size();
            copy.closed = stroke.closed && isWhole;
            // Where another stroke covers it the line goes on, and so does a ring.
            if (left[i].begin > 0.0 || (stroke.closed && !isWhole))
                copy.ends[0] = kEndCut;
            if (left[i].end < last || (stroke.closed && !isWhole))
                copy.ends[1] = kEndCut;
            _copy(stroke, left[i], out);
            if (isRound && i + 1 == left.size())
            {
                out->points.pop_back();
                _copy(stroke, left.front(), out);
            }
            copy.end = out->points.size();
            out->strokes.push_back(copy);
        }
    }

    void _copy(const Stroke& stroke, const Part& part, Strokes* out) const
    {
        const auto add = [&](double at) {
            const size_t piece = std::min(size_t(at), stroke.end - stroke.begin - 2);
            const StrokePoint& a = _in.points[stroke.begin + piece];
            const StrokePoint& b = _in.points[stroke.begin + piece + 1];
            const float t = float(at - double(piece));
            StrokePoint point = t < 1.0f ? a : b;
            if (t > 0.0f && t < 1.0f)
            {
                point.p += (b.p - a.p) * t;
                point.depth += (b.depth - a.depth) * t;
                point.width += (b.width - a.width) * t;
                point.place += (b.place - a.place) * double(t);
                point.distance += (b.distance - a.distance) * t;
            }
            out->points.push_back(point);
        };
        add(part.begin);
        for (double at = std::floor(part.begin) + 1.0; at < part.end; at += 1.0)
            add(at);
        add(part.end);
    }

    struct Piece
    {
        int rank;
        size_t point;
    };

    const std::vector<Look> _looks;
    const double _tolerance;
    const Strokes& _in;
    std::vector<size_t> _order;  // the strokes by rank
    std::vector<Piece> _pieces;
    BoxTree _tree;
    std::vector<std::vector<Part>> _covered;  // by rank, in their order
};

class EndJoiner
{
public:
    EndJoiner(const StyleTable& styles, double tolerance, const Strokes& strokes)
        : _looks(findLooks(styles)), _tolerance(tolerance), _in(strokes)
    {
    }

    void run(Strokes* out)
    {
        _findEnds();
        _pairEnds();
        std::vector<char> used(_in.strokes.size(), 0);
        // The chains with two ends first: what is left then are rings.
        for (const bool rings : {false, true})
            for (size_t i = 0; i < _in.strokes.size(); ++i)
            {
                if (used[i])
                    continue;
                if (rings || _next[2 * i] < 0)
                    _follow(i, 0, &used, out);
                else if (_next[2 * i + 1] < 0)
                    _follow(i, 1, &used, out);
            }
    }

private:
    // An end is known by a number: twice its stroke's, and one more for the last point.
    struct End
    {
        // Ends in one cell, or in two that touch, may meet.
        std::tuple<int, int, float, int, int, double, double> cell;
        size_t id;
        bool operator<(const End& other) const { return std::tie(cell, id) < std::tie(other.cell, other.id); }
    };

    GfVec2d _place(size_t id) const
    {
        const Stroke& stroke = _in.strokes[id / 2];
        return GfVec2d(_in.points[id % 2 ? stroke.end - 1 : stroke.begin].p);
    }

    // From an end into its stroke, and how long that is at least.
    GfVec2d _direction(size_t id, double* length) const
    {
        const Stroke& stroke = _in.strokes[id / 2];
        const size_t count = stroke.end - stroke.begin;
        const GfVec2d start = _place(id);
        GfVec2d last = start, direction(0.0);
        *length = 0.0;
        for (size_t i = 1; i < count && *length < kDirectionLength * _tolerance; ++i)
        {
            const GfVec2d at(_in.points[id % 2 ? stroke.end - 1 - i : stroke.begin + i].p);
            const double piece = (at - last).GetLength(), rest = kDirectionLength * _tolerance - *length;
            direction = (piece > rest ? last + (at - last) * (rest / piece) : at) - start;
            *length += piece;
            last = at;
        }
        return direction.GetNormalized();
    }

    void _findEnds()
    {
        for (size_t i = 0; i < _in.strokes.size(); ++i)
        {
            const Stroke& stroke = _in.strokes[i];
            const Look& look = _looks[size_t(stroke.style)];
            if (stroke.closed || look.layer < 0)
                continue;
            _ends.push_back(_endOf(2 * i));
            _ends.push_back(_endOf(2 * i + 1));
        }
        std::sort(_ends.begin(), _ends.end());
    }

    void _pairEnds()
    {
        struct Pair
        {
            double cosine;
            size_t a, b;
        };
        std::vector<Pair> pairs;
        for (const End& end : _ends)
        {
            const std::vector<size_t> found = _findNear(end);
            if (found.empty() || found.size() > kMostEnds)
                continue;
            double length = 0.0;
            const GfVec2d direction = _direction(end.id, &length);
            const bool isAlone = found.size() == 1;
            for (const size_t other : found)
            {
                if (other < end.id)
                    continue;
                double otherLength = 0.0;
                const double cosine = GfDot(direction, _direction(other, &otherLength));
                // The two ends of a line that is hardly there make no ring.
                if (other / 2 == end.id / 2 && length < kDirectionLength * _tolerance)
                    continue;
                // Among several not back the way it came.
                if (cosine < 0.0 || (isAlone && _findNear(_endOf(other)).size() == 1))
                    pairs.push_back({cosine, end.id, other});
            }
        }
        std::sort(pairs.begin(), pairs.end(), [](const Pair& x, const Pair& y) {
            return std::tie(x.cosine, x.a, x.b) < std::tie(y.cosine, y.a, y.b);
        });
        _next.assign(2 * _in.strokes.size(), -1);
        for (const Pair& pair : pairs)
            if (_next[pair.a] < 0 && _next[pair.b] < 0)
            {
                _next[pair.a] = std::ptrdiff_t(pair.b);
                _next[pair.b] = std::ptrdiff_t(pair.a);
            }
    }

    End _endOf(size_t id) const
    {
        const Stroke& stroke = _in.strokes[id / 2];
        const Look& look = _looks[size_t(stroke.style)];
        const GfVec2d at = _place(id) / _tolerance;
        return {{look.layer, StyleTable::drawOrder(stroke.style), look.width, look.pattern, look.hand,
                 std::floor(at[0]), std::floor(at[1])},
                id};
    }

    // The other ends that meet this one.
    std::vector<size_t> _findNear(const End& end) const
    {
        std::vector<size_t> found;
        const GfVec2d place = _place(end.id);
        for (const double x : {-1.0, 0.0, 1.0})
        {
            // The three cells above each other follow each other.
            End from = end, to = end;
            std::get<5>(from.cell) += x;
            std::get<5>(to.cell) += x;
            std::get<6>(from.cell) -= 1.0;
            std::get<6>(to.cell) += 1.0;
            from.id = 0;
            for (auto at = std::lower_bound(_ends.begin(), _ends.end(), from); at != _ends.end(); ++at)
            {
                if (to.cell < at->cell)
                    break;
                if (at->id != end.id && (_place(at->id) - place).GetLength() <= _tolerance)
                    found.push_back(at->id);
            }
        }
        return found;
    }

    // The chain that starts at one end of a stroke.
    void _follow(size_t first, size_t side, std::vector<char>* used, Strokes* out) const
    {
        Stroke chain = _in.strokes[first];
        chain.begin = out->points.size();
        chain.line = out->strokes.size();
        chain.ends[0] = chain.ends[side];
        size_t from = 2 * first + side;
        bool isRing = false;
        for (;;)
        {
            const Stroke& stroke = _in.strokes[from / 2];
            (*used)[from / 2] = 1;
            _append(stroke, from % 2 == 1, chain.begin, out);
            const std::ptrdiff_t next = _next[from ^ 1];
            chain.ends[1] = stroke.ends[(from ^ 1) % 2];
            if (next < 0)
                break;
            if ((*used)[size_t(next) / 2])
            {
                isRing = true;
                break;
            }
            from = size_t(next);
        }
        chain.end = out->points.size();
        if (isRing)
        {
            StrokePoint& start = out->points[chain.begin];
            StrokePoint& last = out->points[chain.end - 1];
            start.p = last.p = (start.p + last.p) * 0.5f;
            chain.closed = true;
        }
        if (from / 2 != first || side == 1)
            _measure(chain, side == 1 ? 0.0f : out->points[chain.begin].distance, out);
        out->strokes.push_back(chain);
    }

    // Two ends become one point between them, or two at one place for a line by hand: each says where it is
    // on its own object.
    void _append(const Stroke& stroke, bool isReversed, size_t chainBegin, Strokes* out) const
    {
        const size_t count = stroke.end - stroke.begin;
        for (size_t i = 0; i < count; ++i)
        {
            StrokePoint point = _in.points[isReversed ? stroke.end - 1 - i : stroke.begin + i];
            if (isReversed && i + 1 < count)
            {
                // A point knows what the piece behind it is, which was the one before it.
                const StrokePoint& before = _in.points[stroke.end - 2 - i];
                point.primId = before.primId;
                point.instanceId = before.instanceId;
                point.elementId = before.elementId;
                point.mirror = before.mirror;
                point.turn = before.turn;
                point.isSoft = before.isSoft;
            }
            if (i == 0 && out->points.size() > chainBegin)
            {
                point.p = (point.p + out->points.back().p) * 0.5f;
                if (_looks[size_t(stroke.style)].hand != 0)
                    out->points.back().p = point.p;
                else
                    out->points.pop_back();
            }
            out->points.push_back(point);
        }
    }

    static void _measure(const Stroke& stroke, float start, Strokes* out)
    {
        double distance = start;
        for (size_t p = stroke.begin; p < stroke.end; ++p)
        {
            if (p > stroke.begin)
                distance += double((out->points[p].p - out->points[p - 1].p).GetLength());
            out->points[p].distance = float(distance);
        }
    }

    const std::vector<Look> _looks;
    const double _tolerance;
    const Strokes& _in;
    std::vector<End> _ends;
    std::vector<std::ptrdiff_t> _next;  // for each end the one it goes on into, or -1
};

}  // namespace

void removeCovered(const StyleTable& styles, double tolerance, Strokes* strokes)
{
    if (strokes->strokes.empty())
        return;
    Strokes out;
    out.points.reserve(strokes->points.size());
    out.strokes.reserve(strokes->strokes.size());
    Remover(styles, tolerance, *strokes).run(&out);
    *strokes = std::move(out);
}

void joinEnds(const StyleTable& styles, double tolerance, Strokes* strokes)
{
    Strokes out;
    out.points.reserve(strokes->points.size());
    out.strokes.reserve(strokes->strokes.size());
    EndJoiner(styles, tolerance, *strokes).run(&out);
    *strokes = std::move(out);
}

}  // namespace usdcc_npr
