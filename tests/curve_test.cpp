// Curved surfaces: whether their triangles are as close as they claim, and whether pictures of them
// show the true shape at any size.
#include "core/mesh.h"
#include "core/subdivision.h"
#include "core/surface.h"
#include "viewport.h"

#include <pxr/imaging/pxOsd/tokens.h>
#include <pxr/usd/usdGeom/capsule.h>
#include <pxr/usd/usdGeom/cone.h>
#include <pxr/usd/usdGeom/cylinder.h>
#include <pxr/usd/usdGeom/pointInstancer.h>
#include <pxr/usd/usdGeom/sphere.h>
#include <pxr/usd/usdGeom/xform.h>

#include <functional>
#include <map>
#include <random>
#include <set>
#include <tuple>

namespace {

const SdfPath kCamera("/Camera");

struct Cage
{
    VtVec3fArray points;
    VtIntArray counts, indices;
    std::vector<int> sharp;
};

// A ring of `n` by `m` quads.
Cage torus(int n, int m)
{
    Cage cage;
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < m; ++j)
        {
            const double a = 2.0 * M_PI * i / n, b = 2.0 * M_PI * j / m, r = 1.5 + 0.6 * std::cos(b);
            cage.points.push_back(GfVec3f(float(r * std::cos(a)), float(r * std::sin(a)), float(0.6 * std::sin(b))));
            cage.counts.push_back(4);
            for (const int index : {i * m + j, ((i + 1) % n) * m + j, ((i + 1) % n) * m + (j + 1) % m, i * m + (j + 1) % m})
                cage.indices.push_back(index);
        }
    return cage;
}

// A sheet of `n` by `n` quads with bumps nobody chose. With `split`, the middle column of points is there
// twice, so that the sheet is two that touch.
Cage sheet(int n, bool split, unsigned seed)
{
    std::mt19937 random(seed);
    Cage cage;
    std::vector<int> left, right;
    for (int x = 0; x <= n; ++x)
        for (int y = 0; y <= n; ++y)
        {
            const float bump = float(random() % 1000) * 0.0007f;
            left.push_back(int(cage.points.size()));
            right.push_back(left.back());
            cage.points.push_back(GfVec3f(float(x) * 0.37f, float(y) * 0.41f, bump));
            if (split && x == n / 2)
            {
                right.back() = int(cage.points.size());
                cage.points.push_back(GfVec3f(cage.points.back()));
            }
        }
    for (int x = 0; x < n; ++x)
        for (int y = 0; y < n; ++y)
        {
            const std::vector<int>& side = x == n / 2 ? right : left;
            cage.counts.push_back(4);
            for (const int index : {side[size_t(x * (n + 1) + y)], left[size_t((x + 1) * (n + 1) + y)],
                                    left[size_t((x + 1) * (n + 1) + y + 1)], side[size_t(x * (n + 1) + y + 1)]})
                cage.indices.push_back(index);
        }
    return cage;
}

// A box whose edges are held by points close to them, as modelers do: mostly large flat faces.
Cage heldBox(double size, double edge)
{
    const double at[4] = {-size, -size + edge, size - edge, size};
    Cage cage;
    std::map<std::tuple<int, int, int>, int> points;
    const auto point = [&](int axis, int side, int u, int v) {
        int c[3];
        c[axis] = side * 3;
        c[(axis + 1) % 3] = u;
        c[(axis + 2) % 3] = v;
        const auto [found, isNew] = points.emplace(std::make_tuple(c[0], c[1], c[2]), int(cage.points.size()));
        if (isNew)
            cage.points.push_back(GfVec3f(float(at[c[0]]), float(at[c[1]]), float(at[c[2]])));
        return found->second;
    };
    for (int axis = 0; axis < 3; ++axis)
        for (int side = 0; side < 2; ++side)
            for (int u = 0; u < 3; ++u)
                for (int v = 0; v < 3; ++v)
                {
                    int quad[4] = {point(axis, side, u, v), point(axis, side, u + 1, v), point(axis, side, u + 1, v + 1),
                                   point(axis, side, u, v + 1)};
                    if (side == 0)
                        std::swap(quad[1], quad[3]);
                    cage.counts.push_back(4);
                    for (const int index : quad)
                        cage.indices.push_back(index);
                }
    return cage;
}

// The same with two triangles for each quad, as the scheme "loop" needs them.
Cage triangulated(const Cage& cage)
{
    Cage result;
    result.points = cage.points;
    result.counts.assign(2 * cage.counts.size(), 3);
    for (size_t face = 0; face < cage.counts.size(); ++face)
        for (const int i : {0, 1, 2, 0, 2, 3})
            result.indices.push_back(cage.indices.cdata()[4 * face + size_t(i)]);
    return result;
}

std::shared_ptr<usdcc_npr::Subdivision> subdivide(const Cage& cage, usdcc_npr::MeshInput input = {})
{
    const bool isLoop = !cage.counts.empty() && cage.counts.cdata()[0] == 3;
    const TfToken& scheme = isLoop ? PxOsdOpenSubdivTokens->loop : PxOsdOpenSubdivTokens->catmullClark;
    const PxOsdMeshTopology topology(scheme, PxOsdOpenSubdivTokens->rightHanded, cage.counts, cage.indices);
    input.points = cage.points;
    input.smooth = true;
    for (size_t face = 0; face < cage.counts.size(); ++face)
        for (int i = 1; i + 1 < cage.counts.cdata()[face]; ++i)
        {
            const int* const corner = cage.indices.cdata() + size_t(cage.counts.cdata()[0]) * face;
            input.triangles.push_back(GfVec3i(corner[0], corner[i], corner[i + 1]));
            input.triangleFaces.push_back(int(face));
        }
    const auto shared = usdcc_npr::SubdivisionTopology::create(topology, input);
    return shared ? std::make_shared<usdcc_npr::Subdivision>(shared, input) : nullptr;
}

