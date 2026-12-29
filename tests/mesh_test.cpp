// What meshes of real files are like: faces with many corners, with bays and with points on a line, and
// points that are at one place but for rounding.
#include "core/mesh.h"
#include "core/polygon.h"
#include "viewport.h"

#include <cmath>
#include <functional>
#include <map>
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
        {"shared", testShared},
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
