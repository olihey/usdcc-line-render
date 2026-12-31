#include "core/mesh.h"

#include "core/surface.h"

#include <pxr/base/gf/range3d.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Points as far apart as this, in parts of the largest coordinate, are at one place. An exporter that
// computes both ends of a circle gets two points that differ by rounding.
constexpr double kSamePlace = 4.0 * std::numeric_limits<float>::epsilon();
// But never more than this part of the size of the mesh, which may be far from the origin.
constexpr double kSamePlaceOfSize = 1e-5;
// The width of a cell in which points are looked for, as a multiple of that distance. Few cells have two
// points then, and few points are near the side of one.
constexpr double kCellWidth = 64.0;
// The cosine of 40 degrees: faces that bend less stand for something round. A ring of 10 is a tube, and one of 8 a nut.
constexpr double kRound = 0.766044443118978;
// The middle of a disc may have a triangle for each point around it. What so many of them share is flat there, or a tip.
constexpr int kMostAround = 256;

using Cell = std::array<int64_t, 3>;

// The cosine of the angle between two normals that count as one.
constexpr float kSameNormal = 0.9999f;

struct CellHash
{
    size_t operator()(const Cell& cell) const
    {
        uint64_t h = 1469598103934665603ull;
        for (const int64_t i : cell)
            h = (h ^ uint64_t(i)) * 1099511628211ull;
        return size_t(h ^ (h >> 32));
    }
};

// A number for each cell that has one. Far faster than a std::unordered_map, which makes a node for each.
class CellTable
{
public:
    // For at most `count` cells.
    explicit CellTable(size_t count)
    {
        size_t size = 16;
        while (size < 2 * count)
            size *= 2;
        _slots.resize(size);
    }

    // The number of a cell, or -1, to read or to set.
    int& operator[](const Cell& cell)
    {
        Slot& slot = _slots[_find(cell)];
        if (slot.number < 0)
            slot.cell = cell;
        return slot.number;
    }
    int find(const Cell& cell) const { return _slots[_find(cell)].number; }

private:
    struct Slot
    {
        Cell cell;
        int number = -1;
    };

    size_t _find(const Cell& cell) const
    {
        const size_t mask = _slots.size() - 1;
        size_t i = CellHash()(cell) & mask;
        while (_slots[i].number >= 0 && _slots[i].cell != cell)
            i = (i + 1) & mask;
        return i;
    }

    std::vector<Slot> _slots;
};

// One side of a triangle.
struct HalfEdge
{
    int lo, hi;
    int tri;
    bool forward;  // the triangle goes from lo to hi
    int originalLo, originalHi;  // its points before they were made one with others
};

// By their points, then by their triangles. They come in the order of these.
void sortHalves(std::vector<HalfEdge>* halves, size_t pointCount)
{
    // Few start at one point: those are brought together first, and only they are compared.
    std::vector<size_t> begins(pointCount + 1, 0);
    for (const HalfEdge& half : *halves)
        ++begins[size_t(half.lo) + 1];
    for (size_t i = 0; i < pointCount; ++i)
        begins[i + 1] += begins[i];
    std::vector<HalfEdge> sorted(halves->size());
    std::vector<size_t> next(begins.begin(), begins.end() - 1);
    for (const HalfEdge& half : *halves)
        sorted[next[size_t(half.lo)]++] = half;
    for (size_t i = 0; i < pointCount; ++i)
        std::sort(sorted.begin() + std::ptrdiff_t(begins[i]), sorted.begin() + std::ptrdiff_t(begins[i + 1]),
                  [](const HalfEdge& x, const HalfEdge& y) { return x.hi != y.hi ? x.hi < y.hi : x.tri < y.tri; });
    *halves = std::move(sorted);
}

bool pairLess(const Edge& edge, const std::pair<int, int>& pair)
{
    return edge.a != pair.first ? edge.a < pair.first : edge.b < pair.second;
}

}  // namespace

