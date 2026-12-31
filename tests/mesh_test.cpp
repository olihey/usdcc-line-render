// What meshes of real files are like: faces with many corners, with bays and with points on a line, and
// points that are at one place but for rounding.
#include "core/mesh.h"
#include "core/polygon.h"
#include "core/refinement.h"
#include "core/subdivision.h"
#include "viewport.h"

#include <pxr/base/work/threadLimits.h>
#include <pxr/imaging/pxOsd/refinerFactory.h>
#include <pxr/imaging/pxOsd/tokens.h>

#include <opensubdiv/far/primvarRefiner.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <random>
#include <set>

namespace {

GfVec3d areaOf(const VtVec3fArray& points, const GfVec3i& t)
{
    const GfVec3d a(points.cdata()[t[0]]), b(points.cdata()[t[1]]), c(points.cdata()[t[2]]);
    return 0.5 * GfCross(b - a, c - a);
}

// One face, cut: whether the triangles cover it exactly once, and have all its sides.
void checkFace(const char* name, const std::vector<GfVec2f>& outline, double area, bool leftHanded = false)
{
    // On a slanted plane, so that nothing depends on an axis.
    const GfVec3f u(0.36f, 0.48f, -0.8f), v(-0.8f, 0.6f, 0.0f);
    usdcc_npr::Polygons polygons;
    VtVec3fArray points;
    for (const GfVec2f& p : outline)
    {
        polygons.indices.push_back(int(points.size()));
        points.push_back(u * p[0] + v * p[1] + GfVec3f(3, 4, 5));
    }
    polygons.counts = {int(outline.size())};
    polygons.leftHanded = leftHanded;
    VtVec3iArray triangles;
    std::vector<int> faces;
    usdcc_npr::triangulate(polygons, points, &triangles, &faces);

    const GfVec3d normal = GfVec3d(GfCross(u, v)) * (leftHanded ? -1.0 : 1.0);
    double sum = 0.0, smallest = HUGE_VAL;
    std::set<std::pair<int, int>> sides;
    for (const GfVec3i& t : triangles)
    {
        const double part = GfDot(areaOf(points, t), normal);
        sum += part;
        smallest = std::min(smallest, part);
        for (int i = 0; i < 3; ++i)
            sides.insert({t[i], t[(i + 1) % 3]});
    }
    // None is turned over and the sum is right, so none covers what is outside.
    bool ok = std::abs(sum - area) < 1e-4 * area && smallest > 0.0;
    const int n = int(outline.size());
    for (int i = 0; i < n; ++i)
        ok = ok && sides.count(leftHanded ? std::make_pair((i + 1) % n, i) : std::make_pair(i, (i + 1) % n));
    check(ok, std::string(name) + ": " + std::to_string(triangles.size()) + " triangles, area " + std::to_string(sum));
}

void testPolygons()
{
    std::printf("-- polygons\n");
    checkFace("square", {{0, 0}, {1, 0}, {1, 1}, {0, 1}}, 1.0);
    checkFace("arrow with four corners", {{0, 0}, {2, 2}, {0, 1}, {-2, 2}}, 2.0);
    checkFace("the same from another corner", {{2, 2}, {0, 1}, {-2, 2}, {0, 0}}, 2.0);
    checkFace("L", {{0, 0}, {3, 0}, {3, 1}, {1, 1}, {1, 3}, {0, 3}}, 5.0);
    checkFace("L, left-handed", {{0, 0}, {3, 0}, {3, 1}, {1, 1}, {1, 3}, {0, 3}}, 5.0, true);
    checkFace("wall with points on its lower side",
              {{0, 0}, {1, 0}, {2, 0}, {3, 0}, {4, 0}, {5, 0}, {5, 1}, {0, 1}}, 5.0);
    checkFace("triangle with points on all sides",
              {{0, 0}, {1, 0}, {2, 0}, {3, 0}, {2, 1}, {1, 2}, {0, 3}, {0, 2}, {0, 1}}, 4.5);
    checkFace("frame, its hole joined by a cut",
              {{0, 0}, {4, 0}, {4, 4}, {0, 4}, {0, 0}, {1, 1}, {1, 3}, {3, 3}, {3, 1}, {1, 1}}, 12.0);
    std::vector<GfVec2f> gear;
    for (int i = 0; i < 400; ++i)
    {
        const double r = i % 4 < 2 ? 1.0 : 0.8, a = 2.0 * M_PI * i / 400;
        gear.push_back(GfVec2f(float(r * std::cos(a)), float(r * std::sin(a))));
    }
    double area = 0.0;
    for (size_t i = 0; i < gear.size(); ++i)
    {
        const GfVec2f &p = gear[i], &q = gear[(i + 1) % gear.size()];
        area += 0.5 * (double(p[0]) * q[1] - double(p[1]) * q[0]);
    }
    checkFace("gear", gear, area);

    // What makes no sense must not do harm.
    usdcc_npr::Polygons broken;
    broken.counts = {2, 5, 4, -1, 3};
    broken.indices = {0, 1, 0, 1, 2, 99, -3, 0, 0, 0, 0, 1, 2};
    VtVec3iArray triangles;
    std::vector<int> faces;
    usdcc_npr::triangulate(broken, {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}, &triangles, &faces);
    check(triangles.size() == faces.size(), "broken faces do no harm");
}

void testWelding()
{
    std::printf("-- welding\n");
    // A tube whose last points come from an angle of 2 pi.
    const int n = 32;
    usdcc_npr::MeshInput input;
    for (int i = 0; i <= n; ++i)
        for (const float z : {0.0f, 1.0f})
        {
            const float a = float(i) * float(2.0 * M_PI) / float(n);
            input.points.push_back(GfVec3f(5.0f * std::cos(a), 5.0f * std::sin(a), z));
        }
    for (int i = 0; i < n; ++i)
        for (const GfVec3i& t : {GfVec3i(2 * i, 2 * i + 2, 2 * i + 3), GfVec3i(2 * i, 2 * i + 3, 2 * i + 1)})
        {
            input.triangles.push_back(t);
            input.triangleFaces.push_back(i);
        }
    const auto borders = [&] {
        usdcc_npr::Mesh mesh;
        mesh.build(input);
        return std::count_if(mesh.edges().begin(), mesh.edges().end(),
                             [](const usdcc_npr::Edge& edge) { return edge.kinds & usdcc_npr::kEdgeBorder; });
    };
    check(input.points[1] != input.points[size_t(2 * n + 1)], "the ends of the circle differ");
    check(borders() == 2 * n, "a tube has no border along its seam: " + std::to_string(borders()));
    // A gap that is really there stays, however small it looks.
    for (int i = 0; i < 2; ++i)
        input.points[size_t(2 * n + i)][1] -= 1e-4f;
    check(borders() == 2 * n + 2, "but a real gap has: " + std::to_string(borders()));

    std::vector<GfVec3f> points;
    for (int i = 0; i < 10; ++i)
        points.push_back(GfVec3f(100000.0f + float(i) * 0.0625f, 0, 0));
    const std::vector<int> weld = usdcc_npr::weldPoints(points.data(), points.size());
    check(std::set<int>(weld.begin(), weld.end()).size() == 10, "a small mesh far away keeps its points");
    const std::vector<GfVec3f> same(5, GfVec3f(0));
    check(usdcc_npr::weldPoints(same.data(), 5) == std::vector<int>(5, 0), "points at the origin are one");
}

// Many points are welded by all threads: as one after the other would be.
void testManyPoints()
{
    std::printf("-- many points\n");
    constexpr double kSame = 1e-3;
    std::mt19937 random(7);
    std::uniform_real_distribution<float> place(-1.0f, 1.0f), off(-1.2e-3f, 1.2e-3f);
    std::vector<GfVec3f> points;
    // Alone, in pairs that are just near enough or not, in rows of which only the next is near, and all at one place.
    for (int i = 0; i < 30000; ++i)
        points.push_back(GfVec3f(place(random), place(random), place(random)));
    for (int i = 0; i < 9000; ++i)
        points.push_back(points[size_t(3 * i)] + GfVec3f(off(random), off(random) * 0.3f, 0.0f));
    for (int i = 0; i < 2000; ++i)
        points.push_back(GfVec3f(0.5f + 0.0007f * float(i % 50), 0.04f * float(i / 50) - 1.0f, 0.25f));
    points.insert(points.end(), 3000, GfVec3f(0.125f));
    std::shuffle(points.begin(), points.end(), random);

    std::vector<int> expected;
    std::multimap<float, int> firsts;  // by x
    for (size_t i = 0; i < points.size(); ++i)
    {
        int first = int(i);
        const auto end = firsts.upper_bound(points[i][0] + 2e-3f);
        for (auto other = firsts.lower_bound(points[i][0] - 2e-3f); other != end; ++other)
            if ((GfVec3d(points[size_t(other->second)]) - GfVec3d(points[i])).GetLengthSq() <= kSame * kSame)
                first = std::min(first, other->second);
        expected.push_back(first);
        if (first == int(i))
            firsts.insert({points[i][0], first});
    }
    check(firsts.size() > 30000 && firsts.size() < 39000, "some are near others: " + std::to_string(firsts.size()));
    check(usdcc_npr::weldPoints(points.data(), points.size(), kSame) == expected, "each becomes the first near it");
}

// A sheet with holes, faces of three to five sides, and creases and corners of any sharpness. Its points are uneven.
struct Cage
{
    PxOsdMeshTopology topology;
    VtVec3fArray points;
};

Cage makeCage(const TfToken& scheme, bool onlyTriangles, const TfToken& creaseMethod, unsigned seed)
{
    constexpr int kSize = 12;
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> part(0.0f, 1.0f);
    Cage cage;
    for (int y = 0; y <= kSize; ++y)
        for (int x = 0; x <= kSize; ++x)
            cage.points.push_back(GfVec3f(float(x) + 0.4f * part(random), float(y) + 0.4f * part(random),
                                          1.5f * part(random)));
    VtIntArray counts, indices, holes, corners, creases, creaseLengths;
    VtFloatArray cornerSharpness, creaseSharpness;
    const auto face = [&](const std::vector<int>& points) {
        counts.push_back(int(points.size()));
        for (const int point : points)
            indices.push_back(point);
    };
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
        {
            const int a = y * (kSize + 1) + x, b = a + 1, c = b + kSize + 1, d = a + kSize + 1;
            const float kind = part(random);
            if (kind < 0.05f)
                continue;
            if (onlyTriangles || kind < 0.2f)
            {
                face({a, b, c});
                face({a, c, d});
            }
            else if (kind < 0.3f)
            {
                // Its middle is a point of its own, with three or five edges.
                cage.points.push_back(0.25f * (cage.points[size_t(a)] + cage.points[size_t(b)] +
                                               cage.points[size_t(c)] + cage.points[size_t(d)]));
                const int middle = int(cage.points.size()) - 1;
                face({a, b, middle});
                face({b, c, middle});
                face({c, d, a, middle});
            }
            else
                face({a, b, c, d});
            if (kind > 0.97f)
                holes.push_back(int(counts.size()) - 1);
        }
    const float sharpness[] = {0.3f, 1.0f, 1.7f, 2.5f, 10.0f};
    for (int i = 0; i < 12; ++i)
    {
        const int start = int(part(random) * float(kSize)) * (kSize + 1) + int(part(random) * float(kSize - 1));
        creases.push_back(start);
        creases.push_back(start + 1);
        creases.push_back(start + 2);
        creaseLengths.push_back(3);
        creaseSharpness.push_back(sharpness[i % 5]);
        corners.push_back(int(part(random) * float(kSize * kSize)));
        cornerSharpness.push_back(sharpness[(i + 2) % 5]);
    }
    const PxOsdSubdivTags tags(PxOsdOpenSubdivTokens->edgeAndCorner, PxOsdOpenSubdivTokens->cornersPlus1, creaseMethod,
                               PxOsdOpenSubdivTokens->catmullClark, creases, creaseLengths, creaseSharpness, corners,
                               cornerSharpness);
    cage.topology = PxOsdMeshTopology(scheme, PxOsdOpenSubdivTokens->rightHanded, counts, indices, holes, tags);
    return cage;
}

struct ReferencePoint
{
    GfVec3d p{0.0};