double distance(const GfVec3d& p, const GfVec3d& a, const GfVec3d& b, const GfVec3d& c)
{
    const GfVec3d normal = GfCross(b - a, c - a).GetNormalized();
    const GfVec3d corners[] = {a, b, c};
    bool inside = true;
    double nearest = HUGE_VAL;
    for (int i = 0; i < 3; ++i)
    {
        const GfVec3d from = corners[i], along = corners[(i + 1) % 3] - from;
        inside = inside && GfDot(GfCross(along, p - from), normal) >= 0.0;
        const double t = std::clamp(GfDot(p - from, along) / GfDot(along, along), 0.0, 1.0);
        nearest = std::min(nearest, (p - from - along * t).GetLength());
    }
    return inside ? std::abs(GfDot(p - a, normal)) : nearest;
}

// The largest distance from a point of one level to the triangles of a coarser one.
double measure(const usdcc_npr::MeshInput& fine, const usdcc_npr::MeshInput& coarse)
{
    double worst = 0.0;
    // Some of the points say enough.
    for (size_t i = 0; i < fine.points.size(); i += 1 + fine.points.size() / 1500)
    {
        const GfVec3d p(fine.points.cdata()[i]);
        double nearest = HUGE_VAL;
        for (const GfVec3i& t : coarse.triangles)
            nearest = std::min(nearest, distance(p, GfVec3d(coarse.points.cdata()[t[0]]), GfVec3d(coarse.points.cdata()[t[1]]),
                                                 GfVec3d(coarse.points.cdata()[t[2]])));
        worst = std::max(worst, nearest);
    }
    return worst;
}

void testError()
{
    std::printf("-- error\n");
    using Shape = usdcc_npr::RoundShape;
    const std::map<std::string, std::shared_ptr<usdcc_npr::Surface>> surfaces = {
        {"torus", subdivide(torus(8, 6))},
        {"coarse torus", subdivide(torus(4, 3))},
        {"sheet", subdivide(sheet(5, false, 1))},
        {"rough sheet", subdivide(sheet(4, false, 7))},
        {"cube", subdivide(heldBox(1.0, 0.6))},
        {"box with held edges", subdivide(heldBox(1.0, 0.1))},
        {"box with sharper edges", subdivide(heldBox(1.0, 0.02))},
        {"sphere", std::make_shared<Shape>(Shape::Kind::kSphere, 2, 0.0, 1.0, 1.0)},
        {"capsule", std::make_shared<Shape>(Shape::Kind::kCapsule, 0, 2.0, 1.0, 0.5)},
        {"cone", std::make_shared<Shape>(Shape::Kind::kCylinder, 1, 2.0, 1.0, 0.0)},
    };
    for (const auto& [name, surface] : surfaces)
    {
        const usdcc_npr::MeshInput fine = surface->tessellate(5);
        bool holds = true, inside = true;
        std::string numbers;
        for (int level = 0; level < 4; ++level)
        {
            const double found = measure(fine, surface->tessellate(level)), claimed = surface->error(level);
            holds = holds && found <= claimed * 1.0001;
            numbers += " " + std::to_string(found) + "/" + std::to_string(claimed);
        }
        for (const GfVec3f& p : fine.points)
            inside = inside && (surface->bounds().GetDistanceSquared(GfVec3d(p)) < 1e-10);
        check(holds, name + " is as close as it says:" + numbers);
        check(inside, "and inside its bounds");
    }
    // Points further apart on one side than on the other, but all in one plane.
    Cage flat = sheet(6, false, 1);
    for (GfVec3f& p : flat.points)
        p = GfVec3f(p[0] * p[0] * p[0], p[1] * p[1], 0.0f);
    const auto plane = subdivide(flat);
    check(plane->error(0) > 0.1 && plane->error(1) < 0.1 * plane->error(0), "a flat sheet needs few triangles inside");
}

// How many edges of each kind a mesh has.
std::map<uint32_t, int> kinds(const usdcc_npr::Mesh& mesh)
{
    std::map<uint32_t, int> result;
    for (const usdcc_npr::Edge& edge : mesh.edges())
        for (uint32_t bit = 1; bit <= usdcc_npr::kEdgeAngled; bit <<= 1)
            if (edge.kinds & bit)
                ++result[bit];
    return result;
}

