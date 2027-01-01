#include "core/subdivision.h"

#include "core/blocks.h"
#include "core/refinement.h"

#include <opensubdiv/far/topologyDescriptor.h>
#include <opensubdiv/far/topologyRefiner.h>
#include <opensubdiv/far/topologyRefinerFactory.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <memory>
#include <numeric>
#include <tuple>
#include <utility>

using namespace pxr;
namespace Far = OpenSubdiv::Far;

namespace usdcc_npr {

namespace {

constexpr int kFinestLevel = 6;
// So many levels are measured for their error. That of the others follows from it.
constexpr int kMeasuredLevels = 2;
// Triangles beyond which a mesh is not refined further, however large it is in the picture.
constexpr double kMostTriangles = 4e6;
// How many times nearer to the surface the triangles are where it is a saddle. An outline can only end in
// the middle of a surface there. It does so where one looks along the surface, and there a small error of
// the triangles moves its end by many times as much.
constexpr double kNearerAtSaddles = 4.0;
// An edge or a point this sharp stays so on every level.
constexpr float kInfinitelySharp = 10.0f;

// In doubles: a refined point is the same whichever of two meshes that meet there it comes from, and
// still is after rounding it to floats.
// How far the triangles between the limits of a level's points may be from the surface: all of them, and
// those of each face. A face that is a saddle counts as further off, so that it becomes finer than others.
// That is not in the error of them all: no level is added for it, as that is work for the whole mesh.
double errorOf(const Far::TopologyLevel& level, const GfVec3d* points, std::vector<double>* ofFaces)
{
    const size_t pointCount = size_t(level.GetNumVertices());
    const auto at = [&](int v) -> const GfVec3d& { return points[v]; };
    const auto across = [&](int edge, int v) {
        const Far::ConstIndexArray ends = level.GetEdgeVertices(edge);
        return ends[0] == v ? ends[1] : ends[0];
    };
    std::vector<GfVec3d> normals(pointCount, GfVec3d(0.0));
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

    double mostBend = 0.0, mostTwist = 0.0;
    std::vector<double> bends(pointCount, 0.0);
    for (int v = 0; v < level.GetNumVertices(); ++v)
    {
        double& bend = bends[size_t(v)];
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
    ofFaces->assign(size_t(level.GetNumFaces()), 0.0);
    for (int face = 0; face < level.GetNumFaces(); ++face)
    {
        const Far::ConstIndexArray v = level.GetFaceVertices(face);
        const bool isQuad = v.size() == 4;
        // What crosses the face both ways, for its points and for their normals.
        const auto cross = [&](const auto& of) {
            return GfCross(of(v[isQuad ? 2 : 1]) - of(v[0]), of(v[isQuad ? 3 : 2]) - of(v[isQuad ? 1 : 0]));
        };
        const GfVec3d normal = cross(at).GetNormalized();
        double bend = 0.0, twist = 0.0;
        for (int i = 0; i < v.size(); ++i)
            bend = std::max(bend, bends[size_t(v[i])]);
        // Two triangles for a quad that is not flat.
        if (isQuad)
            twist = std::abs(GfDot(at(v[0]) - at(v[1]) + at(v[2]) - at(v[3]), normal));
        // On a saddle the normals go around the other way than the points they belong to.
        const bool isSaddle = GfDot(cross([&](int p) { return normals[size_t(p)]; }), normal) < 0.0;
        (*ofFaces)[size_t(face)] = (bend / 4.0 + twist / 4.0) * (isSaddle ? kNearerAtSaddles : 1.0);
        mostBend = std::max(mostBend, bend);
        mostTwist = std::max(mostTwist, twist);
    }
    return mostBend / 4.0 + mostTwist / 4.0;
}

// The half of an edge, on the next level, at one of its two ends.
int halfOf(const Far::TopologyLevel& level, const Far::TopologyLevel& next, int edge, int end)
{
    const int point = level.GetVertexChildVertex(level.GetEdgeVertices(edge)[end]);
    const Far::ConstIndexArray halves = level.GetEdgeChildEdges(edge);
    const Far::ConstIndexArray ends = next.GetEdgeVertices(halves[0]);
    return ends[0] == point || ends[1] == point ? halves[0] : halves[1];
}

// Numbers the points of some triangles and then of some pairs in the order in which they first come, and puts the
// numbers in their place. Returns the points by these. `count` is that of all points.
template <class Pairs>
std::vector<int> numberPoints(size_t count, std::vector<GfVec3i>* triangles, Pairs* pairs)
{
    constexpr size_t kPointsPerBlock = 65536, kTrianglesPerBlock = 8192;
    constexpr int kNever = std::numeric_limits<int>::max();
    const auto cornerAt = [&](size_t i) -> int& { return (*triangles)[i / 3][int(i % 3)]; };
    // Where each point comes first among the corners of the triangles, and later its number.
    const std::unique_ptr<std::atomic<int>[]> firsts = roomFor<std::atomic<int>>(count);
    forBlocks(count, kPointsPerBlock, [&](size_t, size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i)
            firsts[i].store(kNever, std::memory_order_relaxed);
    });
    const size_t blocks = blockCount(triangles->size(), kTrianglesPerBlock);
    forBlocks(triangles->size(), kTrianglesPerBlock, [&](size_t, size_t begin, size_t end) {
        for (size_t i = 3 * begin; i < 3 * end; ++i)
        {
            std::atomic<int>& first = firsts[size_t(cornerAt(i))];
            int before = first.load(std::memory_order_relaxed);
            while (int(i) < before && !first.compare_exchange_weak(before, int(i), std::memory_order_relaxed))
                ;
        }
    });
    std::vector<std::vector<int>> found(blocks);  // the points that come first in each block
    forBlocks(triangles->size(), kTrianglesPerBlock, [&](size_t block, size_t begin, size_t end) {
        for (size_t i = 3 * begin; i < 3 * end; ++i)
            if (firsts[size_t(cornerAt(i))].load(std::memory_order_relaxed) == int(i))
                found[block].push_back(cornerAt(i));
    });
    const std::vector<size_t> starts = startsOf(blocks, [&](size_t block) { return found[block].size(); });
    std::vector<int> used;
    joinBlocks(blocks, [&](size_t block) -> const auto& { return found[block]; }, &used);
    forBlocks(blocks, 1, [&](size_t block, size_t, size_t) {
        for (size_t i = 0; i < found[block].size(); ++i)
            firsts[size_t(found[block][i])].store(int(starts[block] + i), std::memory_order_relaxed);
    });
    forBlocks(triangles->size(), kTrianglesPerBlock, [&](size_t, size_t begin, size_t end) {
        for (size_t i = 3 * begin; i < 3 * end; ++i)
            cornerAt(i) = firsts[size_t(cornerAt(i))].load(std::memory_order_relaxed);
    });
    for (std::vector<int>& list : *pairs)
        for (int& point : list)
        {
            std::atomic<int>& number = firsts[size_t(point)];
            if (number.load(std::memory_order_relaxed) == kNever)
            {
                number.store(int(used.size()), std::memory_order_relaxed);
                used.push_back(point);
            }
            point = number.load(std::memory_order_relaxed);
        }
    return used;
}

// Triangles of different levels that fit together. A face is as fine as it has to be. Where two faces
// meet, both have the points of the finer one, so there is no gap between them.
class Patchwork
{
public:
    // `finest` and `twins` as in SubdivisionTopology::Level.
    template <class Twins>
    Patchwork(const Far::TopologyRefiner& refiner, int level, const std::vector<std::vector<int>>& finest,
              const Twins& twins, const std::vector<std::vector<double>>& errors, double tolerance)
        : _refiner(refiner), _last(level), _finest(finest), _splits(size_t(level))
    {
        std::vector<Face> open, next;
        for (int face = 0; face < refiner.GetLevel(0).GetNumFaces(); ++face)
            open.push_back({0, face, face, HUGE_VAL});
        for (int l = 0; l <= level; ++l, open.swap(next))
        {
            next.clear();
            const Far::TopologyLevel& here = refiner.GetLevel(l);
            if (l < level)
                _splits[size_t(l)].assign(size_t(here.GetNumEdges()), 0);
            for (Face face : open)
            {
                // The levels that are not measured follow from the last one that is.
                face.error = size_t(l) < errors.size() ? errors[size_t(l)][size_t(face.index)] : 0.25 * face.error;
                // The cage may have faces with any number of sides.
                const bool isPlain = l > 0 || here.GetFaceVertices(face.index).size() <= 4;
                if (l == level || (face.error <= tolerance && isPlain))
                {
                    _faces.push_back(face);
                    continue;
                }
                const Far::ConstIndexArray edges = here.GetFaceEdges(face.index);
                for (int i = 0; i < edges.size(); ++i)
                    _splits[size_t(l)][size_t(edges[i])] = 1;
                const Far::ConstIndexArray children = here.GetFaceChildFaces(face.index);
                for (int i = 0; i < children.size(); ++i)
                    next.push_back({l + 1, children[i], face.ofCage, face.error});
            }
            if (l == level)
                break;
            // What one of the edges at a place needs, all of them do.
            std::vector<char>& split = _splits[size_t(l)];
            for (const auto& twin : twins[size_t(l)])
                split[size_t(twin.other)] |= split[size_t(twin.edge)];
            for (const auto& twin : twins[size_t(l)])
                split[size_t(twin.edge)] |= split[size_t(twin.other)];
        }
    }

