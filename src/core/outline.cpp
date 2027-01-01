#include "core/outline.h"

#include <algorithm>
#include <numeric>
#include <tuple>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Parts of an outline that are closer together than this, in pixels, are one.
constexpr double kSmallestGap = 0.5;

class Chains
{
public:
    explicit Chains(std::vector<OutlinePiece>* pieces)
        : _pieces(*pieces), _next(2 * pieces->size(), -1)
    {
        int points = 0;
        for (const OutlinePiece& piece : _pieces)
            points = std::max({points, piece.point[0] + 1, piece.point[1] + 1});
        // The first two ends at each point, and whether there are more.
        struct Ends
        {
            int end[2] = {-1, -1};
            bool isMore = false;
        };
        std::vector<Ends> ends(static_cast<size_t>(points));
        for (size_t i = 0; i < _pieces.size(); ++i)
        {
            const OutlinePiece& piece = _pieces[i];
            if (piece.continues && i > 0)
                _join(int(2 * i - 1), int(2 * i));
            for (int side = 0; side < 2; ++side)
                if (piece.point[side] >= 0)
                {
                    Ends& at = ends[size_t(piece.point[side])];
                    at.isMore = at.end[1] >= 0;
                    if (!at.isMore)
                        at.end[at.end[0] < 0 ? 0 : 1] = int(2 * i) + side;
                }
        }
        // Where more than two meet, nothing tells which of them belong together.
        for (const Ends& at : ends)
            if (at.end[1] >= 0 && !at.isMore)
                _join(at.end[0], at.end[1]);
    }

    // Follows every hidden run from where it starts, next to a visible piece.
    void close(const std::function<bool(const OutlinePiece&)>& isFolded)
    {
        std::vector<int> run, closed;
        for (size_t i = 0; i < _next.size(); ++i)
        {
            const int before = _next[i];
            if (_pieces[i / 2].visible || before < 0 || !_pieces[size_t(before / 2)].visible)
                continue;
            run.clear();
            int at = int(i);
            // A visible one ends it.
            while (at >= 0 && !_pieces[size_t(at / 2)].visible && _isFolded(at / 2, isFolded))
            {
                run.push_back(at / 2);
                at = _next[size_t(at ^ 1)];
            }
            if (at >= 0 && _pieces[size_t(at / 2)].visible)
                closed.insert(closed.end(), run.begin(), run.end());
        }
        for (const int piece : closed)
            _pieces[size_t(piece)].visible = true;
    }

private:
    void _join(int x, int y)
    {
        _next[size_t(x)] = y;
        _next[size_t(y)] = x;
    }

    // Asks only once for a piece that is folded, as a run may be followed from both of its ends.
    bool _isFolded(int index, const std::function<bool(const OutlinePiece&)>& isFolded)
    {
        OutlinePiece& piece = _pieces[size_t(index)];
        piece.folded = piece.folded || isFolded(piece);
        return piece.folded;
    }

    std::vector<OutlinePiece>& _pieces;
    std::vector<int> _next;  // the end that touches an end, or -1
};

// The part of a segment from one part of its way to another.
Segment partOf(const Segment& whole, double from, double to)
{
    Segment part = whole;
    const double at[2] = {from, to};
    for (int i = 0; i < 2; ++i)
    {
        if (at[i] == double(i))
            continue;
        part.p[i] = GfVec2f(GfVec2d(whole.p[0]) * (1.0 - at[i]) + GfVec2d(whole.p[1]) * at[i]);
        part.depth[i] = float(whole.depth[0] * (1.0 - at[i]) + whole.depth[1] * at[i]);
        part.place[i] = whole.place[0] * (1.0 - at[i]) + whole.place[1] * at[i];
        part.point[i] = -1;
        part.isCut[i] = false;
    }
    return part;
}

}  // namespace

void closeGaps(std::vector<OutlinePiece>* pieces, const std::function<bool(const OutlinePiece&)>& isFolded)
{
    Chains(pieces).close(isFolded);
}

void mergePieces(const std::vector<OutlinePiece>& pieces, std::vector<Segment>* segments)
{
    Segment* last = nullptr;
    for (const OutlinePiece& piece : pieces)
    {
        Segment& segment = (*segments)[piece.segment];
        if (piece.continues && last && last->style == segment.style)
        {
            last->p[1] = segment.p[1];
            last->depth[1] = segment.depth[1];
            last->point[1] = segment.point[1];
            last->isCut[1] = segment.isCut[1];
            last->place[1] = segment.place[1];
            segment.style = -1;
        }
        else
            last = &segment;
    }
}