void testEdges()
{
    std::printf("-- edges\n");
    for (unsigned seed = 1; seed <= 20; ++seed)
    {
        usdcc_npr::Mesh mesh;
        mesh.setSurface(subdivide(sheet(6, true, seed)));
        for (const int level : {0, 1, 3})
        {
            mesh.refine(level);
            std::map<uint32_t, int> found = kinds(mesh);
            const int pieces = 1 << level;
            const bool ok =
                found[usdcc_npr::kEdgeBorder] == 4 * 6 * pieces && found[usdcc_npr::kEdgeAngled] == 6 * pieces;
            if (!ok || seed == 1)
                check(ok, "a seam between split points stays closed on level " + std::to_string(level) + ": " +
                              std::to_string(found[usdcc_npr::kEdgeBorder]) + " borders, " +
                              std::to_string(found[usdcc_npr::kEdgeAngled]) + " at the seam");
        }
    }

    // Authored edges of the cage, each eight on level 3, and a line that no edge is under.
    usdcc_npr::MeshInput marks;
    marks.sharpPairs = {8, 15, 15, 22};
    marks.forcedPairs = {9, 16, 0, 40};
    marks.conditionalPairs = {10, 17};
    marks.suppressedPairs = {11, 18, 18, 25, 25, 32};
    usdcc_npr::Mesh mesh;
    mesh.setSurface(subdivide(sheet(6, false, 1), marks));
    mesh.refine(3);
    std::map<uint32_t, int> found = kinds(mesh);
    check(found[usdcc_npr::kEdgeSharp] == 16 && found[usdcc_npr::kEdgeForced] == 9 &&
              found[usdcc_npr::kEdgeConditional] == 8 && found[usdcc_npr::kEdgeSuppressed] == 24,
          "authored edges follow the surface");
    int largest = 0;
    for (const int face : mesh.triangleFaces())
        largest = std::max(largest, face);
    check(largest == 35 && mesh.triangleFaces().size() == 36 * 64 * 2, "triangles know their face of the cage");

    usdcc_npr::Mesh cylinder;
    using Shape = usdcc_npr::RoundShape;
    cylinder.setSurface(std::make_shared<Shape>(Shape::Kind::kCylinder, 2, 2.0, 1.0, 1.0));
    cylinder.refine(2);
    found = kinds(cylinder);
    check(found[usdcc_npr::kEdgeAngled] == 64 && found[usdcc_npr::kEdgeBorder] == 0 &&
              found[usdcc_npr::kEdgeNonManifold] == 0,
          "a cylinder is closed and has two rims of 32");
    for (const auto kind : {Shape::Kind::kSphere, Shape::Kind::kCapsule})
    {
        cylinder.setSurface(std::make_shared<Shape>(kind, 1, 2.0, 1.0, 1.0));
        cylinder.refine(3);
        found = kinds(cylinder);
        check(found[usdcc_npr::kEdgeAngled] + found[usdcc_npr::kEdgeBorder] + found[usdcc_npr::kEdgeNonManifold] == 0,
              "a sphere or capsule is closed and has no edges");
    }
    check(!subdivide({VtVec3fArray(3), {2}, {0, 1}, {}}), "a face of two points can't be refined");
}

// Surfaces with more triangles where they bend more.
void testAdaptive()
{
    std::printf("-- adaptive\n");
    // A ring that is far tighter on one side.
    Cage uneven = torus(12, 8);
    for (GfVec3f& p : uneven.points)
        p = GfVec3f(p[0] < 0.0f ? 8.0f * p[0] : p[0], p[1], p[2]);
    const Cage split = sheet(6, true, 3), box = heldBox(1.0, 0.02);
    struct Case
    {
        std::string name;
        Cage cage;
        int borders;  // rings of edges with one triangle
    };
    std::vector<Case> cases = {{"uneven torus", uneven, 0}, {"split sheet", split, 1}, {"held box", box, 0}};
    for (size_t i = 0; i < 3; ++i)
        cases.push_back({cases[i].name + " (loop)", triangulated(cases[i].cage), cases[i].borders});
    for (const Case& c : cases)
    {
        const auto surface = subdivide(c.cage);
        const usdcc_npr::MeshInput fine = surface->tessellate(5);
        for (const int level : {2, 3, 4})
        {
            const double tolerance = surface->error(level);
            const usdcc_npr::MeshInput adapted = surface->tessellate(level, tolerance);
            const size_t count = adapted.triangles.size(), all = surface->tessellate(level).triangles.size();
            const double found = measure(fine, adapted);
            usdcc_npr::Mesh mesh;
            mesh.setSurface(surface);
            mesh.refine(level, tolerance);

            // A gap would have a ring of its own.
            std::map<int, int> next;  // towards the first point of a ring
            const std::function<int(int)> ringOf = [&](int point) {
                const auto at = next.emplace(point, point).first;
                return at->second == point ? point : at->second = ringOf(at->second);
            };
            int flipped = 0;
            for (const usdcc_npr::Edge& edge : mesh.edges())
            {
                flipped += edge.flipped;
                if (edge.kinds & usdcc_npr::kEdgeBorder)
                    next[ringOf(edge.a)] = ringOf(edge.b);
            }
            int rings = 0;
            for (const auto& [point, to] : next)
                rings += point == to;
            check(found <= tolerance * 1.0001 && count <= all,
                  c.name + " on level " + std::to_string(level) + " is close enough: " + std::to_string(found) + "/" +
                      std::to_string(tolerance) + " with " + std::to_string(count) + " of " + std::to_string(all));
            check(rings == c.borders && flipped == 0 && kinds(mesh)[usdcc_npr::kEdgeNonManifold] == 0 &&
                      mesh.triangles().size() == count,
                  "and has no gaps: " + std::to_string(rings) + " rings");
        }
    }
    // The others bend everywhere, or are small where they don't. The inside of the ring is a saddle, which gets
    // more triangles. The egg has none, so it needs hardly more than it would without that.
    Cage egg = heldBox(1.0, 0.6);
    for (GfVec3f& p : egg.points)
        p[0] *= p[0] < 0.0f ? 8.0f : 1.0f;
    const auto shareOf = [](const Cage& cage) {
        const auto surface = subdivide(cage);
        return double(surface->tessellate(4, surface->error(4)).triangles.size()) /
               double(surface->tessellate(4).triangles.size());
    };
    for (const auto& [name, cage, most] :
         {std::tuple{"a ring", uneven, 0.75}, {"a ring (loop)", triangulated(uneven), 0.5}, {"an egg", egg, 0.75},
          {"an egg (loop)", triangulated(egg), 0.6}})
    {
        const double share = shareOf(cage);
        check(share < most, std::string(name) + " that is tight on one side needs a part of the triangles: " +
                                std::to_string(share));
    }

    // Authored edges are still edges of triangles.
    usdcc_npr::MeshInput marks;
    marks.sharpPairs = {8, 15, 15, 22};
    marks.conditionalPairs = {10, 17};
    marks.suppressedPairs = {11, 18, 18, 25, 25, 32};
    const auto marked = subdivide(sheet(6, false, 1), marks);
    const double tolerance = marked->error(4);
    const usdcc_npr::MeshInput adapted = marked->tessellate(4, tolerance);
    usdcc_npr::Mesh mesh;
    mesh.setSurface(marked);
    mesh.refine(4, tolerance);
    std::map<uint32_t, int> found = kinds(mesh);
    check(found[usdcc_npr::kEdgeSharp] > 0 && size_t(found[usdcc_npr::kEdgeSharp]) == adapted.sharpPairs.size() / 2 &&
              size_t(found[usdcc_npr::kEdgeConditional]) == adapted.conditionalPairs.size() / 2 &&
              size_t(found[usdcc_npr::kEdgeSuppressed]) == adapted.suppressedPairs.size() / 2,
          "authored edges follow it too");
    check(!mesh.needsLevel(4, tolerance) && mesh.needsLevel(4, 0.5 * tolerance) && mesh.needsLevel(3, tolerance),
          "another tolerance needs other triangles");
}