    // All triangles, with points of the last level. `coordinates` come with those of the faces of the cage and get
    // those of the triangles. Within a face of the cage they change evenly.
    void triangulate(std::vector<GfVec3i>* triangles, std::vector<int>* faces, std::vector<int>* polygons,
                     std::vector<TextureCoordinates>* coordinates) const
    {
        const Far::TopologyLevel& cage = _refiner.GetLevel(0);
        std::vector<std::vector<GfVec2d>> all;  // for each of the coordinates, those of all faces that stay whole
        for (const TextureCoordinates& set : *coordinates)
            all.push_back(_spread(set.faceCorners));
        std::vector<size_t> starts;  // of each face in these
        for (size_t polygon = 0, start = 0; polygon < _faces.size() && !all.empty(); ++polygon)
        {
            starts.push_back(start);
            start += size_t(_refiner.GetLevel(_faces[polygon].level).GetFaceVertices(_faces[polygon].index).size());
        }
        std::vector<Part> parts(blockCount(_faces.size(), kFacesPerBlock));
        forBlocks(_faces.size(), kFacesPerBlock, [&](size_t block, size_t begin, size_t end) {
            parts[block].corners.resize(all.size());
            for (size_t polygon = begin; polygon < end; ++polygon)
                if (!cage.IsFaceHole(_faces[polygon].ofCage))
                    _triangulate(polygon, all, starts, &parts[block]);
        });
        joinBlocks(parts.size(), [&](size_t i) -> const auto& { return parts[i].triangles; }, triangles);
        joinBlocks(parts.size(), [&](size_t i) -> const auto& { return parts[i].faces; }, faces);
        joinBlocks(parts.size(), [&](size_t i) -> const auto& { return parts[i].polygons; }, polygons);
        for (size_t set = 0; set < all.size(); ++set)
            joinBlocks(parts.size(), [&](size_t i) -> const auto& { return parts[i].corners[set]; },
                       &(*coordinates)[set].corners);
    }

