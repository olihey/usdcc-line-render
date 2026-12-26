#include "core/mesh.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

using namespace pxr;

namespace ulr {

namespace {

struct PointHash
{
    size_t operator()(const GfVec3f& p) const
    {
        uint32_t bits[3];
        std::memcpy(bits, p.data(), sizeof(bits));
        uint64_t h = 1469598103934665603ull;
        for (uint32_t b : bits)
            h = (h ^ b) * 1099511628211ull;
        return size_t(h ^ (h >> 32));
    }
};

// One side of a triangle.
struct HalfEdge
{
    int lo, hi;
    int tri;
    bool forward;  // the triangle goes from lo to hi
    int originalLo, originalHi;  // its points before they were made one with others
};

bool pairLess(const Edge& edge, const std::pair<int, int>& pair)
{
    return edge.a != pair.first ? edge.a < pair.first : edge.b < pair.second;
}

}  // namespace

void Mesh::build(const MeshInput& input)
{
    ++_version;
    _points.clear();
    _triangles.clear();
    _triangleFaces.clear();
    _triangleNormals.clear();
    _edges.clear();

    // Points at one place become the first of them.
    const size_t pointCount = input.points.size();
    const GfVec3f* points = input.points.cdata();
    _points.assign(points, points + pointCount);
    _extent = GfVec3d(0.0);
    for (const GfVec3f& p : _points)
        for (int i = 0; i < 3; ++i)
            _extent[i] = std::max(_extent[i], double(std::abs(p[i])));
    std::vector<int> weld(pointCount);
    std::unordered_map<GfVec3f, int, PointHash> firstAt;
    firstAt.reserve(pointCount);
    for (size_t i = 0; i < pointCount; ++i)
    {
        // Adding zero turns -0 into 0: they are one place with two bit patterns.
        const GfVec3f key(points[i][0] + 0.0f, points[i][1] + 0.0f, points[i][2] + 0.0f);
        weld[i] = firstAt.emplace(key, int(i)).first->second;
    }

    int faceCount = 0;
    std::vector<HalfEdge> halves;
    halves.reserve(input.triangles.size() * 3);
    for (size_t t = 0; t < input.triangles.size(); ++t)
    {
        const GfVec3i& source = input.triangles[t];
        const auto inside = [&](int i) { return i >= 0 && size_t(i) < pointCount; };
        if (!inside(source[0]) || !inside(source[1]) || !inside(source[2]))
            continue;
        const GfVec3i triangle(weld[source[0]], weld[source[1]], weld[source[2]]);
        if (triangle[0] == triangle[1] || triangle[1] == triangle[2] || triangle[2] == triangle[0])
            continue;
        const GfVec3d p0(_points[triangle[0]]), p1(_points[triangle[1]]), p2(_points[triangle[2]]);
        GfVec3d normal = GfCross(p1 - p0, p2 - p0);
        // A sliver without an area hides nothing and faces nowhere.
        if (normal.Normalize() == 0.0)
            continue;

        const int index = int(_triangles.size());
        const int face = t < input.triangleFaces.size() ? input.triangleFaces[t] : int(t);
        faceCount = std::max(faceCount, face + 1);
        _triangles.push_back(triangle);
        _triangleFaces.push_back(face);
        _triangleNormals.push_back(normal);
        for (int side = 0; side < 3; ++side)
        {
            const int from = triangle[side], to = triangle[(side + 1) % 3];
            const int fromSource = source[side], toSource = source[(side + 1) % 3];
            const bool forward = from < to;
            halves.push_back({std::min(from, to), std::max(from, to), index, forward,
                              forward ? fromSource : toSource, forward ? toSource : fromSource});
        }
    }

    // The normals of whole faces, by area, so that a bent quad has one angle to its neighbour.
    std::vector<GfVec3d> faceNormals(size_t(faceCount), GfVec3d(0.0));
    for (size_t t = 0; t < _triangles.size(); ++t)
    {
        const GfVec3i& v = _triangles[t];
        const GfVec3d p0(_points[v[0]]), p1(_points[v[1]]), p2(_points[v[2]]);
        faceNormals[size_t(_triangleFaces[t])] += GfCross(p1 - p0, p2 - p0);
    }
    for (GfVec3d& normal : faceNormals)
        normal.Normalize();

    std::sort(halves.begin(), halves.end(), [](const HalfEdge& x, const HalfEdge& y) {
        return x.lo != y.lo ? x.lo < y.lo : x.hi != y.hi ? x.hi < y.hi : x.tri < y.tri;
    });
    const auto partOf = [&](int tri) {
        const size_t face = size_t(_triangleFaces[size_t(tri)]);
        return face < input.faceParts.size() ? input.faceParts[face] : -1;
    };
    for (size_t begin = 0; begin < halves.size();)
    {
        size_t end = begin + 1;
        while (end < halves.size() && halves[end].lo == halves[begin].lo && halves[end].hi == halves[begin].hi)
            ++end;
        const HalfEdge& first = halves[begin];
        Edge edge;
        edge.a = first.lo;
        edge.b = first.hi;
        edge.tri[0] = first.tri;
        if (end - begin == 1)
            edge.kinds |= kEdgeBorder;
        else
        {
            const HalfEdge& second = halves[begin + 1];
            edge.tri[1] = second.tri;
            edge.flipped = first.forward == second.forward;
            const int face0 = _triangleFaces[size_t(first.tri)], face1 = _triangleFaces[size_t(second.tri)];
            if (end - begin > 2)
                edge.kinds |= kEdgeNonManifold;
            else if (face0 == face1)
                edge.kinds |= kEdgeInterior;
            else
            {
                const double cosAngle = GfDot(faceNormals[size_t(face0)], faceNormals[size_t(face1)]);
                edge.cosAngle = float(edge.flipped ? -cosAngle : cosAngle);
                // At both ends: the sides of a cone each have a tip of their own at one place.
                const bool split =
                    first.originalLo != second.originalLo && first.originalHi != second.originalHi;
                if (!input.smooth || split)
                    edge.kinds |= kEdgeAngled;
                if (partOf(first.tri) != partOf(second.tri))
                    edge.kinds |= kEdgePart;
            }
        }
        _edges.push_back(edge);
        begin = end;
    }

    _markPairs(input.sharpPairs.data(), input.sharpPairs.size() / 2, weld, kEdgeSharp);
    _markPairs(input.conditionalPairs.cdata(), input.conditionalPairs.size() / 2, weld, kEdgeConditional);
    _markPairs(input.suppressedPairs.cdata(), input.suppressedPairs.size() / 2, weld, kEdgeSuppressed);
    // Last: it may add edges.
    _markPairs(input.forcedPairs.cdata(), input.forcedPairs.size() / 2, weld, kEdgeForced);
}

void Mesh::_markPairs(const int* pairs, size_t count, const std::vector<int>& weld, uint32_t kind)
{
    const size_t sorted = _edges.size();
    for (size_t i = 0; i < count; ++i)
    {
        int a = pairs[2 * i], b = pairs[2 * i + 1];
        if (a < 0 || b < 0 || size_t(a) >= weld.size() || size_t(b) >= weld.size())
            continue;
        a = weld[size_t(a)];
        b = weld[size_t(b)];
        if (a == b)
            continue;
        const std::pair<int, int> key(std::min(a, b), std::max(a, b));
        const auto last = _edges.begin() + std::ptrdiff_t(sorted);
        const auto found = std::lower_bound(_edges.begin(), last, key, pairLess);
        if (found != last && found->a == key.first && found->b == key.second)
            found->kinds |= kind;
        else if (kind == kEdgeForced)
        {
            // Two points that no face joins, such as a line drawn across a flat surface.
            Edge edge;
            edge.a = key.first;
            edge.b = key.second;
            edge.kinds = kind;
            _edges.push_back(edge);
        }
    }
}

}  // namespace ulr
