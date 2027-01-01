// Lines along the curvature of a surface, without Hydra: which way they go, and what they do not go by.
#include "core/curvature.h"
#include "core/renderer.h"
#include "core/subdivision.h"
#include "core/surface.h"
#include "solids.h"

#include <pxr/base/gf/rotation.h>
#include <pxr/imaging/pxOsd/tokens.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <string>
#include <vector>

using namespace pxr;
using namespace usdcc_npr;

namespace {

using Corners = std::vector<GfVec3d>;

const GfVec3d kAxis = GfVec3d(0.28, 0.9, 0.33).GetNormalized();

std::vector<double> numbersOf(const Corners& corners, bool isAcross = false, const GfVec3d& axis = kAxis)
{
    return numbersAlongCurvature(corners, axis, isAcross, true, kGoOn).ofCorners;
}

// A sheet of so many squares, each as two triangles, put in its place.
Corners sheetOf(int columns, int rows, const std::function<GfVec3d(double, double)>& at)
{
    Corners corners;
    for (int j = 0; j < rows; ++j)
        for (int i = 0; i < columns; ++i)
        {
            const auto p = [&](int a, int b) { return at(double(i + a) / columns, double(j + b) / rows); };
            for (const GfVec3d& corner : {p(0, 0), p(1, 0), p(1, 1), p(0, 0), p(1, 1), p(0, 1)})
                corners.push_back(corner);
        }
    return corners;
}

// A tube along z that ends at both sides, and is bent sideways by `bend`.
Corners tube(int around, int along, double bend = 0.0)
{
    return sheetOf(around, along, [=](double u, double v) {
        const double angle = 2.0 * M_PI * (std::lround(u * around) % around) / around;
        const double z = 4.0 * v - 2.0;
        return GfVec3d(0.5 * std::cos(angle) + bend * std::sin(z), 0.5 * std::sin(angle), z);
    });
}

// Which way the numbers of each triangle grow, and its middle.
struct Slope
{
    GfVec3d middle, way;
};

std::vector<Slope> slopesOf(const Corners& corners, const std::vector<double>& numbers)
{
    std::vector<Slope> slopes;
    for (size_t t = 0; t + 2 < corners.size(); t += 3)
    {
        const GfVec3d* const p = &corners[t];
        const GfVec3d normal = GfCross(p[1] - p[0], p[2] - p[0]);
        GfVec3d way(0.0);
        for (size_t k = 0; k < 3; ++k)
            way += GfCross(normal, p[(k + 2) % 3] - p[(k + 1) % 3]) * (numbers[t + k] / normal.GetLengthSq());
        slopes.push_back({(p[0] + p[1] + p[2]) / 3.0, way});
    }
    return slopes;
}

double mostOff(const std::vector<double>& numbers, const Corners& corners, const GfVec3d& axis)
{
    double most = 0.0;
    for (size_t i = 0; i < corners.size(); ++i)
        most = std::max(most, std::abs(numbers[i] - GfDot(corners[i], axis)));
    return most;
}

// Rings around a tube, however fine it is, or lines along it.
void testTube()
{
    for (const auto& [around, along] : {std::pair(12, 20), std::pair(24, 40), std::pair(90, 120)})
    {
        const Corners corners = tube(around, along);
        double least = 1.0, most = 0.0, across = 0.0;
        for (const Slope& slope : slopesOf(corners, numbersOf(corners)))
        {
            least = std::min(least, slope.way[2]);
            most = std::max(most, slope.way.GetLength());
        }
        check(least > 0.97 && most < 1.03, std::to_string(around) + " sides: rings, as far apart as planes: " + text(least) + " to " + text(most));
        for (const Slope& slope : slopesOf(corners, numbersOf(corners, true)))
            across = std::max(across, std::abs(slope.way[2]));
        check(across < 0.2, "and the other way along it: " + text(across));
    }
    // They turn with it, where planes do not.
    const Corners corners = tube(32, 80, 0.8);
    double sum = 0.0;
    const std::vector<Slope> slopes = slopesOf(corners, numbersOf(corners));
    for (const Slope& slope : slopes)
        sum += std::abs(GfDot(slope.way, GfVec3d(0.8 * std::cos(slope.middle[2]), 0, 1).GetNormalized()));
    check(sum / double(slopes.size()) > 0.95, "the rings of one that is bent follow it: " + text(sum / double(slopes.size())));
}

// Where nothing is bent, they are those of the planes.
void testFlat()
{
    const Corners flat = sheetOf(12, 9, [](double u, double v) { return GfVec3d(3 * u, 2 * v, 0.3 * u); });
    check(mostOff(numbersOf(flat), flat, kAxis) < 1e-9, "a flat sheet has the lines of the planes");
    const Corners ball = sheetOf(48, 24, [](double u, double v) {
        const double angle = 2.0 * M_PI * (std::lround(u * 48) % 48) / 48, up = M_PI * (v - 0.5);
        const double side = v == 0.0 || v == 1.0 ? 0.0 : std::cos(up);
        return GfVec3d(side * std::cos(angle), side * std::sin(angle), std::sin(up));
    });
    const std::vector<double> numbers = numbersOf(ball);
    check(std::all_of(numbers.begin(), numbers.end(), [](double n) { return std::abs(n) < 2.5; }), "a ball has some that are no larger than it");
}

// Both sides of a sharp edge have their own, and a cube those of the planes.
void testEdges()
{
    Corners cube;
    for (int axis = 0; axis < 3; ++axis)
        for (const double side : {-1.0, 1.0})
            for (const GfVec3d& p : sheetOf(3, 3, [&](double u, double v) {
                     GfVec3d q;
                     q[axis] = side;
                     q[(axis + 1) % 3] = side * (2 * u - 1);
                     q[(axis + 2) % 3] = 2 * v - 1;
                     return q;
                 }))
                cube.push_back(p);
    check(mostOff(numbersOf(cube), cube, kAxis) < 1e-9, "a cube has the lines of the planes");

    // A tube with a lid: rings up to the edge, and planes on the lid.
    Corners closed = tube(24, 30);
    const size_t first = closed.size();
    for (int i = 0; i < 24; ++i)
    {
        const auto at = [](int k) { return GfVec3d(0.5 * std::cos(2 * M_PI * (k % 24) / 24), 0.5 * std::sin(2 * M_PI * (k % 24) / 24), 2.0); };
        closed.insert(closed.end(), {GfVec3d(0, 0, 2), at(i), at(i + 1)});
    }
    const std::vector<double> numbers = numbersOf(closed);
    double least = 1.0, off = 0.0;
    const std::vector<Slope> slopes = slopesOf(closed, numbers);
    for (size_t t = 0; t < slopes.size(); ++t)
        if (t < first / 3)
            least = std::min(least, slopes[t].way[2]);
        else
            off = std::max(off, (slopes[t].way - GfVec3d(kAxis[0], kAxis[1], 0)).GetLength());
    check(least > 0.97, "a tube with a lid has rings up to the edge: " + text(least));
    check(off < 1e-9, "and the lid has planes: " + text(off));
}

// A long shape is ringed, with an axis that says nothing about it.
void testEgg()
{
    const auto egg = [](int around, int along) {
        return sheetOf(around, along, [=](double u, double v) {
            const double angle = 2.0 * M_PI * (std::lround(u * around) % around) / around, up = M_PI * (v - 0.5);
            const double side = v == 0.0 || v == 1.0 ? 0.0 : std::cos(up);
            return GfVec3d(side * std::cos(angle), side * std::sin(angle), 2.0 * std::sin(up));
        });
    };
    const auto ringed = [](const Corners& corners, const GfVec3d& axis) {
        double sum = 0.0;
        int count = 0;
        for (const Slope& slope : slopesOf(corners, numbersOf(corners, false, axis)))
            if (std::abs(slope.middle[2]) < 1.4)
            {
                sum += std::abs(slope.way.GetNormalized()[2]) / std::sqrt(1.0 - std::pow(slope.middle.GetNormalized()[2], 2) * 0.2);
                ++count;
            }
        return sum / count;
    };
    const double one = ringed(egg(40, 30), GfVec3d(1, 0.1, 0).GetNormalized()), other = ringed(egg(90, 70), kAxis);
    check(one > 0.9 && other > 0.9, "an egg has rings, whatever the axis is: " + text(one) + " and " + text(other));
}

// What one part has does not go by the others.
void testParts()
{
    const Corners one = tube(24, 30);
    Corners both = one;
    for (const GfVec3d& p : tube(16, 20, 0.5))
        both.push_back(p + GfVec3d(5, 0, 0));
    const std::vector<double> alone = numbersOf(one), together = numbersOf(both);
    check(std::equal(alone.begin(), alone.end(), together.begin()), "a part is as it is alone");
    check(numbersOf(both) == together, "and the same each time");
}

// They turn and grow with the object.
void testSize()
{
    const Corners corners = tube(24, 30, 0.6);
    const std::vector<double> numbers = numbersOf(corners);
    const GfRotation turn(GfVec3d(1, 2, 0.5), 70.0);
    for (const double scale : {1e-3, 1.0, 1e4})
    {
        Corners other;
        for (const GfVec3d& p : corners)
            other.push_back(turn.TransformDir(p) * scale);
        const std::vector<double> found = numbersOf(other, false, turn.TransformDir(kAxis));
        double most = 0.0;
        for (size_t i = 0; i < found.size(); ++i)
            most = std::max(most, std::abs(found[i] / scale - numbers[i]));
        check(most < 5e-3, text(scale) + " times as large they are as many times more: " + text(most));
    }
}

// What is no surface at all does no harm.
void testOdd()
{
    const auto isFinite = [](const std::vector<double>& numbers) {
        return std::all_of(numbers.begin(), numbers.end(), [](double n) { return std::isfinite(n); });
    };
    check(numbersOf({}).empty(), "nothing has none");
    check(isFinite(numbersOf(Corners(9, GfVec3d(1, 2, 3)))), "triangles that are a point");
    Corners thin = tube(12, 8);
    thin[1] = thin[0];
    for (size_t i = 30; i < 33; ++i)
        thin[i] = GfVec3d(0, 0, double(i));
    check(isFinite(numbersOf(thin)), "or a line");
    Corners odd = tube(8, 4);
    Corners twice = odd;
    twice.insert(twice.end(), odd.begin(), odd.end());
    for (size_t i = 0; i < odd.size(); i += 3)
        twice.insert(twice.end(), {odd[i], odd[i + 2], odd[i + 1]});
    check(isFinite(numbersOf(twice)), "each triangle three times, and one of them the other way round");
    odd[7][1] = std::numeric_limits<double>::quiet_NaN();
    check(numbersOf(odd).size() == odd.size(), "a place that is no number");
    Corners mixed = tube(24, 20);
    for (size_t t = 0; t < mixed.size(); t += 9)
        std::swap(mixed[t + 1], mixed[t + 2]);
    check(isFinite(numbersOf(mixed)), "triangles that do not agree which side is outside");
    int asked = 0;
    const std::vector<double> stopped =
        numbersAlongCurvature(tube(24, 30, 0.6), kAxis, false, true, [&] { return ++asked > 3; }).ofCorners;
    check(stopped.empty(), "it stops when it is told to");
}

// A tube of quads as a subdivision surface.
std::shared_ptr<Subdivision> curvedTube(int around, int along, double bend, bool hasRest = false)
{
    VtIntArray counts, indices;
    MeshInput cage;
    for (int j = 0; j <= along; ++j)
        for (int i = 0; i < around; ++i)
        {
            const double angle = 2.0 * M_PI * i / around, z = 4.0 * j / along - 2.0;
            const auto at = [&](double by) { return GfVec3f(float(0.5 * std::cos(angle) + by * std::sin(z)), float(0.5 * std::sin(angle)), float(z)); };
            cage.points.push_back(at(hasRest ? 0.0 : bend));
            if (hasRest)
                cage.rest.push_back(at(bend));
        }
    for (int j = 0; j < along; ++j)
        for (int i = 0; i < around; ++i)
        {
            const int a = j * around + i, b = j * around + (i + 1) % around, c = b + around, d = a + around;
            counts.push_back(4);
            for (const int p : {a, b, c, d})
                indices.push_back(p);
            cage.triangles.push_back(GfVec3i(a, b, c));
            cage.triangles.push_back(GfVec3i(a, c, d));
            cage.triangleFaces.insert(cage.triangleFaces.end(), 2, j * around + i);
            cage.trianglePolygons.insert(cage.trianglePolygons.end(), 2, j * around + i);
        }
    const PxOsdMeshTopology topology(PxOsdOpenSubdivTokens->catmullClark, PxOsdOpenSubdivTokens->rightHanded, counts, indices);
    return std::make_shared<Subdivision>(SubdivisionTopology::create(topology, cage), cage);
}

std::shared_ptr<const CurvatureNumbers> findIn(CurvatureCache* cache, const Mesh& mesh, double size, double* scale,
                                               const GfVec3d& axis = kAxis, const std::function<bool()>& cancelled = kGoOn)
{
    const CurvatureCache::Request request{&mesh, GfMatrix3d(size), axis, false};
    return cache->prepare({request}, cancelled) ? cache->find(request, scale) : nullptr;
}

// The number at each place, for corners of a mesh.
std::vector<double> foundFor(CurvatureCache* cache, const Mesh& mesh, double size = 1.0)
{
    double scale = 0.0;
    const auto numbers = findIn(cache, mesh, size, &scale);
    check(numbers && numbers->ofCorners.size() == 3 * mesh.triangles().size(), "each corner has one");
    std::vector<double> result = numbers ? numbers->ofCorners : std::vector<double>(3 * mesh.triangles().size());
    for (double& number : result)
        number *= scale;
    return result;
}

// A subdivision surface has the same lines however fine it is.
void testCage()
{
    Mesh mesh;
    mesh.setSurface(curvedTube(12, 24, 0.6));
    CurvatureCache cache;
    std::map<std::tuple<int, int, int>, double> before;
    for (const int level : {1, 2, 4})
    {
        mesh.refine(level);
        const std::vector<double> numbers = foundFor(&cache, mesh);
        std::map<std::tuple<int, int, int>, double> now;
        double most = 0.0;
        int both = 0;
        for (size_t i = 0; i < numbers.size(); ++i)
        {
            const GfVec3f p = mesh.points()[size_t(mesh.triangles()[i / 3][int(i % 3)])] * 1e4f;
            const std::tuple key(std::lround(p[0]), std::lround(p[1]), std::lround(p[2]));
            now[key] = numbers[i];
            if (const auto found = before.find(key); found != before.end())
            {
                most = std::max(most, std::abs(found->second - numbers[i]));
                ++both;
            }
        }
        if (!before.empty())
            check(both > 500 && most < 1e-3, "level " + std::to_string(level) + " has the numbers of the one before: " + text(most) + " at " + std::to_string(both));
        before = now;
    }
    // Where triangles are left out because the surface is nearly flat there, too.
    mesh.refine(4, 0.01);
    const std::vector<double> numbers = foundFor(&cache, mesh);
    double least = 1.0;
    Corners corners;
    for (const GfVec3i& t : mesh.triangles())
        for (int k = 0; k < 3; ++k)
            corners.push_back(GfVec3d(mesh.points()[size_t(t[k])]));
    for (const Slope& slope : slopesOf(corners, numbers))
        least = std::min(least, GfDot(slope.way.GetNormalized(), GfVec3d(0.6 * std::cos(slope.middle[2]), 0, 1).GetNormalized()));
    check(least > 0.8, "one that adapts has its rings: " + text(least));

    // It goes by where the cage is at rest.
    Mesh resting;
    resting.setSurface(curvedTube(12, 24, 0.6, true));
    resting.refine(2);
    mesh.refine(2);
    const std::vector<double> one = foundFor(&cache, mesh), other = foundFor(&cache, resting);
    double off = one.size() == other.size() ? 0.0 : 1.0;
    for (size_t i = 0; i < one.size() && off < 1.0; ++i)
        off = std::max(off, std::abs(one[i] - other[i]));
    check(off < 1e-4, "one that was straightened has the numbers of its rest: " + text(off));

    // Round shapes have exact rings, and planes on their ends. A ball has planes.
    for (const auto kind : {RoundShape::Kind::kCylinder, RoundShape::Kind::kCapsule, RoundShape::Kind::kSphere})
    {
        Mesh shape;
        shape.setSurface(std::make_shared<RoundShape>(kind, 2, 3.0, 0.5, 0.5));
        shape.refine(2);
        const std::vector<double> found = foundFor(&cache, shape, 2.0);
        double most = 0.0;
        for (size_t i = 0; i < found.size(); ++i)
        {
            const auto at = [&](size_t k) { return GfVec3d(shape.points()[size_t(shape.triangles()[i / 3][int(k)])]); };
            const bool isEnd = at(0)[2] == at(1)[2] && at(0)[2] == at(2)[2];
            const GfVec3d p = at(i % 3) * 2.0;
            most = std::max(most, std::abs(found[i] - (kind == RoundShape::Kind::kSphere || isEnd ? GfDot(p, kAxis) : p[2])));
        }
        check(most < 1e-5, "a round shape has exact ones: " + text(most));
    }
}

// A ring around z, whose lines are to go around it the short way.
Corners ring(int around, int along)
{
    return sheetOf(around, along, [=](double u, double v) {
        const double angle = 2.0 * M_PI * (std::lround(u * around) % around) / around;
        const double small = 2.0 * M_PI * (std::lround(v * along) % along) / along;
        const double side = 1.5 + 0.5 * std::cos(small);
        return GfVec3d(side * std::cos(angle), side * std::sin(angle), 0.5 * std::sin(small));
    });
}

// On a ring numbers grow all the way round, and what is a period apart is one.
void checkRing(const Corners& corners, const CurvatureNumbers& found, const std::string& what)
{
    check(!found.periods.empty() && found.periods.size() == corners.size() / 3, what + " has a period");
    if (found.periods.empty())
        return;
    const double period = found.periods[0];
    check(std::exp2(std::round(std::log2(period))) == period && period > 5.0 && period < 15.0, "a power of two: " + text(period));
    double least = 1.0, side = 0.0;
    for (const Slope& slope : slopesOf(corners, found.ofCorners))
    {
        const GfVec3d way = GfVec3d(-slope.middle[1], slope.middle[0], 0).GetNormalized();
        least = std::min(least, std::abs(GfDot(slope.way.GetNormalized(), way)));
        side += GfDot(slope.way, way) > 0.0 ? 1.0 : -1.0;
    }
    check(least > 0.95, "its lines go the short way around everywhere: " + text(least));
    check(std::abs(side) == double(corners.size() / 3), "and never turn back");
    std::map<std::tuple<long, long, long>, double> at;
    double off = 0.0;
    for (size_t i = 0; i < corners.size(); ++i)
    {
        const GfVec3d p = corners[i] * 1e4;
        const auto [place, isNew] = at.emplace(std::tuple(std::lround(p[0]), std::lround(p[1]), std::lround(p[2])), found.ofCorners[i]);
        const double turns = (found.ofCorners[i] - place->second) / period;
        off = std::max(off, std::abs(turns - std::round(turns)));
    }
    check(off < 1e-4, "numbers at one place are whole periods apart: " + text(off));
}

void testRing()
{
    for (const auto& [around, along] : {std::pair(20, 10), std::pair(60, 30)})
        checkRing(ring(around, along), numbersAlongCurvature(ring(around, along), kAxis, false, true, kGoOn), "one of " + std::to_string(around) + " pieces");
    const CurvatureNumbers across = numbersAlongCurvature(ring(60, 30), kAxis, true, true, kGoOn);
    check(!across.periods.empty() && across.periods[0] < 5.0, "the lines along it have one, too");

    // As a subdivision surface, at all levels.
    const int around = 24, along = 12;
    VtIntArray counts, indices;
    MeshInput cage;
    for (int j = 0; j < along; ++j)
        for (int i = 0; i < around; ++i)
        {
            const double angle = 2.0 * M_PI * i / around, small = 2.0 * M_PI * j / along, side = 1.5 + 0.5 * std::cos(small);
            cage.points.push_back(GfVec3f(float(side * std::cos(angle)), float(side * std::sin(angle)), float(0.5 * std::sin(small))));
            const int a = j * around + i, b = j * around + (i + 1) % around;
            const int c = (j + 1) % along * around + (i + 1) % around, d = (j + 1) % along * around + i;
            counts.push_back(4);
            for (const int p : {a, b, c, d})
                indices.push_back(p);
            cage.triangles.push_back(GfVec3i(a, b, c));
            cage.triangles.push_back(GfVec3i(a, c, d));
            cage.triangleFaces.insert(cage.triangleFaces.end(), 2, a);
            cage.trianglePolygons.insert(cage.trianglePolygons.end(), 2, a);
        }
    const PxOsdMeshTopology topology(PxOsdOpenSubdivTokens->catmullClark, PxOsdOpenSubdivTokens->rightHanded, counts, indices);
    Mesh mesh;
    mesh.setSurface(std::make_shared<Subdivision>(SubdivisionTopology::create(topology, cage), cage));
    CurvatureCache cache;
    for (const int level : {0, 1, 3})
    {
        mesh.refine(level);
        Corners corners;
        for (const GfVec3i& t : mesh.triangles())
            for (int k = 0; k < 3; ++k)
                corners.push_back(GfVec3d(mesh.points()[size_t(t[k])]));
        double scale = 0.0;
        const auto found = findIn(&cache, mesh, 1.0, &scale);
        check(found && scale == 1.0, "level " + std::to_string(level));
        if (found)
            checkRing(corners, *found, "a refined one");
        check(findIn(&cache, mesh, 5.0, &scale) && scale == 4.0, "its scale keeps the period a power of two: " + text(scale));
    }
}

// The ball of an eye goes by its lids, whatever the axis is, and a ball alone by the axis.
void testEye()
{
    const auto ballAt = [](const GfVec3d& middle, double size) {
        Corners ball = sheetOf(16, 10, [=](double u, double v) {
            const double angle = 2.0 * M_PI * (std::lround(u * 16) % 16) / 16, up = M_PI * (v - 0.5);
            const double side = v == 0.0 || v == 1.0 ? 0.0 : std::cos(up);
            return middle + GfVec3d(side * std::cos(angle), side * std::sin(angle), std::sin(up)) * size;
        });
        return ball;
    };
    const GfVec3d axis = GfVec3d(1, 0.2, 0.1).GetNormalized();
    Corners head = tube(32, 40);
    const size_t first = head.size() / 3;
    for (const GfVec3d& middle : {GfVec3d(0, 0.45, 0.3), GfVec3d(0, 5, 0)})
        for (const GfVec3d& p : ballAt(middle, 0.15))
            head.push_back(p);
    const CurvatureNumbers found = numbersAlongCurvature(head, axis, false, true, kGoOn);
    const std::vector<Slope> slopes = slopesOf(head, found.ofCorners);
    double least = 1.0, off = 0.0;
    size_t plain = 0;
    for (size_t t = first; t < slopes.size(); ++t)
    {
        const GfVec3d normal = GfCross(head[3 * t + 1] - head[3 * t], head[3 * t + 2] - head[3 * t]);
        if (normal.GetLength() < 1e-9)
            continue;
        const auto along = [&](const GfVec3d& way) { return way - normal * (GfDot(way, normal) / normal.GetLengthSq()); };
        if (slopes[t].middle[1] < 2.0)
            least = std::min(least, std::abs(GfDot(slopes[t].way, along(GfVec3d(0, 0, 1))) / std::max(along(GfVec3d(0, 0, 1)).GetLengthSq(), 1e-9)));
        else
            off = std::max(off, (slopes[t].way - along(axis)).GetLength()), plain += size_t(found.isPlain[t]);
    }
    check(least > 0.9, "a ball in a tube has the lines of the tube: " + text(least));
    check(off < 1e-6 && plain > 200, "and one far from it those of the axis: " + text(off));
}

// A fine mesh has the lines of a coarse one, and does not take forever.
void testLarge()
{
    const Corners corners = tube(300, 500, 0.8);
    int asked = 0;
    const CurvatureNumbers found = numbersAlongCurvature(corners, kAxis, false, true, [&] { return ++asked < 0; });
    double least = 1.0;
    for (const Slope& slope : slopesOf(corners, found.ofCorners))
        least = std::min(least, std::abs(GfDot(slope.way.GetNormalized(), GfVec3d(0.8 * std::cos(slope.middle[2]), 0, 1).GetNormalized())));
    check(least > 0.9, "150000 points have rings: " + text(least));
    check(asked < 1000, "after " + std::to_string(asked) + " steps");

    // One that is too large has the planes, at once.
    const Corners larger = tube(600, 501, 0.8);
    asked = 0;
    const CurvatureNumbers plain = numbersAlongCurvature(larger, kAxis, false, true, [&] { return ++asked < 0; });
    check(asked == 0 && plain.isPlain[0] && plain.ofCorners[5] == GfDot(larger[5], kAxis), "300600 points have planes");
}

// What was found is kept as long as it is asked for.
void testCache()
{
    const auto meshOf = [](double bend, double shift) {
        const Corners corners = tube(20, 24, bend);
        MeshInput input;
        for (size_t i = 0; i < corners.size(); ++i)
        {
            input.points.push_back(GfVec3f(corners[i] + GfVec3d(0, shift * corners[i][2] * corners[i][2], 0)));
            input.rest.push_back(GfVec3f(corners[i]));
            if (i % 3 == 0)
                input.triangles.push_back(GfVec3i(int(i), int(i) + 1, int(i) + 2));
        }
        Mesh mesh;
        mesh.build(input);
        return mesh;
    };
    CurvatureCache cache;
    double scale = 0.0;
    int asked = 0;
    const auto count = [&] { return ++asked < 0; };
    const Mesh first = meshOf(0.4, 0.0);
    const auto one = findIn(&cache, first, 1.0, &scale, kAxis, count);
    check(asked > 0, "the first time it is computed");
    for (int i = 1; i < 12; ++i)
    {
        asked = 0;
        const Mesh moved = meshOf(0.4, 0.05 * i);
        const auto other = findIn(&cache, moved, 1.0, &scale, kAxis, count);
        check(other == one && asked == 0, "a mesh that moves has what it had");
        cache.endPicture();
    }
    const auto larger = findIn(&cache, first, 5.0, &scale, kAxis, count);
    check(asked == 0 && larger == one && isNear(scale, 5.0, 1e-9), "a larger one has the same, and a scale: " + text(scale));
    check(findIn(&cache, first, 1.0, &scale, GfVec3d(1, 0, 0), count) != one && asked > 0, "another axis is another");
    asked = 0;
    const Mesh another = meshOf(0.5, 0.0);
    findIn(&cache, another, 1.0, &scale, kAxis, count);
    check(asked > 0, "and so is another rest");
    for (int i = 0; i < 6; ++i)
        cache.endPicture();
    asked = 0;
    findIn(&cache, first, 1.0, &scale, kAxis, count);
    check(asked > 0, "what nobody asks for is forgotten");
    CurvatureCache other;
    check(!findIn(&other, first, 1.0, &scale, kAxis, [] { return true; }), "it stops when it is told to");
}

// In a picture: as much ink as is due, and lines that go around.
void testPicture()
{
    const Corners corners = tube(48, 60);
    MeshInput input;
    const GfMatrix4d lying = GfMatrix4d().SetRotate(GfRotation(GfVec3d(0, 1, 0), 90.0));
    for (size_t i = 0; i < corners.size(); ++i)
    {
        input.points.push_back(GfVec3f(lying.Transform(corners[i])));
        if (i % 3 == 0)
            input.triangles.push_back(GfVec3i(int(i), int(i) + 1, int(i) + 2));
    }
    GfVec3d light = GfVec3d(0.2, 0.9, 0.3).GetNormalized();
    const auto draw = [&](bool isCurved, bool isCrossed, SurfaceMarks kind = SurfaceMarks::kEngraving, int size = 400) {
        Scene scene;
        const auto mesh = std::make_shared<Mesh>();
        mesh->build(input);
        Placement placement;
        placement.instances = {GfMatrix4d(1.0)};
        placement.styles = {{}};
        placement.styles[0].marks.marks = kind;
        placement.styles[0].marks.spacing = 9.0f;
        placement.styles[0].marks.along = isCurved ? MarksAlong::kCurvature : MarksAlong::kPlanes;
        placement.styles[0].marks.isCrossed = isCrossed;
        placement.instanceStyles = {0};
        scene.setMesh(SdfPath("/Tube"), mesh, placement);
        scene.applyEdits();
        Frame frame = frameOf(size, size);
        frame.settings.styles.referenceHeight = 0.0f;
        frame.settings.styles.line.show = false;
        frame.settings.pickSurfaces = false;
        frame.settings.markLight = light;
        Image image;
        RenderStats stats;
        check(render(scene, frame, kGoOn, &image, &stats), "a picture is drawn");
        return image;
    };
    // How much the ink changes from a pixel to the next, along a row and up a column.
    const auto changes = [](const Image& image) {
        GfVec2d sum(0.0);
        const auto ink = [&](int x, int y) { return double(image.color[4 * (size_t(y) * size_t(image.width) + size_t(x)) + 3]); };
        for (int y = image.height * 2 / 5; y < image.height * 3 / 5; ++y)
            for (int x = image.width / 5; x < image.width * 4 / 5; ++x)
                sum += GfVec2d(std::abs(ink(x + 1, y) - ink(x, y)), std::abs(ink(x, y + 1) - ink(x, y)));
        return sum;
    };
    const auto inkOf = [](const Image& image) {
        double sum = 0.0;
        for (size_t i = 3; i < image.color.size(); i += 4)
            sum += double(image.color[i]);
        return sum / double(image.width * image.height);
    };
    const Image planes = draw(false, false), rings = draw(true, false), crossed = draw(true, true);
    const GfVec2d ofPlanes = changes(planes), ofRings = changes(rings);
    check(ofPlanes[1] > ofPlanes[0], "the planes of the usual axis cut a tube that lies along it");
    check(ofRings[0] > 4.0 * ofRings[1], "and rings go around it: " + text(ofRings[0]) + " and " + text(ofRings[1]));
    check(isNear(inkOf(rings), inkOf(planes), 0.02), "there is as much ink: " + text(inkOf(rings)) + " and " + text(inkOf(planes)));
    check(changes(crossed)[1] > 1.5 * ofRings[1], "crossed lines go along it");

    // The same in strokes, which have ends, too.
    const Image straight = draw(false, false, SurfaceMarks::kHatching), strokes = draw(true, false, SurfaceMarks::kHatching);
    const GfVec2d ofStraight = changes(straight), ofStrokes = changes(strokes);
    check(ofStraight[1] > ofStraight[0] && ofStrokes[0] > 2.0 * ofStrokes[1],
          "strokes go around it: " + text(ofStrokes[0]) + " and " + text(ofStrokes[1]));
    check(isNear(inkOf(strokes), inkOf(straight), 0.03), "with as much ink: " + text(inkOf(strokes)) + " and " + text(inkOf(straight)));
    check(draw(true, false, SurfaceMarks::kDots).color == draw(false, false, SurfaceMarks::kDots).color, "dots do not go by it");

    // A ring that lies on the picture, in a light that is the same all around: as many lines in each part of it.
    input = MeshInput();
    const Corners around = ring(80, 40);
    for (size_t i = 0; i < around.size(); ++i)
    {
        input.points.push_back(GfVec3f(around[i] * 0.95));
        if (i % 3 == 0)
            input.triangles.push_back(GfVec3i(int(i), int(i) + 1, int(i) + 2));
    }
    light = GfVec3d(0, 0, -1);
    for (const SurfaceMarks kind : {SurfaceMarks::kEngraving, SurfaceMarks::kHatching})
    {
        const Image image = draw(true, false, kind, 600);
        std::vector<double> parts(8, 0.0);
        double last = 0.0;
        for (int i = 0; i <= 8000; ++i)
        {
            const double angle = 2.0 * M_PI * i / 8000.0;
            const int x = int(300.0 + 150.0 * 1.45 * std::cos(angle)), y = int(300.0 + 150.0 * 1.45 * std::sin(angle));
            const double ink = double(image.color[4 * (size_t(y) * 600 + size_t(x)) + 3]);
            if (i > 0)
                parts[size_t((i - 1) / 1000)] += std::abs(ink - last);
            last = ink;
        }
        const auto [low, high] = std::minmax_element(parts.begin(), parts.end());
        check(*low > 0.75 * *high && *low > 5.0, "a ring is the same all around: " + text(*low) + " to " + text(*high));
    }
}

// A tube that bends keeps its lines, as they go by its rest.
void testMoving()
{
    const auto draw = [](double bend, bool hasRest, SurfaceMarks kind) {
        const Corners now = tube(32, 60, bend), rest = tube(32, 60);
        MeshInput input;
        for (size_t i = 0; i < now.size(); ++i)
        {
            input.points.push_back(GfVec3f(float(now[i][2]) * 0.8f, float(now[i][0]), float(now[i][1])));
            if (hasRest)
                input.rest.push_back(GfVec3f(float(rest[i][2]) * 0.8f, float(rest[i][0]), float(rest[i][1])));
            if (i % 3 == 0)
                input.triangles.push_back(GfVec3i(int(i), int(i) + 1, int(i) + 2));
        }
        Scene scene;
        const auto mesh = std::make_shared<Mesh>();
        mesh->build(input);
        Placement placement;
        placement.instances = {GfMatrix4d(1.0)};
        placement.styles = {{}};
        placement.styles[0].marks.marks = kind;
        placement.styles[0].marks.spacing = 12.0f;
        placement.styles[0].marks.along = MarksAlong::kCurvature;
        placement.instanceStyles = {0};
        scene.setMesh(SdfPath("/Tube"), mesh, placement);
        scene.applyEdits();
        Frame frame = frameOf(400, 400);
        frame.settings.styles.referenceHeight = 0.0f;
        frame.settings.styles.line.show = false;
        frame.settings.pickSurfaces = false;
        frame.settings.markLight = GfVec3d(0.2, 0.9, 0.3).GetNormalized();
        Image image;
        RenderStats stats;
        check(render(scene, frame, kGoOn, &image, &stats), "a picture is drawn");
        return image;
    };
    for (const SurfaceMarks kind : {SurfaceMarks::kEngraving, SurfaceMarks::kHatching})
    {
        double changed = 0.0, ink = 0.0;
        const Image one = draw(0.20, true, kind), other = draw(0.21, true, kind);
        for (size_t i = 3; i < one.color.size(); i += 4)
        {
            changed += std::abs(double(one.color[i] - other.color[i]));
            ink += double(one.color[i]);
        }
        check(ink > 1000.0 && changed < 0.12 * ink, "bending a little changes little: " + text(changed / ink));
    }
}

}  // namespace

int main(int argc, char** argv)
{
    const std::map<std::string, void (*)()> cases = {{"tube", testTube}, {"flat", testFlat},   {"edges", testEdges}, {"egg", testEgg},
                                                     {"parts", testParts}, {"size", testSize}, {"odd", testOdd},     {"cage", testCage},
                                                     {"cache", testCache}, {"picture", testPicture}, {"ring", testRing}, {"eye", testEye},
                                                     {"large", testLarge}, {"moving", testMoving}};
    const auto found = argc > 1 ? cases.find(argv[1]) : cases.end();
    if (found == cases.end())
    {
        std::fprintf(stderr, "usage: curvature_test <case>\n");
        return 2;
    }
    found->second();
    return failures == 0 ? 0 : 1;
}