// Whether every line pixel is close to a circle around the middle, and lines are all along it.
bool isCircle(const Result& result, double radius)
{
    std::set<int> directions;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
        {
            if (result.color[at(x, y) * 4 + 3] < 0.05f)
                continue;
            const double dx = x + 0.5 - 0.5 * kSize, dy = y + 0.5 - 0.5 * kSize;
            // Half the line, half the diagonal of a pixel, and what the curve may be off.
            if (std::abs(std::hypot(dx, dy) - radius) > 0.75 + 0.71 + 0.15)
                return false;
            directions.insert(int(std::floor((std::atan2(dy, dx) + M_PI) / M_PI * 60.0)));
        }
    return directions.size() >= 120;
}

// The box around all lines, in the stage's units: left, bottom, right and top.
GfVec4d box(const Result& result)
{
    int x0 = kSize, y0 = kSize, x1 = -1, y1 = -1;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
            if (result.color[at(x, y) * 4 + 3] >= 0.25f)
            {
                x0 = std::min(x0, x), x1 = std::max(x1, x + 1);
                y0 = std::min(y0, y), y1 = std::max(y1, y + 1);
            }
    return (GfVec4d(x0 + 0.75, y0 + 0.75, x1 - 0.75, y1 - 0.75) - GfVec4d(0.5 * kSize)) / 20.0;
}

bool isNear(const GfVec4d& a, const GfVec4d& b) { return (a - b).GetLength() < 0.06; }

void testShapes()
{
    std::printf("-- shapes\n");
    UsdStageRefPtr stage = newStage();
    UsdGeomSphere sphere = UsdGeomSphere::Define(stage, SdfPath("/Sphere"));
    sphere.CreateRadiusAttr().Set(3.0);
    UsdGeomXformCommonAPI(sphere).SetRotate(GfVec3f(20, 33, 47));
    Viewport viewport(stage, kCamera);
    Result result = viewport.render();
    check(isCircle(result, 60.0), "a sphere is a circle of its radius");
    check(result.strokes == 1, "in one stroke: " + std::to_string(result.strokes));
    sphere.GetRadiusAttr().Set(4.0);
    check(isCircle(viewport.render(), 80.0), "also after an edit");
    stage->RemovePrim(SdfPath("/Sphere"));

    UsdGeomCone cone = UsdGeomCone::Define(stage, SdfPath("/Cone"));
    cone.CreateRadiusAttr().Set(2.0);
    cone.CreateHeightAttr().Set(6.0);
    cone.CreateAxisAttr().Set(UsdGeomTokens->y);
    result = viewport.render();
    check(isNear(box(result), GfVec4d(-2, -3, 2, 3)), "a cone upright");
    check(result.primId[at(98, 155)] >= 0 && result.primId[at(65, 155)] == -1, "with its tip at the top");
    cone.GetAxisAttr().Set(UsdGeomTokens->x);
    result = viewport.render();
    check(isNear(box(result), GfVec4d(-3, -2, 3, 2)) && result.primId[at(157, 100)] >= 0, "or to the right");
    cone.GetAxisAttr().Set(UsdGeomTokens->z);
    check(isCircle(viewport.render(), 40.0), "or towards the camera");
    stage->RemovePrim(SdfPath("/Cone"));

    UsdGeomCapsule capsule = UsdGeomCapsule::Define(stage, SdfPath("/Capsule"));
    capsule.CreateRadiusAttr().Set(1.0);
    capsule.CreateHeightAttr().Set(4.0);
    capsule.CreateAxisAttr().Set(UsdGeomTokens->x);
    result = viewport.render();
    check(isNear(box(result), GfVec4d(-3, -1, 3, 1)), "a capsule");
    bool straight = true;
    for (int x = 65; x < 135; ++x)
        straight = straight && result.primId[at(x, 119)] >= 0 && result.primId[at(x, 80)] >= 0;
    check(straight, "with straight sides");
    stage->RemovePrim(SdfPath("/Capsule"));

    UsdGeomCylinder cylinder = UsdGeomCylinder::Define(stage, SdfPath("/Cylinder"));
    cylinder.CreateRadiusAttr().Set(2.0);
    cylinder.CreateHeightAttr().Set(3.0);
    cylinder.CreateAxisAttr().Set(UsdGeomTokens->y);
    check(isNear(box(viewport.render()), GfVec4d(-2, -1.5, 2, 1.5)), "a cylinder");
    cylinder.GetAxisAttr().Set(UsdGeomTokens->z);
    check(isCircle(viewport.render(), 40.0), "along the view");
}

