#include "core/cutOut.h"

#include "core/scene.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <tuple>

using namespace pxr;

namespace usdcc_npr {

namespace {

constexpr size_t kTrianglesPerTask = 256;
constexpr size_t kEdgesPerTask = 4096;
// The most often that a value is as large as two pixels, and again. More only makes the curves finer.
constexpr int kMostDetail = 8;
// How close to a side of its triangle a border ends on it, as a part of the triangle, or in values.
constexpr double kOnSide = 1e-7;
constexpr double kValuesOnSide = 2e-3;
// Values within which two ends on an edge are one.
constexpr double kSameEnd = 0.1;
// Where the borders on both sides of an edge are the same, a piece along the edge that is shorter is only where they
// cross it. In values.
constexpr double kShortest = 0.5;

using Parts = std::vector<std::pair<double, double>>;

// The end of a border on an edge of the mesh, or at a point of it.
struct End
{
    int edge;  // or -1 minus the point
    double at, reach;
    int point;  // of the lines
};

// What one task finds. Its points count from 0.
struct Found
{
    CutLines lines;
    std::vector<End> ends;
};

int cornerOf(const GfVec3i& triangle, int point)
{
    return triangle[0] == point ? 0 : triangle[1] == point ? 1 : 2;
}

// The coordinates of the ends of an edge on one of its triangles, and of that triangle's third corner.
void coordinatesOf(const Mesh& mesh, const ClearPart& part, int triangle, const int points[2], GfVec2d places[3])
{
    const GfVec3i& v = mesh.triangles()[size_t(triangle)];
    const int first = cornerOf(v, points[0]), second = cornerOf(v, points[1]);
    const GfVec2f* const corners = part.coordinates + 3 * size_t(triangle);
    places[0] = GfVec2d(corners[first]);
    places[1] = GfVec2d(corners[second]);
    places[2] = GfVec2d(corners[3 - first - second]);
}

// Where there is no hole.
void addThere(const std::vector<ClearMap::Piece>& pieces, Parts* parts)
{
    for (const ClearMap::Piece& piece : pieces)
        if (!ClearMap::isHole(piece.through))
        {
            if (!parts->empty() && parts->back().second == piece.from)
                parts->back().second = piece.to;
            else
                parts->push_back({piece.from, piece.to});
        }
}

void thereAlong(const Mesh& mesh, const ClearPart& part, int level, int triangle, const int points[2], Parts* parts)
{
    GfVec2d places[3];
    coordinatesOf(mesh, part, triangle, points, places);
    thread_local std::vector<ClearMap::Piece> pieces;
    part.map->crossBeside(places[0], places[1], places[2], level, &pieces);
    parts->clear();
    addThere(pieces, parts);
}

void traceTriangle(const Mesh& mesh, const ClearPart& part, const CutLevel& level, int triangle, Found* found)
{
    const GfVec2f* const corners = part.coordinates + 3 * size_t(triangle);
    const GfVec2d places[3] = {GfVec2d(corners[0]), GfVec2d(corners[1]), GfVec2d(corners[2])};
    thread_local std::vector<ClearMap::Trace> traces;
    part.map->trace(places, level.level, level.detail, &traces);
    const GfVec3i& v = mesh.triangles()[size_t(triangle)];
    GfVec3d p[3];
    for (int i = 0; i < 3; ++i)
        p[i] = GfVec3d(mesh.points()[size_t(v[i])]);
    for (const ClearMap::Trace& trace : traces)
    {
        const int first = int(found->lines.points.size()), count = int(trace.points.size());
        for (const GfVec2d& point : trace.points)
            found->lines.points.push_back(p[0] * (1.0 - point[0] - point[1]) + p[1] * point[0] + p[2] * point[1]);
        for (int i = 0; i + 1 < count; ++i)
            found->lines.pieces.push_back({{first + i, first + i + 1}, {triangle, -1}, -1});
        if (trace.closed)
        {
            found->lines.pieces.push_back({{first + count - 1, first}, {triangle, -1}, -1});
            continue;
        }
        for (const int end : {0, count - 1})
        {
            const GfVec2d& point = trace.points[size_t(end)];
            const double weights[3] = {1.0 - point[0] - point[1], point[0], point[1]};
            for (int i = 0; i < 3; ++i)
            {
                const int one = (i + 1) % 3, other = (i + 2) % 3;
                if (std::abs(weights[i]) > kOnSide &&
                    std::abs(weights[i]) * part.map->lengthOf(places[i], places[one], level.level) > kValuesOnSide)
                    continue;
                const int edge = mesh.findEdge(v[one], v[other]);
                if (edge < 0)
                    continue;
                const bool isAlong = mesh.edges()[size_t(edge)].a == v[one];
                const double length = part.map->lengthOf(places[one], places[other], level.level);
                found->ends.push_back({edge, isAlong ? weights[other] : weights[one], kSameEnd / std::max(length, 1.0),
                                       first + end});
            }
        }
    }
}

// The parts of an edge where one of its triangles is there and the other one is not.
void traceEdge(const Mesh& mesh, int index, const ClearPart* const parts[2], const CutLevel levels[2], Found* found)
{
    const Edge& edge = mesh.edges()[size_t(index)];
    const int points[2] = {edge.a, edge.b};
    thread_local Parts there[2];
    double length = HUGE_VAL;
    bool isSame = parts[0] && parts[1] && parts[0]->map == parts[1]->map;
    GfVec2d places[2][3];
    for (int i = 0; i < 2; ++i)
    {
        there[i].assign(1, {0.0, 1.0});
        if (!parts[i])
            continue;
        coordinatesOf(mesh, *parts[i], edge.tri[i], points, places[i]);
        length = std::min(length, parts[i]->map->lengthOf(places[i][0], places[i][1], levels[i].level));
        thereAlong(mesh, *parts[i], levels[i].level, edge.tri[i], points, &there[i]);
    }
    if (there[0] == there[1])
        return;
    isSame = isSame && places[0][0] == places[1][0] && places[0][1] == places[1][1];
    thread_local std::vector<double> cuts;
    cuts.clear();
    for (const Parts& of : there)
        for (const auto& [from, to] : of)
            cuts.insert(cuts.end(), {from, to});
    std::sort(cuts.begin(), cuts.end());
    const auto isThere = [&](int i, double at) {
        return std::any_of(there[i].begin(), there[i].end(), [&](const auto& part) {
            return part.first <= at && at <= part.second;
        });
    };
    const GfVec3d a(mesh.points()[size_t(edge.a)]), b(mesh.points()[size_t(edge.b)]);
    const double reach = kSameEnd / std::max(length, 1.0);
    for (size_t i = 0; i + 1 < cuts.size(); ++i)
    {
        const double from = cuts[i], to = cuts[i + 1], middle = 0.5 * (from + to);
        const bool first = isThere(0, middle);
        if (!(from < to) || first == isThere(1, middle) || (isSame && (to - from) * length < kShortest))
            continue;
        const int point = int(found->lines.points.size());
        found->lines.points.push_back(a + (b - a) * from);
        found->lines.points.push_back(a + (b - a) * to);
        found->lines.pieces.push_back(
            {{point, point + 1}, {edge.tri[first ? 0 : 1], edge.tri[first ? 1 : 0]}, index});
        found->ends.push_back(from == 0.0 ? End{-1 - edge.a, 0.0, 0.0, point} : End{index, from, reach, point});
        found->ends.push_back(to == 1.0 ? End{-1 - edge.b, 0.0, 0.0, point + 1} : End{index, to, reach, point + 1});
    }
}

}  // namespace

CutLevel cutLevelOf(const Instance& instance, const ClearPart& part)
{
    const int level = levelOf(instance, part);
    const double larger = std::ceil(instance.pixels - part.fineness + level);
    return {level, larger > 0.0 ? int(std::min(larger, double(kMostDetail))) : 0};
}

CutLines findCutLines(const Mesh& mesh, const std::function<const ClearPart*(int triangle, CutLevel* level)>& partOf)
{
    const size_t triangles = mesh.triangles().size(), edges = mesh.edges().size();
    const size_t triangleTasks = (triangles + kTrianglesPerTask - 1) / kTrianglesPerTask;
    std::vector<Found> found(triangleTasks + (edges + kEdgesPerTask - 1) / kEdgesPerTask);
    WorkParallelForN(
        found.size(),
        [&](size_t begin, size_t end) {
            for (size_t task = begin; task < end; ++task)
            {
                if (task < triangleTasks)
                {
                    const size_t first = task * kTrianglesPerTask;
                    for (size_t t = first; t < std::min(first + kTrianglesPerTask, triangles); ++t)
                        if (CutLevel level; const ClearPart* const part = partOf(int(t), &level))
                            traceTriangle(mesh, *part, level, int(t), &found[task]);
                    continue;
                }
                const size_t first = (task - triangleTasks) * kEdgesPerTask;
                for (size_t e = first; e < std::min(first + kEdgesPerTask, edges); ++e)
                {
                    const Edge& edge = mesh.edges()[e];
                    if (edge.tri[0] < 0 || edge.tri[1] < 0)
                        continue;
                    CutLevel levels[2];
                    const ClearPart* const parts[2] = {partOf(edge.tri[0], &levels[0]),
                                                       partOf(edge.tri[1], &levels[1])};
                    if (parts[0] || parts[1])
                        traceEdge(mesh, int(e), parts, levels, &found[task]);
                }
            }
        },
        1);

    CutLines lines;
    std::vector<End> ends;
    for (const Found& of : found)
    {
        const int first = int(lines.points.size());
        lines.points.insert(lines.points.end(), of.lines.points.begin(), of.lines.points.end());
        for (CutLines::Piece piece : of.lines.pieces)
        {
            piece.point[0] += first;
            piece.point[1] += first;
            lines.pieces.push_back(piece);
        }
        for (End end : of.ends)
        {
            end.point += first;
            ends.push_back(end);
        }
    }
    // One goes on into another where both end at the same place.
    std::vector<int> same(lines.points.size());
    std::iota(same.begin(), same.end(), 0);
    const auto rootOf = [&](int point) {
        while (same[size_t(point)] != point)
            point = same[size_t(point)] = same[size_t(same[size_t(point)])];
        return point;
    };
    std::sort(ends.begin(), ends.end(), [](const End& x, const End& y) {
        return std::tie(x.edge, x.at, x.point) < std::tie(y.edge, y.at, y.point);
    });
    for (size_t i = 0; i + 1 < ends.size(); ++i)
        if (ends[i].edge == ends[i + 1].edge &&
            ends[i + 1].at - ends[i].at <= std::max(ends[i].reach, ends[i + 1].reach))
        {
            const int one = rootOf(ends[i].point), other = rootOf(ends[i + 1].point);
            same[size_t(std::max(one, other))] = std::min(one, other);
        }
    for (CutLines::Piece& piece : lines.pieces)
        for (int& point : piece.point)
            point = rootOf(point);
    return lines;
}

bool findCrossing(const std::vector<Instance>& instances, const Faces& faces, const GfVec3d& a, const GfVec3d& b,
                  Parts* parts)
{
    bool isAll = true;
    for (int i = 0; i < 2; ++i)
    {
        const Instance& instance = instances[size_t(faces.instance[i])];
        const ClearPart* const part = clearPartOf(instance, faces.triangle[i]);
        if (!part || !part->map || !part->map->isCutOut())
            continue;
        const GfVec3i& v = instance.mesh->triangles()[size_t(faces.triangle[i])];
        const GfVec2f* const corners = part->coordinates + 3 * size_t(faces.triangle[i]);
        const GfVec3d origin = instance.point(v[0]);
        const GfVec3d side1 = instance.point(v[1]) - origin, side2 = instance.point(v[2]) - origin;
        const GfVec3d normal = GfCross(side1, side2);
        const double area = GfDot(normal, normal);
        const auto placeOf = [&](const GfVec3d& point) {
            const double second = GfDot(GfCross(point - origin, side2), normal) / area;
            const double third = GfDot(GfCross(side1, point - origin), normal) / area;
            return GfVec2d(corners[0]) * (1.0 - second - third) + GfVec2d(corners[1]) * second +
                   GfVec2d(corners[2]) * third;
        };
        thread_local std::vector<ClearMap::Piece> pieces;
        part->map->cross(placeOf(a), placeOf(b), levelOf(instance, *part), &pieces);
        thread_local Parts there;
        there.clear();
        addThere(pieces, &there);
        if (there.size() == 1 && there[0].first == 0.0 && there[0].second == 1.0)
            continue;
        if (isAll)
            *parts = there;
        else
            intersect(there, parts);
        isAll = false;
    }
    return isAll;
}

bool findEdge(const Instance& instance, const int points[2], const int triangles[2], Parts* parts)
{
    thread_local Parts there[2];
    int count = 0;
    for (int i = 0; i < 2; ++i)
    {
        if (triangles[i] < 0)
            continue;
        const ClearPart* const part = clearPartOf(instance, triangles[i]);
        if (!part || !part->map || !part->map->isCutOut())
            return true;
        thereAlong(*instance.mesh, *part, levelOf(instance, *part), triangles[i], points, &there[count++]);
    }
    if (count == 0)
        return true;
    if (count == 2)
        there[0].insert(there[0].end(), there[1].begin(), there[1].end());
    std::sort(there[0].begin(), there[0].end());
    parts->clear();
    for (const auto& [from, to] : there[0])
        if (parts->empty() || from > parts->back().second)
            parts->push_back({from, to});
        else
            parts->back().second = std::max(parts->back().second, to);
    return parts->size() == 1 && parts->front().first == 0.0 && parts->front().second == 1.0;
}

void intersect(const Parts& other, Parts* parts)
{
    thread_local Parts common;
    common.clear();
    for (size_t i = 0, k = 0; i < parts->size() && k < other.size();)
    {
        const auto &a = (*parts)[i], &b = other[k];
        if (std::max(a.first, b.first) < std::min(a.second, b.second))
            common.push_back({std::max(a.first, b.first), std::min(a.second, b.second)});
        (a.second < b.second ? i : k) += 1;
    }
    parts->swap(common);
}

}  // namespace usdcc_npr
