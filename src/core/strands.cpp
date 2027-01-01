#include "core/strands.h"

#include <pxr/base/gf/math.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec3i.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <unordered_map>

using namespace pxr;

namespace usdcc_npr {

namespace {

// The weights of four points for a place on the piece of a smooth curve that they make.
void weightsOf(CurveKind kind, float t, float weights[4])
{
    const float s = 1.0f - t, t2 = t * t, t3 = t2 * t;
    switch (kind)
    {
    case CurveKind::kBezier:
        weights[0] = s * s * s;
        weights[1] = 3.0f * s * s * t;
        weights[2] = 3.0f * s * t2;
        weights[3] = t3;
        break;
    case CurveKind::kBSpline:
        weights[0] = s * s * s / 6.0f;
        weights[1] = (3.0f * t3 - 6.0f * t2 + 4.0f) / 6.0f;
        weights[2] = (-3.0f * t3 + 3.0f * t2 + 3.0f * t + 1.0f) / 6.0f;
        weights[3] = t3 / 6.0f;
        break;
    default:  // Catmull-Rom
        weights[0] = 0.5f * (-t3 + 2.0f * t2 - t);
        weights[1] = 0.5f * (3.0f * t3 - 5.0f * t2 + 2.0f);
        weights[2] = 0.5f * (-3.0f * t3 + 4.0f * t2 + t);
        weights[3] = 0.5f * (t3 - t2);
        break;
    }
}

// A cell of a grid, as one number.
uint64_t keyOf(const GfVec3i& cell)
{
    return (uint64_t(uint32_t(cell[0])) * 0x9E3779B97F4A7C15ull) ^ (uint64_t(uint32_t(cell[1])) * 0xC2B2AE3D27D4EB4Full) ^
           (uint64_t(uint32_t(cell[2])) * 0x165667B19E3779F9ull);
}

// For each start of a strand the surface that is its own: that of a disc around it, divided by the starts on it. The
// disc is some three strands wide, so it holds about thirty of them, whether they are in rows or spread without an
// order. Strands that start at one place share it.
std::vector<float> areasOf(const std::vector<GfVec3f>& roots, const GfRange3d& bounds)
{
    std::vector<float> areas(roots.size(), 0.0f);
    if (roots.empty())
        return areas;
    // They are on a surface about as large as the box is across, squared.
    const double across = bounds.IsEmpty() ? 0.0 : bounds.GetSize().GetLength();
    const float radius = float(std::max(3.0 * across / std::sqrt(double(roots.size())), 1e-9));
    const auto cellOf = [&](const GfVec3f& p) {
        return GfVec3i(int(std::floor(p[0] / radius)), int(std::floor(p[1] / radius)), int(std::floor(p[2] / radius)));
    };
    std::unordered_map<uint64_t, std::vector<uint32_t>> cells;
    cells.reserve(roots.size());
    for (size_t i = 0; i < roots.size(); ++i)
        cells[keyOf(cellOf(roots[i]))].push_back(uint32_t(i));
    const float disc = float(M_PI) * radius * radius;
    WorkParallelForN(roots.size(), [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i)
        {
            const GfVec3i at = cellOf(roots[i]);
            size_t count = 0;
            for (int x = -1; x <= 1; ++x)
                for (int y = -1; y <= 1; ++y)
                    for (int z = -1; z <= 1; ++z)
                    {
                        const auto found = cells.find(keyOf(at + GfVec3i(x, y, z)));
                        if (found == cells.end())
                            continue;
                        for (const uint32_t other : found->second)
                            count += (roots[other] - roots[i]).GetLengthSq() <= radius * radius ? 1 : 0;
                    }
            areas[i] = disc / float(std::max(count, size_t(1)));
        }
    });
    return areas;
}

}  // namespace