void testZoom()
{
    std::printf("-- zoom\n");
    UsdStageRefPtr stage = newStage();
    UsdGeomSphere sphere = UsdGeomSphere::Define(stage, SdfPath("/Sphere"));
    sphere.CreateRadiusAttr().Set(1.0);
    UsdGeomXformCommonAPI place(sphere);
    place.SetRotate(GfVec3f(20, 33, 47));
    Viewport viewport(stage, kCamera);
    const auto scaled = [&](float scale) {
        place.SetScale(GfVec3f(scale));
        return viewport.render();
    };
    const Result little = scaled(0.2f), large = scaled(4.5f), again = scaled(0.2f);
    check(isCircle(large, 90.0), "a small shape scaled up is still a circle");
    check(little.segments > 4 && 4 * little.segments < large.segments,
          "and a small one has fewer pieces: " + std::to_string(little.segments) + ", " + std::to_string(large.segments));
    check(little.color == again.color, "the same view gives the same picture whatever was before");
    viewport.set("npr:curveTolerance", VtValue(2.0f));
    check(4 * scaled(4.5f).segments < large.segments, "a tolerance makes it coarser");
    viewport.set("npr:curveTolerance", VtValue(0.1f));

    // From close up in perspective, with the camera inside the box around the shape.
    UsdGeomCamera camera = UsdGeomCamera::Get(stage, kCamera);
    camera.GetProjectionAttr().Set(UsdGeomTokens->perspective);
    camera.CreateFocalLengthAttr().Set(50.0f);
    camera.GetClippingRangeAttr().Set(GfVec2f(0.01f, 100));
    place.SetScale(GfVec3f(1));
    place.SetTranslate(GfVec3d(0, 0, 10 - 2.0));
    // The circle is where the view touches the sphere: at an angle of asin(1/2), and 100 pixels are at 45.
    check(isCircle(viewport.render(), 100.0 * std::tan(std::asin(0.5))), "in perspective");
    place.SetTranslate(GfVec3d(0.0, 0.95, 10 - 0.95));
    const Result close = viewport.render();
    check(close.segments > 20, "from inside its box: " + std::to_string(close.segments) + " pieces");
}

UsdGeomMesh addCage(const UsdStageRefPtr& stage, const char* path, const Cage& cage)
{
    UsdGeomMesh mesh = UsdGeomMesh::Define(stage, SdfPath(path));
    mesh.CreatePointsAttr().Set(cage.points);
    mesh.CreateFaceVertexCountsAttr().Set(cage.counts);
    mesh.CreateFaceVertexIndicesAttr().Set(cage.indices);
    mesh.CreateSubdivisionSchemeAttr().Set(UsdGeomTokens->catmullClark);
    return mesh;
}

