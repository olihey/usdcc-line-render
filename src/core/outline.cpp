#include "core/outline.h"

#include <algorithm>
#include <tuple>
#include <utility>

using namespace pxr;

namespace ulr {

namespace {

// Parts of an outline that are closer together than this, in pixels, are one.
constexpr double kSmallestGap = 0.5;

struct End
{
    int group, point;
    int end;  // 2 * piece + side
};

class Chains
{
public:
    Chains(const std::vector<OutlinePiece>& pieces, std::vector<Segment>* segments)
        : _pieces(pieces), _segments(*segments)
    {
        _next.assign(2 * pieces.size(), -1);
        std::vector<End> ends;
        for (size_t i = 0; i < pieces.size(); ++i)
        {
            const Segment& segment = _segments[pieces[i].segment];
            if (pieces[i].continues && i > 0)
                _join(int(2 * i - 1), int(2 * i));
            for (int side = 0; side < 2; ++side)
                if (segment.point[side] >= 0)
                    ends.push_back({segment.group, segment.point[side], int(2 * i) + side});
        }
        std::sort(ends.begin(), ends.end(), [](const End& x, const End& y) {
            return std::tie(x.group, x.point, x.end) < std::tie(y.group, y.point, y.end);
        });
        const auto same = [&](size_t i, size_t j) {
            return j < ends.size() && ends[i].group == ends[j].group && ends[i].point == ends[j].point;
        };
        for (size_t begin = 0; begin < ends.size();)
        {
            size_t end = begin + 1;
            while (same(begin, end))
                ++end;
            // Where more than two meet, nothing tells which of them belong together.
            if (end - begin == 2)
                _join(ends[begin].end, ends[begin + 1].end);
            begin = end;
        }
    }

    // Follows every hidden run from where it starts, next to a visible piece.
    void close()
    {
        std::vector<int> run;
        for (size_t i = 0; i < _next.size(); ++i)
        {
            const int before = _next[i];
            if (_pieces[i / 2].visible || before < 0 || !_pieces[size_t(before / 2)].visible)
                continue;
            run.clear();
            int at = int(i);
            // A visible one ends it, folded or not.
            while (at >= 0 && !_pieces[size_t(at / 2)].visible && _pieces[size_t(at / 2)].folded)
            {
                run.push_back(at / 2);
                at = _next[size_t(at ^ 1)];
            }
            if (at < 0 || !_pieces[size_t(at / 2)].visible)
                continue;
            for (const int piece : run)
                _segments[_pieces[size_t(piece)].segment].style = _pieces[size_t(piece)].visibleStyle;
        }
    }

    // The parts of an edge that look the same are one segment again. The others are marked by a style of
    // -1.
    void merge()
    {
        Segment* last = nullptr;
        for (const OutlinePiece& piece : _pieces)
        {
            Segment& segment = _segments[piece.segment];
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

private:
    void _join(int x, int y)
    {
        _next[size_t(x)] = y;
        _next[size_t(y)] = x;
    }

    const std::vector<OutlinePiece>& _pieces;
    std::vector<Segment>& _segments;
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

void closeGaps(const std::vector<OutlinePiece>& pieces, std::vector<Segment>* segments)
{
    Chains chains(pieces, segments);
    chains.close();
    chains.merge();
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
            put(from, to, first->style);
            end = to;
        }
        if (end < 1.0)
            put(end, 1.0, whole.style);
    }
}

}  // namespace ulr