Strands::Strands(const StrandsInput& input, std::shared_ptr<const std::vector<float>> areas)
{
    const bool hasWidths = !input.widths.empty() && input.widths.size() == input.points.size();
    const bool isSmooth = input.kind != CurveKind::kLinear;
    _isClosed = input.wrap == CurveWrap::kClosed;
    std::vector<GfVec3f> roots;
    std::vector<GfVec3f> own;
    std::vector<float> ownWidths;
    size_t first = 0;
    _firsts.push_back(0);
    for (const int count : input.counts)
    {
        const size_t begin = first, size = size_t(std::max(count, 0));
        first += size;
        if (first > input.points.size())
            break;
        // The points of this curve, with those that a pinned one has beyond its ends.
        own.assign(input.points.begin() + long(begin), input.points.begin() + long(begin + size));
        ownWidths.clear();
        if (hasWidths)
            ownWidths.assign(input.widths.begin() + long(begin), input.widths.begin() + long(begin + size));
        const bool isPinned = input.wrap == CurveWrap::kPinned && isSmooth && input.kind != CurveKind::kBezier && size >= 2;
        if (isPinned)
        {
            own.insert(own.begin(), own[0] * 2.0f - own[1]);
            own.push_back(own.back() * 2.0f - own[own.size() - 2]);
            if (hasWidths)
            {
                ownWidths.insert(ownWidths.begin(), ownWidths.front());
                ownWidths.push_back(ownWidths.back());
            }
        }
        const size_t before = _points.size();
        const auto add = [&](const GfVec3f& p, float width) {
            _points.push_back(p);
            if (hasWidths)
                _widths.push_back(width);
        };
        if (!isSmooth)
        {
            for (size_t i = 0; i < own.size(); ++i)
                add(own[i], hasWidths ? ownWidths[i] : 0.0f);
            if (_isClosed && own.size() >= 3)
                add(own[0], hasWidths ? ownWidths[0] : 0.0f);
        }
        else
        {
            const size_t step = input.kind == CurveKind::kBezier ? 3 : 1, points = own.size();
            const size_t pieces = points < 4 ? 0 : _isClosed ? points / step : (points - 4) / step + 1;
            for (size_t piece = 0; piece < pieces; ++piece)
            {
                // The curve turns no more than the lines from each of its four points to the next do.
                double turn = 0.0;
                GfVec3f before(0.0f);
                for (size_t c = 0; c + 1 < 4; ++c)
                {
                    const GfVec3f leg = (own[(piece * step + c + 1) % points] - own[(piece * step + c) % points]).GetNormalized();
                    if (leg.GetLengthSq() <= 0.0f)
                        continue;
                    if (before.GetLengthSq() > 0.0f)
                        turn += std::acos(std::clamp(double(GfDot(before, leg)), -1.0, 1.0));
                    before = leg;
                }
                const int count = std::clamp(int(std::ceil(GfRadiansToDegrees(turn) / kStrandTurn)), 1, kMostStrandPieces);
                for (int k = piece == 0 ? 0 : 1; k <= count; ++k)
                {
                    float weights[4];
                    weightsOf(input.kind, float(k) / float(count), weights);
                    GfVec3f p(0.0f);
                    float width = 0.0f;
                    for (size_t c = 0; c < 4; ++c)
                    {
                        const size_t at = (piece * step + c) % points;
                        p += own[at] * weights[c];
                        if (hasWidths)
                            width += ownWidths[at] * weights[c];
                    }
                    add(p, std::max(width, 0.0f));
                }
            }
        }
        // A curve of one point, or of too few for a smooth one, is nothing.
        if (_points.size() - before < 2)
        {
            _points.resize(before);
            if (hasWidths)
                _widths.resize(before);
            // It still counts, so that a strand has the same number whatever the others are.
            _points.insert(_points.end(), 2, size ? input.points[begin] : GfVec3f(0.0f));
            if (hasWidths)
                _widths.insert(_widths.end(), 2, 0.0f);
        }
        _firsts.push_back(_points.size());
        roots.push_back(_points[before]);
    }
    for (const GfVec3f& p : _points)
        _bounds.UnionWith(GfVec3d(p));
    if (areas && areas->size() == count())
        _areas = std::move(areas);
    else
    {
        GfRange3d around;
        for (const GfVec3f& root : roots)
            around.UnionWith(GfVec3d(root));
        _areas = std::make_shared<const std::vector<float>>(areasOf(roots, around));
    }
}

}  // namespace usdcc_npr