void testSubdivision()
{
    std::printf("-- subdivision\n");
    UsdStageRefPtr stage = newStage();
    // A ring of 48 is so round that the surface's outline is as good as two circles. The points of a
    // uniform cubic B-spline lie on (4 + 2 cos(angle)) / 6 of the radius of its cage.
    const int around = 48, across = 24;
    addCage(stage, "/Ring", torus(around, across));
    const auto shrink = [](int count) { return (4.0 + 2.0 * std::cos(2.0 * M_PI / count)) / 6.0; };
    Viewport viewport(stage, kCamera);
    Result result = viewport.render();
    const double outer = 20.0 * (1.5 + 0.6 * shrink(across)) * shrink(around), inner = 20.0 * (1.5 - 0.6 * shrink(across)) * shrink(around);
    bool close = true;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
            if (result.color[at(x, y) * 4 + 3] >= 0.05f)
            {
                const double r = std::hypot(x + 0.5 - 100.0, y + 0.5 - 100.0);
                close = close && std::min(std::abs(r - outer), std::abs(r - inner)) < 0.75 + 0.71 + 0.15;
            }
    check(close, "a ring has two circles for an outline, and no other line");
    check(result.strokes == 2, "in two strokes: " + std::to_string(result.strokes));

    // Tilted, its inner outline has two ends.
    UsdGeomXformCommonAPI(stage->GetPrimAtPath(SdfPath("/Ring"))).SetRotate(GfVec3f(-60, 10, 0));
    UsdGeomXformCommonAPI(stage->GetPrimAtPath(SdfPath("/Ring"))).SetScale(GfVec3f(2));
    result = viewport.render();
    check(result.strokes >= 2 && result.strokes <= 4, "tilted, it stays in one piece: " + std::to_string(result.strokes) + " strokes");
    // Something in front still cuts its outline, however thin it is.
    UsdGeomCylinder wire = UsdGeomCylinder::Define(stage, SdfPath("/Wire"));
    wire.CreateRadiusAttr().Set(0.1);  // two pixels to each side
    wire.CreateHeightAttr().Set(20.0);
    wire.CreateAxisAttr().Set(UsdGeomTokens->y);
    UsdGeomXformCommonAPI(wire).SetTranslate(GfVec3d(0.02, 0, 6));
    viewport.set("npr:width", VtValue(0.5f));
    result = viewport.render();
    bool cut = true;
    for (int y = 0; y < kSize; ++y)
        cut = cut && result.color[at(100, y) * 4 + 3] < 0.05f;
    check(cut, "a wire in front cuts it");
    viewport.set("npr:width", VtValue(1.5f));
    stage->RemovePrim(SdfPath("/Wire"));

    // A box with one round of sharp edges, then without, and points that move.
    stage->RemovePrim(SdfPath("/Ring"));
    const Cage cube{{{-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}, {-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1}},
                    {4, 4, 4, 4, 4, 4},
                    {0, 1, 2, 3, 1, 5, 6, 2, 5, 4, 7, 6, 4, 0, 3, 7, 3, 2, 6, 7, 4, 5, 1, 0},
                    {}};
    UsdGeomMesh blob = addCage(stage, "/Blob", cube);
    UsdGeomXformCommonAPI(blob).SetRotate(GfVec3f(35, 20, 0));
    UsdGeomXformCommonAPI(blob).SetScale(GfVec3f(3));
    viewport.set("npr:outline:show", VtValue(false));
    check(viewport.render().linePixels() == 0, "a smooth box has nothing but an outline");
    blob.CreateCreaseIndicesAttr().Set(VtIntArray{0, 1, 2, 3, 0});
    blob.CreateCreaseLengthsAttr().Set(VtIntArray{5});
    blob.CreateCreaseSharpnessesAttr().Set(VtFloatArray{10});
    result = viewport.render();
    check(result.linePixels() > 100 && result.strokes <= 2, "a crease is a line: " + std::to_string(result.strokes) + " strokes");
    setPairs(blob, "npr:suppressedEdges", {0, 1, 1, 2, 2, 3, 3, 0});
    check(viewport.render().linePixels() == 0, "unless it is suppressed");
    setPairs(blob, "npr:forcedEdges", {4, 5});
    viewport.set("npr:authored:color", VtValue(GfVec3f(1, 0, 0)));
    viewport.set("npr:hideOccluded", VtValue(false));
    result = viewport.render();
    check(result.strokes == 1 && result.segments >= 8, "a forced edge follows the surface");

    viewport.set("npr:outline:show", VtValue(true));
    VtVec3fArray points = cube.points;
    for (int i = 0; i < 6; ++i)
    {
        points[2] += GfVec3f(0.1f, 0.05f, 0.1f);
        blob.GetPointsAttr().Set(points);
        viewport.step();
    }
    result = viewport.render();
    Viewport fresh(stage, kCamera);
    fresh.set("npr:authored:color", VtValue(GfVec3f(1, 0, 0)));
    fresh.set("npr:hideOccluded", VtValue(false));
    check(fresh.render().color == result.color, "moving points end in the picture a new renderer makes");

    // Another topology in the same place, then holes and corners.
    viewport.set("npr:hideOccluded", VtValue(true));
    stage->RemovePrim(SdfPath("/Blob"));
    UsdGeomMesh plate = addCage(stage, "/Plate", sheet(4, false, 1));
    VtVec3fArray flat;
    for (int x = 0; x < 5; ++x)
        for (int y = 0; y < 5; ++y)
            flat.push_back(GfVec3f(float(2 * x - 4), float(2 * y - 4), 0));
    plate.GetPointsAttr().Set(flat);
    result = viewport.render();
    check(isNear(box(result), GfVec4d(-4, -4, 4, 4)) && result.color[at(22, 22) * 4 + 3] == 0.0f, "a sheet has round corners");
    plate.CreateInterpolateBoundaryAttr().Set(UsdGeomTokens->edgeAndCorner);
    check(viewport.render().color[at(20, 20) * 4 + 3] > 0.5f, "or sharp ones");
    result = viewport.render();
    check(result.strokes == 1, "and no line inside: " + std::to_string(result.strokes));
    const int whole = result.linePixels();
    plate.CreateHoleIndicesAttr().Set(VtIntArray{5});
    result = viewport.render();
    check(result.linePixels() > whole + 100 && result.strokes == 2, "a hole has a border: " + std::to_string(result.strokes) + " strokes");
    stage->RemovePrim(SdfPath("/Plate"));

    // Triangles, by the scheme made for them.
    UsdGeomMesh eight = addCage(stage, "/Eight", {{{2, 0, 0}, {-2, 0, 0}, {0, 2, 0}, {0, -2, 0}, {0, 0, 2}, {0, 0, -2}},
                                                  VtIntArray(8, 3),
                                                  {0, 2, 4, 2, 1, 4, 1, 3, 4, 3, 0, 4, 2, 0, 5, 1, 2, 5, 3, 1, 5, 0, 3, 5},
                                                  {}});
    eight.CreateSubdivisionSchemeAttr().Set(UsdGeomTokens->loop);
    result = viewport.render();
    check(result.strokes == 1 && result.segments > 24, "loop: one round outline of " + std::to_string(result.segments) + " pieces");
    stage->RemovePrim(SdfPath("/Eight"));

    // Two sizes of one prototype: the larger one decides, and only while it is in view.
    UsdGeomPointInstancer many = UsdGeomPointInstancer::Define(stage, SdfPath("/Many"));
    UsdGeomSphere::Define(stage, SdfPath("/Many/Ball")).CreateRadiusAttr().Set(1.0);
    many.CreatePrototypesRel().AddTarget(SdfPath("/Many/Ball"));
    many.CreateProtoIndicesAttr().Set(VtIntArray{0, 0});
    many.CreatePositionsAttr().Set(VtVec3fArray{{0, 0, 0}, {30, 0, 0}});
    many.CreateScalesAttr().Set(VtVec3fArray{{0.2f, 0.2f, 0.2f}, {4, 4, 4}});
    const int alone = viewport.render().segments;
    many.GetPositionsAttr().Set(VtVec3fArray{{-4, 4, 0}, {0, 0, 0}});
    const int both = viewport.render().segments;
    check(alone > 4 && both > 6 * alone, "instances: " + std::to_string(alone) + " pieces, then " + std::to_string(both));
    stage->RemovePrim(SdfPath("/Many"));

    // What is not a surface that can be refined is still drawn: three faces at one edge.
    addCage(stage, "/Fan", {{{0, -2, 0}, {0, 2, 0}, {3, -2, 0}, {3, 2, 0}, {-3, -2, 1}, {-3, 2, 1}, {-3, -2, -1}, {-3, 2, -1}},
                            {4, 4, 4},
                            {0, 2, 3, 1, 0, 1, 5, 4, 0, 1, 7, 6},
                            {}});
    check(viewport.render().linePixels() > 50, "three faces at one edge are drawn");
}

}  // namespace