    // The points along an edge of a level, from one of its ends to the other. `places` get which part of the way each
    // is at, if it is not null.
    void follow(int level, int edge, int from, std::vector<int>* points, std::vector<double>* places = nullptr) const
    {
        if (places)
            places->push_back(0.0);
        points->push_back(_finest[size_t(level)][size_t(from)]);
        const Far::ConstIndexArray ends = _refiner.GetLevel(level).GetEdgeVertices(edge);
        const int start = ends[0] == from ? 0 : 1;
        _addMiddles(level, edge, start, 0.0, 1.0, points, places);
        if (places)
            places->push_back(1.0);
        points->push_back(_finest[size_t(level)][size_t(ends[1 - start])]);
    }

private:
    static constexpr size_t kFacesPerBlock = 1024;

    struct Face
    {
        int level, index, ofCage;
        double error;
    };
    // Points in a row.
    struct Side
    {
        const int* points;
        size_t count;
    };

    // The triangles of some faces, and their coordinates for each set of these.
    struct Part
    {
        std::vector<GfVec3i> triangles;
        std::vector<int> faces, polygons;
        std::vector<std::vector<GfVec2f>> corners;
        // Room for one face after the other: the points along its sides, how far along they are, and all of its
        // points with their coordinates.
        std::vector<int> sides[4];
        std::vector<double> places[4];
        std::vector<std::pair<int, GfVec2d>> known;
    };

