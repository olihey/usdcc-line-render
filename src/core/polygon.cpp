#include "core/polygon.h"

#include <pxr/base/gf/vec2d.h>
#include <pxr/base/gf/vec3d.h>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace pxr;

namespace usdcc_npr {

namespace {

// How far beside a line a point still counts as on it, as a part of the largest coordinate: a few
// times what the rounding of floats does.
constexpr double kOnLine = 4.0 * std::numeric_limits<float>::epsilon();

double cross(const GfVec2d& a, const GfVec2d& b) { return a[0] * b[1] - a[1] * b[0]; }

// One face, laid flat so that it goes round counterclockwise.
class Face
{
public:
    // False for one without an area.
    bool set(const int* indices, int count, const VtVec3fArray& points)
    {
        const GfVec3f* const p = points.cdata();
        GfVec3d normal(0.0);
        double largest = 0.0;
        const GfVec3d origin(p[indices[0]]);
        for (int i = 0; i < count; ++i)
        {
            normal += GfCross(GfVec3d(p[indices[i]]) - origin, GfVec3d(p[indices[(i + 1) % count]]) - origin);
            for (int axis = 0; axis < 3; ++axis)
                largest = std::max(largest, double(std::abs(p[indices[i]][axis])));
        }
        if (normal.Normalize() == 0.0)
            return false;
        _tolerance = largest * kOnLine;
        GfVec3d u, v;
        normal.BuildOrthonormalFrame(&u, &v);
        _p.clear();
        for (int i = 0; i < count; ++i)
        {
            const GfVec3d q = GfVec3d(p[indices[i]]) - origin;
            _p.push_back(GfVec2d(GfDot(q, u), GfDot(q, v)));
        }
        // The frame may be left-handed.
        if (GfDot(GfCross(u, v), normal) < 0.0)
            for (GfVec2d& q : _p)
                q[0] = -q[0];
        return true;
    }

    // The height of a triangle over its longest side, with the sign of the way it goes round. 0 for one
    // that is only a line.
    double height(int a, int b, int c) const
    {
        const GfVec2d ab = _p[size_t(b)] - _p[size_t(a)], ac = _p[size_t(c)] - _p[size_t(a)];
        const double longest = std::max({ab.GetLength(), ac.GetLength(), (ac - ab).GetLength()});
        const double result = longest > 0.0 ? cross(ab, ac) / longest : 0.0;
        return std::abs(result) <= _tolerance ? 0.0 : result;
    }

    // Whether all triangles from the first point do.
    bool isFan() const
    {
        for (int i = 2; i < int(_p.size()); ++i)
            if (height(0, i - 1, i) <= 0.0)
                return false;
        // They may still go round more than once.
        double angle = 0.0;
        for (int i = 2; i < int(_p.size()); ++i)
        {
            const GfVec2d a = _p[size_t(i - 1)] - _p[0], b = _p[size_t(i)] - _p[0];
            angle += std::atan2(cross(a, b), GfDot(a, b));
        }
        return angle < M_PI;
    }

    // Cuts off one corner after another, the best shaped first. `emit` gets the three points of each.
    template <class Emit>
    void cut(const Emit& emit)
    {
        const int count = int(_p.size());
        _left.resize(size_t(count));
        for (int i = 0; i < count; ++i)
            _left[size_t(i)] = i;
        _quality.resize(size_t(count));
        rate();
        bool fresh = true;
        while (_left.size() > 3)
        {
            const size_t best = size_t(std::max_element(_quality.begin(), _quality.end()) - _quality.begin());
            if (_quality[best] <= 0.0 && !fresh)
            {
                rate();
                fresh = true;
                continue;
            }
            // Without a good corner, as in a face that crosses itself, any goes.
            const size_t n = _left.size();
            if (_quality[best] > 0.0)
                emit(_left[(best + n - 1) % n], _left[best], _left[(best + 1) % n]);
            _left.erase(_left.begin() + std::ptrdiff_t(best));
            _quality.erase(_quality.begin() + std::ptrdiff_t(best));
            _quality[(best + n - 2) % (n - 1)] = quality((best + n - 2) % (n - 1));
            _quality[best % (n - 1)] = quality(best % (n - 1));
            fresh = false;
        }
        emit(_left[0], _left[1], _left[2]);
    }

private:
    void rate()
    {
        for (size_t i = 0; i < _left.size(); ++i)
            _quality[i] = quality(i);
    }

    // Of the corner at one of the points left: 0 where it can't be cut off, and more the less it is like
    // a needle.
    double quality(size_t at) const
    {
        const size_t n = _left.size();
        const int a = _left[(at + n - 1) % n], b = _left[at], c = _left[(at + 1) % n];
        const double h = height(a, b, c);
        if (h <= 0.0)
            return 0.0;
        const GfVec2d &pa = _p[size_t(a)], &pb = _p[size_t(b)], &pc = _p[size_t(c)];
        for (const int i : _left)
        {
            const GfVec2d& q = _p[size_t(i)];
            // A hole is joined to the outside by a cut, whose points are there twice.
            if (i == a || i == b || i == c || q == pa || q == pb || q == pc)
                continue;
            const auto beside = [&](const GfVec2d& from, const GfVec2d& to) {
                return cross(to - from, q - from) >= -_tolerance * (to - from).GetLength();
            };
            if (beside(pa, pb) && beside(pb, pc) && beside(pc, pa))
                return 0.0;
        }
        return h / std::max({(pb - pa).GetLength(), (pc - pb).GetLength(), (pa - pc).GetLength()});
    }

    std::vector<GfVec2d> _p;
    double _tolerance = 0.0;
    std::vector<int> _left;
    std::vector<double> _quality;
};

}  // namespace

void triangulate(const Polygons& polygons, const VtVec3fArray& points, VtVec3iArray* triangles,
                 std::vector<int>* faces, std::vector<GfVec3i>* corners)
{
    triangles->clear();
    faces->clear();
    if (corners)
        corners->clear();
    const std::vector<int> holes = [&] {
        std::vector<int> sorted(polygons.holes.cbegin(), polygons.holes.cend());
        std::sort(sorted.begin(), sorted.end());
        return sorted;
    }();
    Face flat;
    std::vector<int> face;
    size_t begin = 0;
    for (size_t f = 0; f < polygons.counts.size(); ++f)
    {
        const int count = polygons.counts.cdata()[f];
        if (count < 0 || begin + size_t(count) > polygons.indices.size())
            break;  // what follows has no place
        const int* const indices = polygons.indices.cdata() + begin;
        const int first = int(begin);
        begin += size_t(count);
        if (count < 3 || std::binary_search(holes.begin(), holes.end(), int(f)))
            continue;
        const auto emit = [&](int a, int b, int c) {
            const GfVec3i t(face[size_t(a)], face[size_t(b)], face[size_t(c)]);
            triangles->push_back(polygons.leftHanded ? GfVec3i(t[0], t[2], t[1]) : t);
            if (corners)
                corners->push_back(GfVec3i(first) + (polygons.leftHanded ? GfVec3i(a, c, b) : GfVec3i(a, b, c)));
            faces->push_back(int(f));
        };
        face.assign(indices, indices + count);
        const bool valid = std::all_of(face.begin(), face.end(),
                                       [&](int i) { return i >= 0 && size_t(i) < points.size(); });
        if (count == 3 || !valid || !flat.set(face.data(), count, points) || flat.isFan())
            for (int i = 2; i < count; ++i)
                emit(0, i - 1, i);
        else
            flat.cut(emit);
    }
}

}  // namespace usdcc_npr