void coverOutlines(const std::vector<OutlinePiece>& pieces, std::vector<Cover>* covers, double most,
                   std::vector<Segment>* segments)
{
    const auto isBefore = [](const Cover& x, const Cover& y) {
        return std::tie(x.instance, x.edge) < std::tie(y.instance, y.edge);
    };
    std::stable_sort(covers->begin(), covers->end(), isBefore);
    std::vector<std::pair<double, double>> parts;
    for (const OutlinePiece& piece : pieces)
    {
        const Segment whole = (*segments)[piece.segment];
        const GfVec2d start(whole.p[0]), along = GfVec2d(whole.p[1]) - start;
        const double length = along.GetLength();
        if (whole.style < 0 || whole.style != piece.visibleStyle || length == 0.0)
            continue;
        const auto [first, last] =
            std::equal_range(covers->begin(), covers->end(), Cover{whole.group, piece.edge, {}, -1}, isBefore);

        // What they cover, as parts of the way along it.
        parts.clear();
        for (auto cover = first; cover != last; ++cover)
        {
            double at[2];
            bool isClose = true;
            for (int i = 0; i < 2; ++i)
            {
                const GfVec2d offset = cover->p[i] - start;
                at[i] = GfDot(offset, along) / (length * length);
                isClose = isClose && (offset - along * at[i]).GetLength() <= most;
            }
            const double from = std::max(std::min(at[0], at[1]), 0.0), to = std::min(std::max(at[0], at[1]), 1.0);
            if (isClose && from < to)
                parts.push_back({from, to});
        }
        if (parts.empty())
            continue;
        std::sort(parts.begin(), parts.end());

        const double gap = kSmallestGap / length;
        double end = 0.0;  // of the part before
        bool isFirst = true;
        const auto put = [&](double from, double to, int style) {
            Segment part = partOf(whole, from, to);
            if (style != whole.style)
                part.turn = Turn();
            part.style = style;
            if (isFirst)
                (*segments)[piece.segment] = part;
            else
                segments->push_back(part);
            isFirst = false;
        };
        for (size_t i = 0; i < parts.size();)
        {
            double from = parts[i].first, to = parts[i].second;
            while (++i < parts.size() && parts[i].first <= to + gap)
                to = std::max(to, parts[i].second);
            from = from < gap ? 0.0 : from;
            to = to > 1.0 - gap ? 1.0 : to;
            if (from > end)
                put(end, from, whole.style);
            // Behind clear surfaces it is as pale as the outline.
            const int level = StyleTable::levelOf(whole.style);
            put(from, to, level > 0 ? StyleTable::throughOf(first->style, level) : first->style);
            end = to;
        }
        if (end < 1.0)
            put(end, 1.0, whole.style);
    }
}

std::vector<int> findSpecks(const std::vector<OutlineEdge>& edges, std::vector<int> others, double least)
{
    std::sort(others.begin(), others.end());
    struct End
    {
        int point;
        size_t edge;
    };
    std::vector<End> ends;
    ends.reserve(2 * edges.size());
    for (size_t i = 0; i < edges.size(); ++i)
        for (const int point : edges[i].point)
            ends.push_back({point, i});
    std::sort(ends.begin(), ends.end(),
              [](const End& x, const End& y) { return std::tie(x.point, x.edge) < std::tie(y.point, y.edge); });

    // Each edge leads to another one of its outline, and the first one of all to itself.
    std::vector<size_t> leads(edges.size());
    std::iota(leads.begin(), leads.end(), size_t(0));
    const auto firstOf = [&](size_t i) {
        while (leads[i] != i)
            i = leads[i] = leads[leads[i]];
        return i;
    };
    std::vector<char> stays(edges.size(), 0);
    for (size_t begin = 0, end; begin < ends.size(); begin = end)
    {
        for (end = begin + 1; end < ends.size() && ends[end].point == ends[begin].point; ++end)
        {
            const size_t a = firstOf(ends[begin].edge), b = firstOf(ends[end].edge);
            leads[std::max(a, b)] = std::min(a, b);
        }
        if (end == begin + 1 && std::binary_search(others.begin(), others.end(), ends[begin].point))
            stays[ends[begin].edge] = 1;
    }

    std::vector<double> lengths(edges.size(), 0.0);
    std::vector<char> isKept(edges.size(), 0);
    for (size_t i = 0; i < edges.size(); ++i)
    {
        const size_t first = firstOf(i);
        lengths[first] += edges[i].length;
        if (stays[i] || edges[i].isOpen)
            isKept[first] = 1;
    }
    std::vector<int> found;
    for (size_t i = 0; i < edges.size(); ++i)
        if (const size_t first = firstOf(i); !isKept[first] && lengths[first] < least)
            found.push_back(edges[i].edge);
    std::sort(found.begin(), found.end());
    return found;
}

}  // namespace usdcc_npr