    // Adds those of a face that stays whole. `all` and `starts` as in triangulate().
    void _triangulate(size_t polygon, const std::vector<std::vector<GfVec2d>>& all, const std::vector<size_t>& starts,
                      Part* part) const
    {
        std::vector<GfVec3i>* const triangles = &part->triangles;
        auto& sides = part->sides;
        auto& places = part->places;
        auto& known = part->known;
        const Face& face = _faces[polygon];
        const Far::TopologyLevel& level = _refiner.GetLevel(face.level);
        const Far::ConstIndexArray corners = level.GetFaceVertices(face.index);
        const Far::ConstIndexArray edges = level.GetFaceEdges(face.index);
        const int count = corners.size();
        bool isWhole = true;
        for (int i = 0; i < count; ++i)
        {
            sides[i].clear();
            places[i].clear();
            follow(face.level, edges[i], corners[i], &sides[i], all.empty() ? nullptr : &places[i]);
            isWhole = isWhole && sides[i].size() == 2;
        }
        const auto side = [&](int i) { return Side{sides[i].data(), sides[i].size()}; };
        if (count == 3)
            cut(side(0), side(1), side(2), triangles);
        else if (isWhole)
        {
            triangles->push_back(GfVec3i(sides[0][0], sides[1][0], sides[2][0]));
            triangles->push_back(GfVec3i(sides[0][0], sides[2][0], sides[3][0]));
        }
        else
        {
            // Around its middle, which the next level has a point for.
            const int middle = _finest[size_t(face.level) + 1][size_t(level.GetFaceChildVertex(face.index))];
            for (int i = 0; i < 4; ++i)
            {
                const int in[2] = {sides[i].back(), middle}, out[2] = {middle, sides[i].front()};
                cut(side(i), {in, 2}, {out, 2}, triangles);
            }
        }
        for (size_t set = 0; set < all.size(); ++set)
        {
            const GfVec2d* const ofCorners = all[set].data() + starts[polygon];
            known.clear();
            GfVec2d middle(0.0);
            for (int i = 0; i < count; ++i)
            {
                const GfVec2d &from = ofCorners[i], &to = ofCorners[(i + 1) % count];
                middle += from / double(count);
                for (size_t k = 0; k + 1 < sides[i].size(); ++k)
                    known.push_back({sides[i][k], from * (1.0 - places[i][k]) + to * places[i][k]});
            }
            std::vector<GfVec2f>& ofTriangles = part->corners[set];
            for (size_t t = part->faces.size(); t < triangles->size(); ++t)
                for (int i = 0; i < 3; ++i)
                {
                    const int point = (*triangles)[t][i];
                    const auto found = std::find_if(known.begin(), known.end(),
                                                    [&](const auto& one) { return one.first == point; });
                    ofTriangles.push_back(GfVec2f(found != known.end() ? found->second : middle));
                }
        }
        part->faces.resize(triangles->size(), face.ofCage);
        part->polygons.resize(triangles->size(), int(polygon));
    }

