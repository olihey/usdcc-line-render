#include "core/subdivision.h"

#include <opensubdiv/far/primvarRefiner.h>
#include <opensubdiv/far/topologyDescriptor.h>
#include <opensubdiv/far/topologyRefiner.h>
#include <opensubdiv/far/topologyRefinerFactory.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

using namespace pxr;
namespace Far = OpenSubdiv::Far;

namespace ulr {

namespace {

constexpr int kFinestLevel = 6;
// So many levels are measured for their error. That of the others follows from it.
constexpr int kMeasuredLevels = 2;
// Triangles beyond which a mesh is not refined further, however large it is in the picture.
constexpr double kMostTriangles = 4e6;
// An edge or a point this sharp stays so on every level.
constexpr float kInfinitelySharp = 10.0f;

// In doubles: a refined point is the same whichever of two meshes that meet there it comes from, and
// still is after rounding it to floats.
struct Point
{
    GfVec3d p{0.0};

    void Clear(void* = nullptr) { p = GfVec3d(0.0); }
    void AddWithWeight(const Point& other, double weight) { p += other.p * weight; }
};

// How far the triangles between the limits of a level's points may be from the surface.
double errorOf(const Far::TopologyLevel& level, const std::vector<Point>& points)
{
    const auto at = [&](int v) -> const GfVec3d& { return points[size_t(v)].p; };
    const auto across = [&](int edge, int v) {
        const Far::ConstIndexArray ends = level.GetEdgeVertices(edge);
        return ends[0] == v ? ends[1] : ends[0];
    };
    std::vector<GfVec3d> normals(points.size(), GfVec3d(0.0));
    for (int face = 0; face < level.GetNumFaces(); ++face)
    {
        const Far::ConstIndexArray v = level.GetFaceVertices(face);
        const GfVec3d normal = v.size() == 4 ? GfCross(at(v[2]) - at(v[0]), at(v[3]) - at(v[1]))
                                             : GfCross(at(v[1]) - at(v[0]), at(v[2]) - at(v[0]));
        for (int i = 0; i < v.size(); ++i)
            normals[size_t(v[i])] += normal;
    }
    for (GfVec3d& normal : normals)
        normal.Normalize();

    double bend = 0.0, twist = 0.0;
    for (int v = 0; v < level.GetNumVertices(); ++v)
    {
        const Far::ConstIndexArray edges = level.GetVertexEdges(v);
        const int count = edges.size();
        if (count < 2 || level.IsVertexInfSharp(v))
            continue;
        // A border or a crease is a curve of its own.
        int sharp[2], sharpCount = 0;
        for (int i = 0; i < count; ++i)
            if (level.IsEdgeBoundary(edges[i]) || level.IsEdgeInfSharp(edges[i]))
            {
                if (sharpCount < 2)
                    sharp[sharpCount] = across(edges[i], v);
                ++sharpCount;
            }
        if (sharpCount > 2)
            continue;
        if (sharpCount == 2)
        {
            const GfVec3d along = (at(sharp[1]) - at(sharp[0])).GetNormalized();
            const GfVec3d second = at(sharp[0]) + at(sharp[1]) - 2.0 * at(v);
            bend = std::max(bend, (second - along * GfDot(second, along)).GetLength());
            continue;
        }
        // Each edge with the one opposite, or with both that are nearly so.
        for (int i = 0; i < count; ++i)
        {
            const int a = across(edges[i], v), b = across(edges[(i + count / 2) % count], v);
            const GfVec3d second = at(a) + at(b) - 2.0 * at(v);
            // Between two points it counts for both, and the surface may have turned by then.
            for (const int point : {v, a, b})
                bend = std::max(bend, std::abs(GfDot(second, normals[size_t(point)])));
        }
    }
    // Two triangles for a quad that is not flat.
    for (int face = 0; face < level.GetNumFaces(); ++face)
    {
        const Far::ConstIndexArray v = level.GetFaceVertices(face);
        if (v.size() != 4)
            continue;
        const GfVec3d normal = GfCross(at(v[2]) - at(v[0]), at(v[3]) - at(v[1])).GetNormalized();
        twist = std::max(twist, std::abs(GfDot(at(v[0]) - at(v[1]) + at(v[2]) - at(v[3]), normal)));
    }
    return bend / 4.0 + twist / 4.0;
}

std::vector<int> join(const VtIntArray& pairs) { return std::vector<int>(pairs.cbegin(), pairs.cend()); }

}  // namespace

std::shared_ptr<SubdivisionTopology> SubdivisionTopology::create(const PxOsdMeshTopology& topology,
                                                                const MeshInput& cage)
{
    const VtIntArray counts = topology.GetFaceVertexCounts();
    if (counts.empty() || std::any_of(counts.cbegin(), counts.cend(), [](int count) { return count < 3; }))
        return nullptr;
    auto result = std::make_shared<SubdivisionTopology>();
    result->_refiner = PxOsdRefinerFactory::Create(topology);
    if (!result->_refiner)
        return nullptr;
    const Far::TopologyLevel& base = result->_refiner->GetLevel(0);
    if (size_t(base.GetNumVertices()) > cage.points.size() || base.GetNumFaces() == 0)
        return nullptr;
    result->_faces = base.GetNumFaces();

    // A face with n sides becomes n quads.
    double triangles = 2.0 * base.GetNumFaceVertices();
    for (; result->_finestLevel < kFinestLevel && triangles <= kMostTriangles; triangles *= 4.0)
        ++result->_finestLevel;

    // A pair stands for every edge between its two places: a mesh may be split there.
    const std::vector<int> weld = weldPoints(cage.points.cdata(), cage.points.size());
    std::map<std::pair<int, int>, std::vector<int>> edgesAt;
    const std::array<std::vector<int>, kMarks> pairs = {cage.sharpPairs, join(cage.forcedPairs),
                                                       join(cage.conditionalPairs), join(cage.suppressedPairs)};
    if (std::any_of(pairs.begin(), pairs.end(), [](const std::vector<int>& list) { return !list.empty(); }))
        for (int edge = 0; edge < base.GetNumEdges(); ++edge)
        {
            const Far::ConstIndexArray ends = base.GetEdgeVertices(edge);
            edgesAt[std::minmax({weld[size_t(ends[0])], weld[size_t(ends[1])]})].push_back(edge);
        }
    for (int mark = 0; mark < kMarks; ++mark)
        for (size_t i = 0; i + 1 < pairs[size_t(mark)].size(); i += 2)
        {
            const int a = pairs[size_t(mark)][i], b = pairs[size_t(mark)][i + 1];
            if (a < 0 || b < 0 || size_t(a) >= weld.size() || size_t(b) >= weld.size())
                continue;
            const auto found = edgesAt.find(std::minmax({weld[size_t(a)], weld[size_t(b)]}));
            if (found != edgesAt.end())
            {
                std::vector<int>& marked = result->_markedEdges[size_t(mark)];
                marked.insert(marked.end(), found->second.begin(), found->second.end());
            }
            else if (mark == 1 && a < base.GetNumVertices() && b < base.GetNumVertices())
                result->_straightPairs.insert(result->_straightPairs.end(), {a, b});
        }
    return result;
}

const SubdivisionTopology::Level& SubdivisionTopology::_refine(int level)
{
    if (_level.level == level)
        return _level;
    _refiner->Unrefine();
    Far::TopologyRefiner::UniformOptions options(level);
    options.fullTopologyInLastLevel = true;
    _refiner->RefineUniform(options);

    // What came from which part of the cage, from one level to the next.
    std::vector<int> faces(static_cast<size_t>(_faces));
    for (size_t i = 0; i < faces.size(); ++i)
        faces[i] = int(i);
    std::array<std::vector<int>, kMarks> marked = _markedEdges;
    std::vector<int> straight = _straightPairs;
    for (int l = 0; l < level; ++l)
    {
        const Far::TopologyLevel& parent = _refiner->GetLevel(l);
        std::vector<int> childFaces(size_t(_refiner->GetLevel(l + 1).GetNumFaces()), -1);
        for (int face = 0; face < parent.GetNumFaces(); ++face)
        {
            const Far::ConstIndexArray children = parent.GetFaceChildFaces(face);
            for (int i = 0; i < children.size(); ++i)
                if (children[i] >= 0)
                    childFaces[size_t(children[i])] = parent.IsFaceHole(face) ? -1 : faces[size_t(face)];
        }
        faces = std::move(childFaces);
        for (std::vector<int>& edges : marked)
        {
            std::vector<int> childEdges;
            for (const int edge : edges)
            {
                const Far::ConstIndexArray children = parent.GetEdgeChildEdges(edge);
                for (int i = 0; i < children.size(); ++i)
                    if (children[i] >= 0)
                        childEdges.push_back(children[i]);
            }
            edges = std::move(childEdges);
        }
        for (int& vertex : straight)
            vertex = parent.GetVertexChildVertex(vertex);
    }

    _level = Level();
    _level.level = level;
    const Far::TopologyLevel& finest = _refiner->GetLevel(level);
    _level.triangles.reserve(size_t(finest.GetNumFaceVertices() - 2 * finest.GetNumFaces()));
    for (int face = 0; face < finest.GetNumFaces(); ++face)
    {
        if (faces[size_t(face)] < 0)
            continue;
        const Far::ConstIndexArray corners = finest.GetFaceVertices(face);
        for (int i = 2; i < corners.size(); ++i)
        {
            _level.triangles.push_back(GfVec3i(corners[0], corners[i - 1], corners[i]));
            _level.triangleFaces.push_back(faces[size_t(face)]);
            _level.trianglePolygons.push_back(face);
        }
    }
    for (size_t mark = 0; mark < marked.size(); ++mark)
        for (const int edge : marked[mark])
        {
            const Far::ConstIndexArray ends = finest.GetEdgeVertices(edge);
            _level.pairs[mark].push_back(ends[0]);
            _level.pairs[mark].push_back(ends[1]);
        }
    _level.pairs[1].insert(_level.pairs[1].end(), straight.begin(), straight.end());
    return _level;
}

Subdivision::Subdivision(std::shared_ptr<SubdivisionTopology> topology, const MeshInput& cage)
    : _topology(std::move(topology)), _cage(cage)
{
    ++_topology->_shapes;
    const GfVec3f* const points = _cage.points.cdata();
    const Far::TopologyLevel& base = _topology->_refiner->GetLevel(0);
    for (int v = 0; v < base.GetNumVertices(); ++v)
    {
        const GfVec3d center(points[v]);
        _bounds.UnionWith(center);
        if (base.GetVertexSharpness(v) >= kInfinitelySharp)
            continue;
        // Each edge with the one opposite, or with both that are nearly so. OpenSubdiv has them in
        // their order around the point.
        const Far::ConstIndexArray edges = base.GetVertexEdges(v);
        const int count = edges.size();
        const auto neighbor = [&](int i) {
            const Far::ConstIndexArray ends = base.GetEdgeVertices(edges[i % count]);
            return GfVec3d(points[ends[0] == v ? ends[1] : ends[0]]);
        };
        if (count < 2)
            continue;
        if (base.IsVertexBoundary(v))
            _bend = std::max(_bend, (neighbor(0) + neighbor(count - 1) - 2.0 * center).GetLength());
        else
            for (int i = 0; i < count; ++i)
                _bend = std::max(_bend, (neighbor(i) + neighbor(i + count / 2) - 2.0 * center).GetLength());
    }
}

const Far::TopologyRefiner& SubdivisionTopology::_coarse()
{
    if (!_coarseRefiner)
    {
        _coarseRefiner.reset(Far::TopologyRefinerFactory<Far::TopologyDescriptor>::Create(*_refiner));
        Far::TopologyRefiner::UniformOptions options(std::min(kMeasuredLevels, _finestLevel));
        options.fullTopologyInLastLevel = true;
        _coarseRefiner->RefineUniform(options);
    }
    return *_coarseRefiner;
}

void SubdivisionTopology::_release()
{
    if (_shapes > 1)
        return;
    _coarseRefiner.reset();
    _refiner->Unrefine();
    _level = Level();
}

// For a cubic B-spline, which the surface is wherever its cage is regular: a chord over a piece of
// length h is off by at most h * h / 8 of the second derivative, and that is a mean of the second
// differences of the control points. A quad bends in two directions, so by twice that. The cage itself
// is off by another 1/6 in each.
//
// Points that are only further apart on one side than on the other have a second difference too, along
// the surface, and the triangles are no further from it for that. So the levels but the cage are
// measured, by what points away from the surface.
double Subdivision::error(int level) const
{
    if (level == 0)
        return _bend * (1.0 / 3.0 + 1.0 / 4.0);
    if (_measured.empty())
        _measure();
    const int last = std::min(level, int(_measured.size()));
    return last == 0 ? 0.0 : _measured[size_t(last - 1)] * std::pow(0.25, level - last);
}

void Subdivision::_measure() const
{
    const Far::TopologyRefiner& refiner = _topology->_coarse();
    const Far::PrimvarRefinerReal<double> interpolate(refiner);
    std::vector<Point> points(size_t(refiner.GetLevel(0).GetNumVertices()));
    for (size_t i = 0; i < points.size(); ++i)
        points[i].p = GfVec3d(_cage.points.cdata()[i]);
    for (int l = 1; l <= refiner.GetMaxLevel(); ++l)
    {
        const Far::TopologyLevel& level = refiner.GetLevel(l);
        std::vector<Point> next(size_t(level.GetNumVertices()));
        interpolate.Interpolate(l, points, next);
        points = std::move(next);
        _measured.push_back(errorOf(level, points));
    }
    _topology->_release();
}

MeshInput Subdivision::tessellate(int level) const
{
    if (level == 0)
        return _cage;
    const SubdivisionTopology::Level& refined = _topology->_refine(level);
    const Far::TopologyRefiner& refiner = *_topology->_refiner;
    const Far::PrimvarRefinerReal<double> interpolate(refiner);

    std::vector<Point> points(size_t(refiner.GetLevel(0).GetNumVertices()));
    for (size_t i = 0; i < points.size(); ++i)
        points[i].p = GfVec3d(_cage.points.cdata()[i]);
    for (int l = 1; l <= level; ++l)
    {
        std::vector<Point> next(size_t(refiner.GetLevel(l).GetNumVertices()));
        interpolate.Interpolate(l, points, next);
        points = std::move(next);
    }
    std::vector<Point> onSurface(points.size());
    interpolate.Limit(points, onSurface);

    MeshInput result;
    result.points.resize(onSurface.size());
    GfVec3f* const out = result.points.data();
    for (size_t i = 0; i < onSurface.size(); ++i)
        out[i] = GfVec3f(onSurface[i].p);
    result.triangles = refined.triangles;
    result.triangleFaces = refined.triangleFaces;
    result.trianglePolygons = refined.trianglePolygons;
    result.faceParts = _cage.faceParts;
    result.sharpPairs = refined.pairs[0];
    result.forcedPairs = VtIntArray(refined.pairs[1].begin(), refined.pairs[1].end());
    result.conditionalPairs = VtIntArray(refined.pairs[2].begin(), refined.pairs[2].end());
    result.suppressedPairs = VtIntArray(refined.pairs[3].begin(), refined.pairs[3].end());
    result.smooth = true;
    _topology->_release();
    return result;
}

}  // namespace ulr