std::vector<int> weldPoints(const GfVec3f* points, size_t count)
{
    GfRange3d box;
    double largest = 0.0;
    for (size_t i = 0; i < count; ++i)
    {
        box.UnionWith(GfVec3d(points[i]));
        for (int axis = 0; axis < 3; ++axis)
            largest = std::max(largest, double(std::abs(points[i][axis])));
    }
    const double same = count ? std::min(largest * kSamePlace, box.GetSize().GetLength() * kSamePlaceOfSize) : 0.0;
    // All at one place.
    if (same == 0.0)
        return std::vector<int>(count, 0);
    return weldPoints(points, count, same);
}

std::vector<int> weldPoints(const GfVec3f* points, size_t count, double same)
{
    std::vector<int> weld(count);
    // None is a number.
    if (!(same > 0.0) || !std::isfinite(same))
    {
        for (size_t i = 0; i < count; ++i)
            weld[i] = int(i);
        return weld;
    }

    const double width = same * kCellWidth;
    // The last point in each cell that is the first at its place, and for each of these the one before.
    CellTable lastIn(count);
    std::vector<int> before(count, -1);
    for (size_t i = 0; i < count; ++i)
    {
        const GfVec3d p(points[i]);
        Cell low, high;
        for (size_t axis = 0; axis < 3; ++axis)
        {
            low[axis] = int64_t(std::floor((p[axis] - same) / width));
            high[axis] = int64_t(std::floor((p[axis] + same) / width));
        }
        int first = int(i);
        for (int64_t x = low[0]; x <= high[0]; ++x)
            for (int64_t y = low[1]; y <= high[1]; ++y)
                for (int64_t z = low[2]; z <= high[2]; ++z)
                    for (int j = lastIn.find({x, y, z}); j >= 0; j = before[size_t(j)])
                        if (j < first && (GfVec3d(points[j]) - p).GetLengthSq() <= same * same)
                            first = j;
        weld[i] = first;
        if (first != int(i))
            continue;
        Cell cell;
        for (size_t axis = 0; axis < 3; ++axis)
            cell[axis] = int64_t(std::floor(p[axis] / width));
        int& last = lastIn[cell];
        before[i] = last;
        last = int(i);
    }
    return weld;
}

namespace {

const std::shared_ptr<const Geometry>& noGeometry()
{
    static const std::shared_ptr<const Geometry> none = std::make_shared<const Geometry>();
    return none;
}

}  // namespace

Mesh::Mesh() : _geometry(noGeometry()) {}

void Mesh::build(const MeshInput& input)
{
    _surface = nullptr;
    _geometry = std::make_shared<const Geometry>(input);
}

void Mesh::setGeometry(std::shared_ptr<const Geometry> geometry)
{
    _surface = nullptr;
    _level = -1;
    _geometry = geometry ? std::move(geometry) : noGeometry();
}

void Mesh::setSurface(std::shared_ptr<const Surface> surface)
{
    _surface = std::move(surface);
    _level = -1;
}

bool Mesh::needsLevel(int level, double tolerance) const
{
    return _surface && (level != _level || (level > 0 && _surface->adapts() && tolerance != _tolerance));
}

void Mesh::refine(int level, double tolerance)
{
    _level = level;
    _tolerance = tolerance;
    _geometry = std::make_shared<const Geometry>(_surface->tessellate(level, tolerance));
}