    // For each corner of each face that stays whole, by those of the faces of the cage.
    std::vector<GfVec2d> _spread(const std::vector<GfVec2f>& ofCage) const
    {
        std::vector<GfVec2d> result;
        std::vector<GfVec2d> here, next;
        const Far::TopologyLevel& cage = _refiner.GetLevel(0);
        here.assign(ofCage.begin(), ofCage.end());
        here.resize(size_t(cage.GetNumFaceVertices()), GfVec2d(0.0));
        const auto startOf = [this](int level, int face) {
            const Far::TopologyLevel& topology = _refiner.GetLevel(level);
            return size_t(topology.GetFaceVertices(face).begin() - topology.GetFaceVertices(0).begin());
        };
        size_t at = 0;
        // The faces that stay whole are in the order of their levels.
        for (int l = 0; at < _faces.size(); ++l)
        {
            const Far::TopologyLevel& level = _refiner.GetLevel(l);
            for (; at < _faces.size() && _faces[at].level == l; ++at)
            {
                const auto first = here.begin() + std::ptrdiff_t(startOf(l, _faces[at].index));
                result.insert(result.end(), first, first + level.GetFaceVertices(_faces[at].index).size());
            }
            if (at == _faces.size())
                break;
            const Far::TopologyLevel& finer = _refiner.GetLevel(l + 1);
            next.assign(size_t(finer.GetNumFaceVertices()), GfVec2d(0.0));
            for (int face = 0; face < level.GetNumFaces(); ++face)
            {
                const Far::ConstIndexArray corners = level.GetFaceVertices(face), edges = level.GetFaceEdges(face);
                const Far::ConstIndexArray children = level.GetFaceChildFaces(face);
                const GfVec2d* const own = here.data() + startOf(l, face);
                const int count = corners.size();
                GfVec2d middle(0.0);
                for (int i = 0; i < count; ++i)
                    middle += own[i] / double(count);
                for (int child = 0; child < children.size(); ++child)
                {
                    const Far::ConstIndexArray points = finer.GetFaceVertices(children[child]);
                    GfVec2d* const to = next.data() + startOf(l + 1, children[child]);
                    for (int k = 0; k < points.size(); ++k)
                    {
                        to[k] = middle;
                        for (int i = 0; i < count; ++i)
                            if (level.GetVertexChildVertex(corners[i]) == points[k])
                                to[k] = own[i];
                            else if (level.GetEdgeChildVertex(edges[i]) == points[k])
                                to[k] = 0.5 * (own[i] + own[(i + 1) % count]);
                    }
                }
            }
            here.swap(next);
        }
        return result;
    }

    void _addMiddles(int level, int edge, int start, double from, double to, std::vector<int>* points,
                     std::vector<double>* places) const
    {
        if (level == _last || !_splits[size_t(level)][size_t(edge)])
            return;
        const Far::TopologyLevel &here = _refiner.GetLevel(level), &next = _refiner.GetLevel(level + 1);
        const double half = 0.5 * (from + to);
        const int middle = here.GetEdgeChildVertex(edge);
        const int first = halfOf(here, next, edge, start), second = halfOf(here, next, edge, 1 - start);
        _addMiddles(level + 1, first, next.GetEdgeVertices(first)[0] == middle ? 1 : 0, from, half, points, places);
        if (places)
            places->push_back(half);
        points->push_back(_finest[size_t(level) + 1][size_t(middle)]);
        _addMiddles(level + 1, second, next.GetEdgeVertices(second)[0] == middle ? 0 : 1, half, to, points, places);
    }

    // A triangle that may have more points along its sides: from the middle of the one with the most to the
    // corner opposite, so that no part is without an area.
    static void cut(Side a, Side b, Side c, std::vector<GfVec3i>* triangles)
    {
        while (a.count < b.count || a.count < c.count)
        {
            const Side first = a;
            a = b;
            b = c;
            c = first;
        }
        if (a.count == 2)
        {
            triangles->push_back(GfVec3i(a.points[0], b.points[0], c.points[0]));
            return;
        }
        const size_t half = (a.count - 1) / 2;
        const int in[2] = {a.points[half], c.points[0]}, out[2] = {c.points[0], a.points[half]};
        cut({a.points, half + 1}, {in, 2}, c, triangles);
        cut({a.points + half, a.count - half}, b, {out, 2}, triangles);
    }

    const Far::TopologyRefiner& _refiner;
    int _last;
    const std::vector<std::vector<int>>& _finest;
    std::vector<std::vector<char>> _splits;  // for each level the edges that have a point in their middle
    std::vector<Face> _faces;  // those that stay whole
};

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
    // A face with n sides becomes n quads.
    double triangles = 2.0 * base.GetNumFaceVertices();
    for (; result->_finestLevel < kFinestLevel && triangles <= kMostTriangles; triangles *= 4.0)
        ++result->_finestLevel;

    // A pair stands for every edge between its two places: a mesh may be split there.
    const std::vector<int> weld = weldPoints(cage.points.cdata(), cage.points.size());
    struct Placed
    {
        int a, b;  // where it is, the lower one first
        int edge;
        bool operator<(const Placed& other) const
        {
            return std::tie(a, b, edge) < std::tie(other.a, other.b, other.edge);
        }
    };
    std::vector<Placed> placed;
    placed.reserve(size_t(base.GetNumEdges()));
    for (int edge = 0; edge < base.GetNumEdges(); ++edge)
    {
        const Far::ConstIndexArray ends = base.GetEdgeVertices(edge);
        const auto [a, b] = std::minmax({weld[size_t(ends[0])], weld[size_t(ends[1])]});
        if (a != b)
            placed.push_back({a, b, edge});
    }
    std::sort(placed.begin(), placed.end());
    const auto isFlipped = [&](const Placed& at) {
        return weld[size_t(base.GetEdgeVertices(at.edge)[0])] != at.a;
    };
    for (size_t i = 0, first = 0; i < placed.size(); ++i)
    {
        if (placed[i].a != placed[first].a || placed[i].b != placed[first].b)
            first = i;
        if (i != first)
            result->_twins.push_back(
                {placed[i].edge, placed[first].edge, isFlipped(placed[i]) != isFlipped(placed[first])});
    }