    void Clear(void* = nullptr) { p = GfVec3d(0.0); }
    void AddWithWeight(const ReferencePoint& other, double weight) { p += other.p * weight; }
};

bool isSame(const GfVec3d& a, const GfVec3d& b) { return std::memcmp(a.data(), b.data(), sizeof(double) * 3) == 0; }

// The points and limits of a surface are those of OpenSubdiv, to the last bit.
void testRefinement()
{
    std::printf("-- refinement\n");
    const auto& tokens = PxOsdOpenSubdivTokens;
    for (const TfToken& scheme : {tokens->catmullClark, tokens->loop, tokens->bilinear})
        for (const TfToken& method : {tokens->uniform, tokens->chaikin})
            for (const unsigned seed : {1u, 2u, 3u})
            {
                const Cage cage = makeCage(scheme, scheme == tokens->loop, method, seed);
                const auto refiner = PxOsdRefinerFactory::Create(cage.topology);
                if (!refiner)
                {
                    check(false, "OpenSubdiv takes the cage");
                    continue;
                }
                constexpr int kLevels = 4;
                OpenSubdiv::Far::TopologyRefiner::UniformOptions options(kLevels);
                options.fullTopologyInLastLevel = true;
                refiner->RefineUniform(options);
                const OpenSubdiv::Far::PrimvarRefinerReal<double> reference(*refiner);
                std::vector<ReferencePoint> expected(size_t(refiner->GetLevel(0).GetNumVertices()));
                std::vector<GfVec3d> points;
                for (size_t i = 0; i < expected.size(); ++i)
                    points.push_back(expected[i].p = GfVec3d(cage.points.cdata()[i]));
                size_t different = 0;
                for (int level = 1; level <= kLevels; ++level)
                {
                    const size_t count = size_t(refiner->GetLevel(level).GetNumVertices());
                    std::vector<ReferencePoint> nextExpected(count);
                    reference.Interpolate(level, expected, nextExpected);
                    expected.swap(nextExpected);
                    std::vector<GfVec3d> next(count, GfVec3d(NAN));
                    usdcc_npr::refinePoints(*refiner, level, points.data(), next.data());
                    points.swap(next);
                    for (size_t i = 0; i < count; ++i)
                        different += !isSame(points[i], expected[i].p);
                }
                std::vector<ReferencePoint> places(points.size()), alongU(points.size()), alongV(points.size());
                reference.Limit(expected, places, alongU, alongV);
                // Some of them, in another order.
                std::vector<int> wanted;
                for (int i = int(points.size()) - 1; i >= 0; i -= 2)
                    wanted.push_back(i);
                std::vector<char> isRight(wanted.size(), 0);
                usdcc_npr::findLimits(*refiner, points.data(), wanted.data(), wanted.size(),
                                      [&](size_t i, const GfVec3d& place, const GfVec3d& u, const GfVec3d& v) {
                                          const size_t point = size_t(wanted[i]);
                                          isRight[i] = isSame(place, places[point].p) && isSame(u, alongU[point].p) &&
                                                       isSame(v, alongV[point].p);
                                      });
                const auto wrong = std::count(isRight.begin(), isRight.end(), 0);
                check(different == 0 && wrong == 0,
                      scheme.GetString() + ", " + method.GetString() + ": " + std::to_string(points.size()) +
                          " points, " + std::to_string(different) + " and " + std::to_string(wrong) + " limits differ");
            }
}

template <class List>
bool isSameList(const List& a, const List& b)
{
    return a.size() == b.size() && (a.size() == 0 || std::memcmp(a.data(), b.data(), a.size() * sizeof(a[0])) == 0);
}

// A mesh is the same whether one thread builds it or many do.
void testThreads()
{
    std::printf("-- threads\n");
    Cage cage = makeCage(PxOsdOpenSubdivTokens->catmullClark, false, PxOsdOpenSubdivTokens->uniform, 5);
    usdcc_npr::MeshInput input;
    input.points = cage.points;
    usdcc_npr::Polygons polygons;
    polygons.counts = cage.topology.GetFaceVertexCounts();
    polygons.indices = cage.topology.GetFaceVertexIndices();
    usdcc_npr::triangulate(polygons, input.points, &input.triangles, &input.triangleFaces);
    for (size_t face = 0; face < polygons.counts.size(); ++face)
        input.faceParts.push_back(int(face % 7) - 1);
    input.sharpPairs = {0, 1, 1, 2};
    input.forcedPairs = {20, 21, 3, 90};
    usdcc_npr::TextureCoordinates coordinates;
    coordinates.name = TfToken("st");
    for (const int point : polygons.indices)
        coordinates.faceCorners.push_back(GfVec2f(cage.points.cdata()[point][0], cage.points.cdata()[point][1]));
    input.coordinates = {coordinates};
    const auto topology = usdcc_npr::SubdivisionTopology::create(cage.topology, input);
    if (!topology)
        return check(false, "OpenSubdiv takes the cage");
    const auto surface = std::make_shared<usdcc_npr::Subdivision>(topology, input);

    for (const double tolerance : {0.0, 2e-4})
    {
        const auto build = [&](unsigned threads) {
            WorkSetConcurrencyLimit(threads);
            usdcc_npr::Mesh mesh;
            mesh.setSurface(surface);
            mesh.refine(5, tolerance);
            return mesh.geometry();
        };
        const auto one = build(1), many = build(unsigned(std::max<size_t>(8, WorkGetPhysicalConcurrencyLimit())));
        check(one->triangles().size() > 50000, "a large mesh: " + std::to_string(one->triangles().size()));
        bool sameEdges = one->edges().size() == many->edges().size();
        for (size_t i = 0; sameEdges && i < one->edges().size(); ++i)
        {
            const usdcc_npr::Edge &a = one->edges()[i], &b = many->edges()[i];
            sameEdges = a.a == b.a && a.b == b.b && a.tri[0] == b.tri[0] && a.tri[1] == b.tri[1] &&
                        a.kinds == b.kinds && a.cosAngle == b.cosAngle && a.flipped == b.flipped;
        }
        check(sameEdges, "the same edges: " + std::to_string(one->edges().size()));
        bool sameSides = one->triangles().size() == many->triangles().size(), inOrder = true;
        for (int t = 0; sameSides && t < int(one->triangles().size()); ++t)
        {
            const GfVec3i& sides = many->edgesOf(t);
            sameSides = one->edgesOf(t) == sides;
            inOrder = inOrder && sides[0] < sides[1] && sides[1] < sides[2];
        }
        check(sameSides && inOrder, "the same edges of each triangle, in order");
        check(isSameList(one->points(), many->points()) && isSameList(one->normals(), many->normals()) &&
                  isSameList(one->triangles(), many->triangles()) &&
                  isSameList(one->triangleFaces(), many->triangleFaces()) &&
                  isSameList(one->triangleNormals(), many->triangleNormals()),
              "the same points and triangles");
        const GfVec2f *const a = one->findCoordinates(TfToken("st")), *const b = many->findCoordinates(TfToken("st"));
        check(a && b && std::memcmp(a, b, sizeof(GfVec2f) * 3 * one->triangles().size()) == 0,
              "and the same coordinates");
    }
}

void testPicture()
{
    std::printf("-- picture\n");
    // A U as one face, and a square behind it that shows in its bay.
    UsdStageRefPtr stage = newStage();
    const auto add = [&](const char* path, const VtVec3fArray& points) {
        UsdGeomMesh mesh = UsdGeomMesh::Define(stage, SdfPath(path));
        mesh.CreatePointsAttr().Set(points);
        VtIntArray indices(points.size());
        for (size_t i = 0; i < points.size(); ++i)
            indices[i] = int(i);
        mesh.CreateFaceVertexCountsAttr().Set(VtIntArray{int(points.size())});
        mesh.CreateFaceVertexIndicesAttr().Set(indices);
        mesh.CreateSubdivisionSchemeAttr().Set(UsdGeomTokens->none);
    };
    add("/U", {{-4, 4, 1}, {-4, -4, 1}, {4, -4, 1}, {4, 4, 1}, {2, 4, 1}, {2, -2, 1}, {-2, -2, 1}, {-2, 4, 1}});
    add("/Behind", {{-3, -3, 0}, {3, -3, 0}, {3, 1, 0}, {-3, 1, 0}});
    Viewport viewport(stage, SdfPath("/Camera"));
    const Result result = viewport.render();
    check(result.primId[at(100, 120)] >= 0, "a square behind shows in the bay of a U");
    check(result.primId[at(50, 120)] == -1 && result.primId[at(100, 40)] == -1, "and nowhere else");
    check(result.strokes == 2, "each with one line: " + std::to_string(result.strokes));
}

}  // namespace