// Surfaces seen nearly edge-on, where a slight error turns a triangle away.
void testShallow()
{
    std::printf("-- a surface seen nearly edge-on\n");
    // Waves from left to right that grow from the near side to the far one, so that the triangles do too.
    const int count = 12;
    const double height = 0.25;
    UsdStageRefPtr stage = newStage();
    Cage waves = sheet(count, false, 1);
    for (int x = 0; x <= count; ++x)
        for (int y = 0; y <= count; ++y)
            waves.points[size_t(x * (count + 1) + y)] =
                GfVec3f(float(x - count / 2) * 0.7f, float(y - count / 2) * 0.7f,
                        float(height * y / count * std::sin(1.9 * x)));
    UsdGeomMesh mesh = addCage(stage, "/Waves", waves);
    Viewport viewport(stage, kCamera);
    viewport.set("npr:border:show", VtValue(false));
    // Along the view they rise by no more than this.
    const double steepest = std::atan(height / (0.7 * count)) * 180.0 / M_PI;
    int pixels = 0;
    std::string numbers;
    for (int i = 0; i < 40; ++i)
    {
        UsdGeomXformCommonAPI(mesh).SetRotate(GfVec3f(float(-90.0 + steepest * (1.02 + 0.02 * i)), 0, 0));
        const int found = viewport.render().linePixels();
        numbers += " " + std::to_string(found);
        pixels += found;
    }
    check(pixels == 0, "no part of it turns away, so it has no line:" + numbers);
}

// Two round blocks side by side. Where they meet is next to an outline, and which of the two there is to see
// changes as they turn.
void testMeeting()
{
    std::printf("-- an outline next to where two surfaces meet\n");
    UsdStageRefPtr stage = newStage();
    const UsdGeomXform both = UsdGeomXform::Define(stage, SdfPath("/Both"));
    addCage(stage, "/Both/Left", heldBox(1.5, 0.5));
    const UsdGeomXformCommonAPI right(addCage(stage, "/Both/Right", heldBox(1.5, 0.5)));
    Viewport viewport(stage, kCamera);
    viewport.set("npr:outline:width", VtValue(5.0f));
    const auto renderAt = [&](double angle, float tolerance) {
        UsdGeomXformCommonAPI(both).SetRotate(GfVec3f(25, float(angle), 0));
        viewport.set("npr:curveTolerance", VtValue(tolerance));
        return viewport.render();
    };
    struct Case
    {
        double distance, first, step;
        int count;
        const char* what;
    };
    for (const Case& c : {Case{2.92, 9.0, 0.5, 30, "an outline in front"},
                          Case{2.89, 11.0, 1.0, 16, "one that only the triangles have in front"},
                          Case{2.83, 20.0, 1.5, 16, "one just behind"}})
    {
        right.SetTranslate(GfVec3d(c.distance, 0, 0));
        int most = 0;
        std::string numbers;
        for (int i = 0; i < c.count; ++i)
        {
            const double angle = c.first + c.step * i;
            const Result fine = renderAt(angle, 0.01f), result = renderAt(angle, 0.1f);
            int missing = 0, extra = 0;
            for (size_t p = 3; p < fine.color.size(); p += 4)
            {
                missing += fine.color[p] - result.color[p] > 0.5f;
                extra += result.color[p] - fine.color[p] > 0.5f;
            }
            numbers += " " + std::to_string(missing) + "/" + std::to_string(extra);
            most = std::max({most, missing, extra});
        }
        // It starts and ends a little early or late. One that is wrong from end to end is more than 60.
        check(most <= 40, std::string(c.what) + " is as with far smaller triangles:" + numbers);
    }
}

