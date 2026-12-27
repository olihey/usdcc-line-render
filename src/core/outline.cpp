#include "core/outline.h"

#include <algorithm>
#include <tuple>

using namespace pxr;

namespace ulr {

namespace {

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

}  // namespace

void closeGaps(const std::vector<OutlinePiece>& pieces, std::vector<Segment>* segments)
{
    Chains chains(pieces, segments);
    chains.close();
    chains.merge();
}

}  // namespace ulr