Geometry::Geometry(const MeshInput& input)
{
    static std::atomic<uint64_t> versions{0};
    _version = ++versions;
    _absentCoordinates = input.absentCoordinates;
    std::vector<const std::vector<GfVec2f>*> ofTriangles;  // those of the input, for each of these
    for (const TextureCoordinates& coordinates : input.coordinates)
        if (coordinates.corners.size() == input.triangles.size() * 3)
        {
            _coordinates.push_back({coordinates.name, {}, {}});
            ofTriangles.push_back(&coordinates.corners);
        }

    // Points at one place become the first of them.
    const size_t pointCount = input.points.size();
    const GfVec3f* points = input.points.cdata();
    _points.assign(points, points + pointCount);
    _extent = GfVec3d(0.0);
    _bounds = GfRange3d();
    for (const GfVec3f& p : _points)
        _bounds.UnionWith(GfVec3d(p));
    for (const GfVec3f& p : _points)
        for (int i = 0; i < 3; ++i)
            _extent[i] = std::max(_extent[i], double(std::abs(p[i])));
    const std::vector<int> weld = weldPoints(points, pointCount);

    int polygonCount = 0;
    std::vector<int> polygons;  // of each triangle that is kept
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
        const int polygon = t < input.trianglePolygons.size() ? input.trianglePolygons[t] : face;
        polygonCount = std::max(polygonCount, polygon + 1);
        polygons.push_back(polygon);
        _triangles.push_back(triangle);
        _triangleFaces.push_back(face);
        for (size_t i = 0; i < _coordinates.size(); ++i)
        {
            const auto first = ofTriangles[i]->begin() + std::ptrdiff_t(3 * t);
            _coordinates[i].corners.insert(_coordinates[i].corners.end(), first, first + 3);
        }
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

    // The normals of whole polygons, by area, so that a bent quad has one angle to its neighbour.
    std::vector<GfVec3d> polygonNormals(size_t(polygonCount), GfVec3d(0.0));
    for (size_t t = 0; t < _triangles.size(); ++t)
    {
        const GfVec3i& v = _triangles[t];
        const GfVec3d p0(_points[v[0]]), p1(_points[v[1]]), p2(_points[v[2]]);
        polygonNormals[size_t(polygons[t])] += GfCross(p1 - p0, p2 - p0);
    }
    for (GfVec3d& normal : polygonNormals)
        normal.Normalize();

    sortHalves(&halves, pointCount);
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
            const int polygon0 = polygons[size_t(first.tri)], polygon1 = polygons[size_t(second.tri)];
            if (end - begin > 2)
                edge.kinds |= kEdgeNonManifold;
            else if (polygon0 == polygon1)
                edge.kinds |= kEdgeInterior;
            else
            {
                const double cosAngle = GfDot(polygonNormals[size_t(polygon0)], polygonNormals[size_t(polygon1)]);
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

    _sortedEdges = _edges.size();
    _markPairs(input.sharpPairs.data(), input.sharpPairs.size() / 2, weld, kEdgeSharp);
    _markPairs(input.conditionalPairs.cdata(), input.conditionalPairs.size() / 2, weld, kEdgeConditional);
    _markPairs(input.suppressedPairs.cdata(), input.suppressedPairs.size() / 2, weld, kEdgeSuppressed);
    // Last: it may add edges.
    _markPairs(input.forcedPairs.cdata(), input.forcedPairs.size() / 2, weld, kEdgeForced);

    if (input.normals.size() == pointCount && pointCount > 0)
    {
        _normals = input.normals;
        // Points of a seam have a normal only if they agree on it.
        for (size_t i = 0; i < pointCount; ++i)
            if (const size_t first = size_t(weld[i]); first != i && GfDot(_normals[i], _normals[first]) < kSameNormal)
                _normals[first] = GfVec3f(0.0f);
        _triangleEdges.assign(_triangles.size(), GfVec3i(-1));
        for (size_t e = 0; e < _sortedEdges; ++e)
            for (const int tri : _edges[e].tri)
                if (tri >= 0 && !(_edges[e].kinds & kEdgeNonManifold))
                {
                    GfVec3i& edges = _triangleEdges[size_t(tri)];
                    edges[edges[0] < 0 ? 0 : edges[1] < 0 ? 1 : 2] = int(e);
                }
    }

    // They have grown one by one, and stay as long as any mesh has them.
    _triangles.shrink_to_fit();
    _triangleFaces.shrink_to_fit();
    for (TextureCoordinates& coordinates : _coordinates)
        coordinates.corners.shrink_to_fit();
    _triangleNormals.shrink_to_fit();
    _edges.shrink_to_fit();
}

const std::vector<GfVec3f>& Geometry::cornerNormals() const
{
    std::call_once(_hasCornerNormals, [this] { _cornerNormals = _makeCornerNormals(); });
    return _cornerNormals;
}

std::vector<GfVec3f> Geometry::_makeCornerNormals() const
{
    // The triangles around each point: those of point p are from firsts[p] to firsts[p + 1].
    std::vector<int> firsts(_points.size() + 1, 0), around(_triangles.size() * 3);
    for (const GfVec3i& triangle : _triangles)
        for (int i = 0; i < 3; ++i)
            ++firsts[size_t(triangle[i]) + 1];
    for (size_t p = 0; p < _points.size(); ++p)
        firsts[p + 1] += firsts[p];
    std::vector<int> next(firsts.begin(), firsts.end() - 1);
    std::vector<double> areas(_triangles.size());
    for (size_t t = 0; t < _triangles.size(); ++t)
    {
        const GfVec3i& triangle = _triangles[t];
        const GfVec3d a(_points[size_t(triangle[0])]), b(_points[size_t(triangle[1])]), c(_points[size_t(triangle[2])]);
        areas[t] = GfCross(b - a, c - a).GetLength();
        for (int i = 0; i < 3; ++i)
            around[size_t(next[size_t(triangle[i])]++)] = int(t);
    }
    std::vector<GfVec3f> normals(_triangles.size() * 3);
    WorkParallelForN(_triangles.size(), [&](size_t begin, size_t end) {
        for (size_t t = begin; t < end; ++t)
            for (int i = 0; i < 3; ++i)
            {
                const size_t point = size_t(_triangles[t][i]);
                const GfVec3d& own = _triangleNormals[t];
                GfVec3d normal(0.0);
                if (!_normals.empty())
                    normal = GfVec3d(_normals[point]);
                if (normal == GfVec3d(0.0) && firsts[point + 1] - firsts[point] <= kMostAround)
                    for (int k = firsts[point]; k < firsts[point + 1]; ++k)
                        if (const size_t other = size_t(around[size_t(k)]); GfDot(own, _triangleNormals[other]) > kRound)
                            normal += _triangleNormals[other] * areas[other];
                const double length = normal.GetLength();
                normals[t * 3 + size_t(i)] = GfVec3f(length > 0.0 ? normal / length : own);
            }
    });
    return normals;
}

const GfVec2f* Geometry::findCoordinates(const TfToken& name) const
{
    for (const TextureCoordinates& coordinates : _coordinates)
        if (coordinates.name == name && !coordinates.corners.empty())
            return coordinates.corners.data();
    return nullptr;
}

bool Geometry::lacksCoordinates(const TfToken& name) const
{
    return std::find(_absentCoordinates.begin(), _absentCoordinates.end(), name) != _absentCoordinates.end();
}

int Geometry::findEdge(int a, int b) const
{
    const std::pair<int, int> key(std::min(a, b), std::max(a, b));
    const auto last = _edges.begin() + std::ptrdiff_t(_sortedEdges);
    const auto found = std::lower_bound(_edges.begin(), last, key, pairLess);
    return found != last && found->a == key.first && found->b == key.second ? int(found - _edges.begin()) : -1;
}

void Geometry::_markPairs(const int* pairs, size_t count, const std::vector<int>& weld, uint32_t kind)
{
    for (size_t i = 0; i < count; ++i)
    {
        int a = pairs[2 * i], b = pairs[2 * i + 1];
        if (a < 0 || b < 0 || size_t(a) >= weld.size() || size_t(b) >= weld.size())
            continue;
        a = weld[size_t(a)];
        b = weld[size_t(b)];
        if (a == b)
            continue;
        const int found = findEdge(a, b);
        if (found >= 0)
            _edges[size_t(found)].kinds |= kind;
        else if (kind == kEdgeForced)
        {
            // Two points that no face joins, such as a line drawn across a flat surface.
            Edge edge;
            edge.a = std::min(a, b);
            edge.b = std::max(a, b);
            edge.kinds = kind;
            _edges.push_back(edge);
        }
    }
}

}  // namespace usdcc_npr