// Meshes that are made from the same are one geometry, which is built once. The picture is that of meshes that each
// have their own.
void testShared()
{
    std::printf("-- shared\n");
    // A box, and a slanted face that goes through it: a mesh that meets itself.
    const auto shape = [](float size, int unused = 0) {
        VtVec3fArray points;
        for (int i = 0; i < 8; ++i)
            points.push_back(size * GfVec3f(i & 1 ? 1.0f : -1.0f, i & 2 ? 1.0f : -1.0f, i & 4 ? 1.0f : -1.0f));
        for (int i = 0; i < 4; ++i)
            points.push_back(size * GfVec3f(i == 1 || i == 2 ? 1.5f : -1.5f, i < 2 ? -1.5f : 1.5f, i < 2 ? 0.4f : -0.4f));
        // Points that no face has make another mesh of it that looks the same.
        for (int i = 0; i < unused; ++i)
            points.push_back(GfVec3f(0.01f * float(i), 0.0f, 0.0f));
        return points;
    };
    struct Scene
    {
        UsdStageRefPtr stage = newStage();
        std::vector<UsdGeomMesh> meshes;
    };
    const auto build = [&](bool same, bool twice) {
        Scene scene;
        const auto add = [&](const char* path, float size, const GfVec3d& place, bool turned = true) {
            UsdGeomMesh mesh = UsdGeomMesh::Define(scene.stage, SdfPath(path));
            mesh.CreatePointsAttr().Set(shape(size, same ? 0 : int(scene.meshes.size()) + 1));
            mesh.CreateFaceVertexCountsAttr().Set(VtIntArray(7, 4));
            mesh.CreateFaceVertexIndicesAttr().Set(VtIntArray{0, 2, 3, 1, 4, 5, 7, 6, 0, 1, 5, 4, 2, 6, 7, 3, 0, 4,
                                                              6, 2, 1, 3, 7, 5, 8, 9, 10, 11});
            mesh.CreateSubdivisionSchemeAttr().Set(UsdGeomTokens->none);
            if (turned)
            {
                UsdGeomXformCommonAPI(mesh).SetTranslate(place);
                UsdGeomXformCommonAPI(mesh).SetRotate(GfVec3f(30, 40, 0));
            }
            scene.meshes.push_back(mesh);
        };
        add("/A", 0.8f, GfVec3d(-2.5, 2, 0));
        add("/B", 0.8f, GfVec3d(2.5, 2, 0));
        // Through the first one.
        add("/C", 0.8f, GfVec3d(-1.8, 2.5, 0.3));
        add("/D", 0.4f, GfVec3d(0, -2.5, 0));
        // Where they are made, as a mesh is when it meets itself.
        if (twice)
            for (const char* const path : {"/E", "/F"})
                add(path, 0.8f, GfVec3d(0.0), false);
        return scene;
    };
    const auto fresh = [](const UsdStageRefPtr& stage) {
        Viewport viewport(stage, SdfPath("/Camera"));
        return viewport.render();
    };
    const auto isSame = [](const Result& a, const Result& b) {
        return a.color == b.color && a.primId == b.primId && a.depth == b.depth && a.segments == b.segments;
    };

    Scene scene = build(true, false);
    Viewport viewport(scene.stage, SdfPath("/Camera"));
    const Result first = viewport.render();
    check(first.built == 2, "three that are the same are built once, and one that is not: " + std::to_string(first.built));
    const Result apart = fresh(build(false, false).stage);
    check(apart.built == 4, "four that differ are built each: " + std::to_string(apart.built));
    check(first.strokes > 20 && isSame(first, apart),
          "and look the same, also where they meet themselves and each other: " + std::to_string(first.strokes));

    std::printf("-- changes\n");
    UsdAttribute const points = scene.meshes[1].GetPointsAttr();
    points.Set(shape(0.4f));
    const Result like = viewport.render();
    check(like.built == 0, "one that becomes like another takes what that one has: " + std::to_string(like.built));
    check(!isSame(like, first) && isSame(like, fresh(scene.stage)), "and only that one changes");
    points.Set(shape(0.6f));
    const Result alone = viewport.render();
    check(alone.built == 1, "one that becomes like none is built: " + std::to_string(alone.built));
    check(!isSame(alone, like) && isSame(alone, fresh(scene.stage)), "and the other one stays");
    points.Set(shape(0.8f));
    const Result back = viewport.render();
    check(back.built == 0 && isSame(back, first), "and back again: " + std::to_string(back.built));

    std::printf("-- at one place\n");
    const Result twice = fresh(build(true, true).stage);
    check(twice.built == 2, "two that are the same are built once: " + std::to_string(twice.built));
    check(isSame(twice, fresh(build(false, true).stage)), "and look like two that differ");
}

int main(int argc, char** argv)
{
    const std::string name = argc > 1 ? argv[1] : "";
    if (argc > 2)
        method = argv[2];
    const std::map<std::string, std::function<void()>> cases = {
        {"polygons", testPolygons}, {"welding", testWelding}, {"picture", testPicture},
        {"shared", testShared}, {"many_points", testManyPoints}, {"refinement", testRefinement},
        {"threads", testThreads},
    };
    const auto found = cases.find(name);
    if (found == cases.end())
    {
        std::printf("no case named '%s'\n", name.c_str());
        return 2;
    }
    found->second();
    std::printf("%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