    const std::array<std::vector<int>, kMarks> pairs = {cage.sharpPairs, join(cage.forcedPairs),
                                                       join(cage.conditionalPairs), join(cage.suppressedPairs)};
    for (int mark = 0; mark < kMarks; ++mark)
        for (size_t i = 0; i + 1 < pairs[size_t(mark)].size(); i += 2)
        {
            const int a = pairs[size_t(mark)][i], b = pairs[size_t(mark)][i + 1];
            if (a < 0 || b < 0 || size_t(a) >= weld.size() || size_t(b) >= weld.size())
                continue;
            const int low = std::min(weld[size_t(a)], weld[size_t(b)]);
            const int high = std::max(weld[size_t(a)], weld[size_t(b)]);
            auto found = std::lower_bound(placed.begin(), placed.end(), Placed{low, high, -1});
            const auto isHere = [&] { return found != placed.end() && found->a == low && found->b == high; };
            if (isHere())
                for (; isHere(); ++found)
                    result->_markedEdges[size_t(mark)].push_back(found->edge);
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

    _level = Level();
    _level.level = level;
    _level.finest.resize(size_t(level) + 1);
    _level.finest.back().resize(size_t(_refiner->GetLevel(level).GetNumVertices()));
    std::iota(_level.finest.back().begin(), _level.finest.back().end(), 0);
    for (int l = level - 1; l >= 0; --l)
    {
        const Far::TopologyLevel& parent = _refiner->GetLevel(l);
        const std::vector<int>& next = _level.finest[size_t(l) + 1];
        std::vector<int>& finest = _level.finest[size_t(l)];
        finest.resize(size_t(parent.GetNumVertices()));
        for (size_t v = 0; v < finest.size(); ++v)
            finest[v] = next[size_t(parent.GetVertexChildVertex(int(v)))];
    }
    _level.twins.push_back(_twins);
    for (int l = 0; l + 1 < level; ++l)
    {
        const Far::TopologyLevel &parent = _refiner->GetLevel(l), &child = _refiner->GetLevel(l + 1);
        std::vector<Twin> twins;
        for (const Twin& twin : _level.twins.back())
            for (int end = 0; end < 2; ++end)
            {
                const int edge = halfOf(parent, child, twin.edge, end);
                const int other = halfOf(parent, child, twin.other, twin.flipped ? 1 - end : end);
                const bool fromMiddle = child.GetEdgeVertices(edge)[0] == parent.GetEdgeChildVertex(twin.edge);
                const bool otherFromMiddle = child.GetEdgeVertices(other)[0] == parent.GetEdgeChildVertex(twin.other);
                twins.push_back({edge, other, fromMiddle != otherFromMiddle});
            }
        _level.twins.push_back(std::move(twins));
    }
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

namespace {

// The points of the cage, or where those are at rest.
std::unique_ptr<GfVec3d[]> pointsOf(const Far::TopologyRefiner& refiner, const VtVec3fArray& ofCage)
{
    const size_t count = size_t(refiner.GetLevel(0).GetNumVertices());
    std::unique_ptr<GfVec3d[]> points = roomFor<GfVec3d>(count);
    for (size_t i = 0; i < count; ++i)
        points[i] = GfVec3d(ofCage.cdata()[i]);
    return points;
}

// Those of a level that come from them.
std::unique_ptr<GfVec3d[]> refinedPoints(const Far::TopologyRefiner& refiner, int level, const VtVec3fArray& ofCage)
{
    std::unique_ptr<GfVec3d[]> points = pointsOf(refiner, ofCage);
    for (int l = 1; l <= level; ++l)
    {
        std::unique_ptr<GfVec3d[]> next = roomFor<GfVec3d>(size_t(refiner.GetLevel(l).GetNumVertices()));
        refinePoints(refiner, l, points.get(), next.get());
        points = std::move(next);
    }
    return points;
}

}  // namespace

void Subdivision::_measure() const
{
    const Far::TopologyRefiner& refiner = _topology->_coarse();
    std::unique_ptr<GfVec3d[]> points = pointsOf(refiner, _cage.points);
    _faceErrors.assign(size_t(refiner.GetMaxLevel()) + 1, {});
    _faceErrors[0].assign(size_t(refiner.GetLevel(0).GetNumFaces()), 0.0);
    for (int l = 1; l <= refiner.GetMaxLevel(); ++l)
    {
        const Far::TopologyLevel& level = refiner.GetLevel(l);
        std::unique_ptr<GfVec3d[]> next = roomFor<GfVec3d>(size_t(level.GetNumVertices()));
        refinePoints(refiner, l, points.get(), next.get());
        points = std::move(next);
        _measured.push_back(errorOf(level, points.get(), &_faceErrors[size_t(l)]));
    }
    // A face is as far off as the worst that comes of it says.
    for (int l = refiner.GetMaxLevel() - 1; l >= 0; --l)
    {
        const Far::TopologyLevel& level = refiner.GetLevel(l);
        for (int face = 0; face < level.GetNumFaces(); ++face)
        {
            double& error = _faceErrors[size_t(l)][size_t(face)];
            const Far::ConstIndexArray children = level.GetFaceChildFaces(face);
            for (int i = 0; i < children.size(); ++i)
                error = std::max(error, 4.0 * _faceErrors[size_t(l) + 1][size_t(children[i])]);
        }
    }
    _topology->_release();
}

MeshInput Subdivision::carry(const VtVec3fArray& values, int level, double tolerance) const
{
    if (level == 0)
    {
        MeshInput result = _cage;
        result.rest = values;
        return result;
    }
    if (_faceErrors.empty())
        _measure();
    const SubdivisionTopology::Level& refined = _topology->_refine(level);
    const Far::TopologyRefiner& refiner = *_topology->_refiner;

    const std::unique_ptr<GfVec3d[]> points = refinedPoints(refiner, level, _cage.points);

    MeshInput result;
    result.absentCoordinates = _cage.absentCoordinates;
    const Patchwork patchwork(refiner, level, refined.finest, refined.twins, _faceErrors, tolerance);
    std::vector<GfVec3i> triangles;
    for (const TextureCoordinates& coordinates : _cage.coordinates)
        if (coordinates.faceCorners.size() == size_t(refiner.GetLevel(0).GetNumFaceVertices()))
            result.coordinates.push_back({coordinates.name, {}, coordinates.faceCorners});
    patchwork.triangulate(&triangles, &result.triangleFaces, &result.trianglePolygons, &result.coordinates);
    for (TextureCoordinates& coordinates : result.coordinates)
        coordinates.faceCorners.clear();
    std::array<std::vector<int>, SubdivisionTopology::kMarks> pairs;
    std::vector<int> along;
    for (size_t mark = 0; mark < pairs.size(); ++mark)
        for (const int edge : _topology->_markedEdges[mark])
        {
            along.clear();
            patchwork.follow(0, edge, refiner.GetLevel(0).GetEdgeVertices(edge)[0], &along);
            for (size_t i = 0; i + 1 < along.size(); ++i)
                pairs[mark].insert(pairs[mark].end(), {along[i], along[i + 1]});
        }
    for (const int point : _topology->_straightPairs)
        pairs[1].push_back(refined.finest[0][size_t(point)]);

    const Far::TopologyLevel& finest = refiner.GetLevel(level);
    const auto isRound = [&](int point) {
        const Far::ConstIndexArray edges = finest.GetVertexEdges(point);
        return std::none_of(edges.begin(), edges.end(), [&](int edge) { return finest.IsEdgeInfSharp(edge); });
    };
    // Only the points that are left.
    const std::vector<int> used = numberPoints(size_t(finest.GetNumVertices()), &triangles, &pairs);
    result.points.resize(used.size());
    result.normals.resize(used.size());
    GfVec3f* const places = result.points.data();
    findLimits(refiner, points.get(), used.data(), used.size(),
               [&](size_t i, const GfVec3d& place, const GfVec3d& alongU, const GfVec3d& alongV) {
                   places[i] = GfVec3f(place);
                   const int point = used[i];
                   if (finest.GetVertexSharpness(point) == 0.0f && !finest.IsVertexBoundary(point) && isRound(point))
                       result.normals[i] = GfVec3f(GfCross(alongU, alongV).GetNormalized());
                   else
                       result.normals[i] = GfVec3f(0.0f);
               });
    // The surface at rest is one of its own, from the same faces.
    const auto refine = [&](const VtVec3fArray& ofCage, VtVec3fArray* refinedValues) {
        if (ofCage.empty() || ofCage.size() != _cage.points.size())
            return;
        const std::unique_ptr<GfVec3d[]> all = refinedPoints(refiner, level, ofCage);
        refinedValues->resize(used.size());
        GfVec3f* const limits = refinedValues->data();
        findLimits(refiner, all.get(), used.data(), used.size(),
                   [&](size_t i, const GfVec3d& place, const GfVec3d&, const GfVec3d&) { limits[i] = GfVec3f(place); });
    };
    refine(values, &result.rest);
    // So is what is said about its fur.
    result.fur.hasLength = _cage.fur.hasLength;
    result.fur.hasLift = _cage.fur.hasLift;
    refine(_cage.fur.directions, &result.fur.directions);
    refine(_cage.fur.shapes, &result.fur.shapes);
    result.triangles.assign(triangles.begin(), triangles.end());
    result.faceParts = _cage.faceParts;
    result.sharpPairs = std::move(pairs[0]);
    result.forcedPairs = VtIntArray(pairs[1].begin(), pairs[1].end());
    result.conditionalPairs = VtIntArray(pairs[2].begin(), pairs[2].end());
    result.suppressedPairs = VtIntArray(pairs[3].begin(), pairs[3].end());
    result.smooth = true;
    _topology->_release();
    return result;
}

MeshInput Subdivision::flatFaces() const
{
    const VtVec3fArray& points = _cage.points;
    const VtVec3iArray& triangles = _cage.triangles;
    const auto point = [&](int i) { return GfVec3d(points[size_t(i)]); };
    size_t faceCount = 0;
    GfVec3d extent(0.0);
    for (const int face : _cage.triangleFaces)
        faceCount = std::max(faceCount, size_t(face) + 1);
    for (const GfVec3f& p : points)
        for (int i = 0; i < 3; ++i)
            extent[i] = std::max(extent[i], double(std::abs(p[i])));
    const double most = 8.0 * extent.GetLength() * 0x1p-24;  // what rounding explains

    // The triangles of each face, and the faces around each point.
    std::vector<std::vector<size_t>> ofFace(faceCount);
    std::vector<std::vector<int>> around(points.size());
    for (size_t t = 0; t < triangles.size(); ++t)
    {
        const int face = _cage.triangleFaces[t];
        ofFace[size_t(face)].push_back(t);
        for (int i = 0; i < 3; ++i)
            if (std::vector<int>& faces = around[size_t(triangles[t][i])]; faces.empty() || faces.back() != face)
                faces.push_back(face);
    }
    const auto isFlat = [&](size_t face) {
        GfVec3d normal(0.0);
        for (const size_t t : ofFace[face])
        {
            const GfVec3d a = point(triangles[t][0]);
            normal += GfCross(point(triangles[t][1]) - a, point(triangles[t][2]) - a);
        }
        if (normal.Normalize() == 0.0)
            return false;
        const GfVec3d origin = point(triangles[ofFace[face].front()][0]);
        for (const size_t own : ofFace[face])
            for (int i = 0; i < 3; ++i)
                for (const int other : around[size_t(triangles[own][i])])
                    for (const size_t t : ofFace[size_t(other)])
                        for (int k = 0; k < 3; ++k)
                            if (std::abs(GfDot(normal, point(triangles[t][k]) - origin)) > most)
                                return false;
        return true;
    };
    MeshInput result;
    result.points = points;
    for (size_t face = 0; face < faceCount; ++face)
        if (!ofFace[face].empty() && isFlat(face))
            for (const size_t t : ofFace[face])
            {
                result.triangles.push_back(triangles[t]);
                result.triangleFaces.push_back(int(face));
            }
    return result;
}

}  // namespace usdcc_npr