// An outline that ends in the middle of a surface, as at the inside of a ring.
void testFolds()
{
    std::printf("-- outlines that end in a fold\n");
    UsdStageRefPtr stage = newStage();
    Cage cage = torus(24, 12);
    for (size_t i = 0; i < cage.points.size(); ++i)
    {
        const double a = 2.0 * M_PI * double(i / 12) / 24.0;
        cage.points[i] = GfVec3f(cage.points[i] * float(2.4 + 0.3 * std::sin(5.0 * a)));
    }
    const UsdGeomXformCommonAPI ring(addCage(stage, "/Ring", cage));
    Viewport viewport(stage, kCamera);
    viewport.set("npr:outline:width", VtValue(4.0f));
    int wrong = 0;
    std::string numbers;
    for (int i = 0; i < 24; ++i)
    {
        ring.SetRotate(GfVec3f(float(-40.0 - 1.5 * i), float(3 * i), 0));
        viewport.set("npr:curveTolerance", VtValue(0.005f));
        const Result fine = viewport.render();
        viewport.set("npr:curveTolerance", VtValue(0.1f));
        const Result result = viewport.render();
        int missing = 0, extra = 0;
        for (size_t p = 3; p < fine.color.size(); p += 4)
        {
            missing += fine.color[p] - result.color[p] > 0.5f;
            extra += result.color[p] - fine.color[p] > 0.5f;
        }
        numbers += " " + std::to_string(missing) + "/" + std::to_string(extra);
        wrong += missing + extra;
    }
    // Twice as many if the triangles there are no finer than elsewhere.
    check(wrong <= 40, "they end where they do with far smaller triangles:" + numbers);
}

// What subdivision needs beside the triangles is kept only for a mesh that changes its shape.
void testReshape()
{
    std::printf("-- a surface that changes its shape\n");
    UsdStageRefPtr stage = newStage();
    const Cage cage = torus(8, 6);
    UsdGeomMesh mesh = addCage(stage, "/Torus", cage);
    Viewport viewport(stage, kCamera);
    std::vector<float> before = viewport.render().color;
    for (int step = 1; step <= 3; ++step)
    {
        VtVec3fArray points;
        mesh.GetPointsAttr().Get(&points);
        for (GfVec3f& p : points)
            p = GfVec3f(p[0] * 1.1f, p[1] * 0.9f, p[2] + 0.1f * p[0]);
        mesh.GetPointsAttr().Set(points);
        const std::vector<float> color = viewport.render().color;
        check(color != before && color == Viewport(stage, kCamera).render().color,
              "step " + std::to_string(step) + " looks like a new one");
        before = color;
    }
    // A closer view asks for another level, and back.
    viewport.set("npr:curveTolerance", VtValue(0.01f));
    check(viewport.render().color != before, "finer");
    viewport.set("npr:curveTolerance", VtValue(0.1f));
    check(viewport.render().color == before, "and as it was");
}

// Where the points are at rest is refined as the points are, with the same creases and wherever triangles are left out.
void testRest()
{
    std::printf("-- rest\n");
    const auto toRest = [](const GfVec3f& p) {
        return GfVec3f(2.0f * p[0] - p[1] + 3.0f, 0.5f * p[1] + p[2], p[0] - 0.7f * p[2]);
    };
    const std::map<std::string, Cage> cages = {{"torus", torus(8, 6)}, {"sheet", sheet(5, false, 1)},
                                               {"split sheet", sheet(6, true, 1)}, {"held box", heldBox(1.0, 0.1)},
                                               {"loop", triangulated(torus(8, 6))}};
    for (const auto& [name, cage] : cages)
    {
        usdcc_npr::MeshInput input;
        for (const GfVec3f& p : cage.points)
            input.rest.push_back(toRest(p));
        const auto surface = subdivide(cage, input), plain = subdivide(cage);
        for (const int level : {0, 1, 3})
            for (const double tolerance : {0.0, 0.01})
            {
                const usdcc_npr::MeshInput found = surface->tessellate(level, tolerance);
                const usdcc_npr::MeshInput without = plain->tessellate(level, tolerance);
                float most = found.rest.size() == found.points.size() ? 0.0f : HUGE_VALF;
                for (size_t i = 0; i < std::min(found.rest.size(), found.points.size()); ++i)
                    most = std::max(most, (found.rest.cdata()[i] - toRest(found.points.cdata()[i])).GetLength());
                check(most < 1e-5f, name + " at level " + std::to_string(level) + " is off by " + std::to_string(most));
                check(found.points == without.points && found.triangles == without.triangles && without.rest.empty(),
                      "and the rest changes nothing else");
            }
    }
}

int main(int argc, char** argv)
{
    const std::string name = argc > 1 ? argv[1] : "";
    if (argc > 2)
        method = argv[2];
    const std::map<std::string, std::function<void()>> cases = {
        {"error", testError}, {"rest", testRest}, {"edges", testEdges}, {"adaptive", testAdaptive}, {"shapes", testShapes}, {"zoom", testZoom},
        {"subdivision", testSubdivision}, {"reshape", testReshape}, {"shallow", testShallow}, {"meeting", testMeeting},
        {"folds", testFolds},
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
