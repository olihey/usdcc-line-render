// Lines where surfaces run through each other: that all of them are found and nothing else, and what
// they look like.
#include "core/scene.h"
#include "viewport.h"

#include <pxr/base/gf/rotation.h>
#include <pxr/usd/usd/relationship.h>
#include <pxr/usd/usdGeom/cube.h>
#include <pxr/usd/usdGeom/cylinder.h>
#include <pxr/usd/usdGeom/pointInstancer.h>
#include <pxr/usd/usdGeom/sphere.h>

#include <functional>
#include <map>
#include <memory>
#include <random>

namespace {

const SdfPath kCamera("/Camera");

// ---- Without a picture

struct Shape
{
    std::vector<GfVec3f> points;
    std::vector<GfVec3i> triangles;

    void add(const Shape& other, const GfMatrix4d& transform = GfMatrix4d(1.0))
    {
        const int offset = int(points.size());
        for (const GfVec3f& p : other.points)
            points.push_back(GfVec3f(transform.Transform(GfVec3d(p))));
        for (const GfVec3i& t : other.triangles)
            triangles.push_back(t + GfVec3i(offset));
    }
};

Shape box(const GfVec3f& low, const GfVec3f& high)
{
    Shape shape;
    for (int i = 0; i < 8; ++i)
        shape.points.push_back(GfVec3f((i & 1 ? high : low)[0], (i & 2 ? high : low)[1], (i & 4 ? high : low)[2]));
    for (const GfVec4i& q : {GfVec4i(0, 2, 3, 1), GfVec4i(4, 5, 7, 6), GfVec4i(0, 1, 5, 4), GfVec4i(2, 6, 7, 3),
                             GfVec4i(0, 4, 6, 2), GfVec4i(1, 3, 7, 5)})
    {
        shape.triangles.push_back(GfVec3i(q[0], q[1], q[2]));
        shape.triangles.push_back(GfVec3i(q[0], q[2], q[3]));
    }
    return shape;
}

// Its points are off the sphere for few sides, which does not matter here.
Shape ball(double radius, int sides)
{
    Shape shape;
    const int rings = sides / 2;
    for (int r = 0; r <= rings; ++r)
        for (int s = 0; s < sides; ++s)
        {
            const double a = M_PI * r / rings, b = 2.0 * M_PI * s / sides;
            const bool pole = r == 0 || r == rings;
            shape.points.push_back(GfVec3f(GfVec3d(pole ? 0.0 : radius * std::sin(a) * std::cos(b),
                                                   pole ? 0.0 : radius * std::sin(a) * std::sin(b), radius * std::cos(a))));
        }
    for (int r = 0; r < rings; ++r)
        for (int s = 0; s < sides; ++s)
        {
            const int next = (s + 1) % sides, a = r * sides, b = a + sides;
            shape.triangles.push_back(GfVec3i(a + s, b + s, b + next));
            shape.triangles.push_back(GfVec3i(a + s, b + next, a + next));
        }
    return shape;
}

Shape diamond(float r)
{
    return {{{r, 0, 0}, {-r, 0, 0}, {0, r, 0}, {0, -r, 0}, {0, 0, r}, {0, 0, -r}},
            {{0, 2, 4}, {2, 1, 4}, {1, 3, 4}, {3, 0, 4}, {2, 0, 5}, {1, 2, 5}, {3, 1, 5}, {0, 3, 5}}};
}

// A flat square of `cells` x `cells` squares, from -half to half.
Shape sheet(float half, int cells, float z)
{
    Shape shape;
    for (int y = 0; y <= cells; ++y)
        for (int x = 0; x <= cells; ++x)
            shape.points.push_back(GfVec3f(-half + 2 * half * float(x) / float(cells), -half + 2 * half * float(y) / float(cells), z));
    for (int y = 0; y < cells; ++y)
        for (int x = 0; x < cells; ++x)
        {
            const int a = y * (cells + 1) + x, b = a + cells + 1;
            shape.triangles.push_back(GfVec3i(a, a + 1, b + 1));
            shape.triangles.push_back(GfVec3i(a, b + 1, b));
        }
    return shape;
}

// Two strips that meet at the x axis, from -1 to 1. Their directions are angles around it.
Shape bent(double first, double second)
{
    Shape shape;
    shape.points = {{-1, 0, 0}, {1, 0, 0}};
    for (const double degrees : {first, second})
    {
        const double a = degrees * M_PI / 180.0;
        const int n = int(shape.points.size());
        for (const float x : {-1.0f, 1.0f})
            shape.points.push_back(GfVec3f(x, float(std::cos(a)), float(std::sin(a))));
        shape.triangles.push_back(GfVec3i(0, 1, n + 1));
        shape.triangles.push_back(GfVec3i(0, n + 1, n));
    }
    return shape;
}

struct World
{
    std::vector<std::unique_ptr<usdcc_npr::Mesh>> meshes;
    std::vector<usdcc_npr::Instance> instances;
    usdcc_npr::Intersections intersections;

    void add(const Shape& shape, const GfMatrix4d& transform = GfMatrix4d(1.0))
    {
        usdcc_npr::MeshInput input;
        input.points.assign(shape.points.begin(), shape.points.end());
        input.triangles.assign(shape.triangles.begin(), shape.triangles.end());
        meshes.push_back(std::make_unique<usdcc_npr::Mesh>());
        meshes.back()->build(input);
        instances.push_back({meshes.back().get(), transform, 0, usdcc_npr::roundingOf(*meshes.back(), transform), 0});
    }
    // One more of a mesh that is there, with its geometry.
    void addLike(size_t like, const GfMatrix4d& transform)
    {
        meshes.push_back(std::make_unique<usdcc_npr::Mesh>());
        meshes.back()->setGeometry(meshes[like]->geometry());
        instances.push_back({meshes.back().get(), transform, 0, usdcc_npr::roundingOf(*meshes.back(), transform), 0});
    }
    void place(size_t instance, const GfMatrix4d& transform)
    {
        instances[instance].transform = transform;
        instances[instance].rounding = usdcc_npr::roundingOf(*instances[instance].mesh, transform);
    }
    void update()
    {
        const std::vector<char> wanted(instances.size(), 1);
        intersections.update(instances, wanted, [] { return false; });
    }
    double length()
    {
        update();
        double sum = 0.0;
        for (const usdcc_npr::Meeting& meeting : intersections.meetings())
            sum += lengthOf(meeting);
        return sum;
    }
    // In the scene, wherever the points of a meeting are.
    double lengthOf(const usdcc_npr::Meeting& meeting) const
    {
        const GfMatrix4d placement =
            meeting.isInMesh ? instances[size_t(meeting.instance[0])].transform : GfMatrix4d(1.0);
        double sum = 0.0;
        for (const usdcc_npr::Crossing& c : meeting.crossings->pieces)
            sum += (placement.Transform(meeting.crossings->points[size_t(c.point[0])]) -
                    placement.Transform(meeting.crossings->points[size_t(c.point[1])]))
                       .GetLength();
        return sum;
    }
    // Whether every line goes on at each of its points. Those of closed surfaces do.
    bool closed() const
    {
        for (const usdcc_npr::Meeting& meeting : intersections.meetings())
        {
            std::vector<int> ends(meeting.crossings->points.size(), 0);
            for (const usdcc_npr::Crossing& c : meeting.crossings->pieces)
                for (const int point : c.point)
                    ++ends[size_t(point)];
            for (const int count : ends)
                if (count % 2)
                    return false;
        }
        return true;
    }
};

// The length of the line two triangles have in common, the plain way. For triangles in no special
// position only.
double commonLength(const GfVec3d a[3], const GfVec3d b[3])
{
    const GfVec3d normalA = GfCross(a[1] - a[0], a[2] - a[0]).GetNormalized();
    const GfVec3d normalB = GfCross(b[1] - b[0], b[2] - b[0]).GetNormalized();
    const GfVec3d along = GfCross(normalA, normalB).GetNormalized();
    if (along == GfVec3d(0.0))
        return 0.0;
    // A point in both planes, and one that has the same place along them as a[0].
    const GfMatrix3d planes(normalA[0], normalB[0], along[0], normalA[1], normalB[1], along[1], normalA[2], normalB[2],
                            along[2]);
    const GfVec3d origin =
        GfVec3d(GfDot(normalA, a[0]), GfDot(normalB, b[0]), GfDot(along, a[0])) * planes.GetInverse();
    double from = -HUGE_VAL, to = HUGE_VAL;
    const auto cut = [&](const GfVec3d t[3], const GfVec3d& normal) {
        for (int i = 0; i < 3; ++i)
        {
            const GfVec3d inward = GfCross(normal, t[(i + 1) % 3] - t[i]);
            const double at = GfDot(inward, origin - t[i]), slope = GfDot(inward, along);
            if (slope > 0.0)
                from = std::max(from, -at / slope);
            else if (slope < 0.0)
                to = std::min(to, -at / slope);
            else if (at < 0.0)
                from = HUGE_VAL;
        }
    };
    cut(a, normalA);
    cut(b, normalB);
    return std::max(to - from, 0.0);
}

double commonLength(const Shape& a, const GfMatrix4d& placeA, const Shape& b, const GfMatrix4d& placeB)
{
    const auto corners = [](const Shape& shape, const GfMatrix4d& place, const GfVec3i& t, GfVec3d out[3]) {
        for (int i = 0; i < 3; ++i)
            out[i] = place.Transform(GfVec3d(shape.points[size_t(t[i])]));
    };
    double sum = 0.0;
    for (const GfVec3i& t : a.triangles)
        for (const GfVec3i& u : b.triangles)
        {
            GfVec3d p[3], q[3];
            corners(a, placeA, t, p);
            corners(b, placeB, u, q);
            sum += commonLength(p, q);
        }
    return sum;
}

GfMatrix4d turned(double degrees, const GfVec3d& move = GfVec3d(0.0), const GfVec3d& axis = GfVec3d(1, 2, 3))
{
    return GfMatrix4d(GfRotation(axis, degrees), move);
}

void testAny()
{
    std::printf("-- any\n");
    std::mt19937 random(7);
    const auto number = [&](double low, double high) { return low + (high - low) * double(random()) / 4294967296.0; };
    const Shape shapes[] = {box(GfVec3f(-1), GfVec3f(1)), ball(1.2, 12), ball(0.4, 24), box({-3, -0.1f, -2}, {3, 0.1f, 2})};
    int wrong = 0, open = 0, wrongOwn = 0, meetings = 0;
    for (int i = 0; i < 400; ++i)
    {
        // One after the other: compilers differ in the order they work out a call's arguments in.
        const Shape& a = shapes[random() % 4];
        const Shape& b = shapes[random() % 4];
        const auto vector = [&](double low, double high) {
            GfVec3d v;
            for (int k = 0; k < 3; ++k)
                v[k] = number(low, high);
            return v;
        };
        const auto place = [&] {
            const GfVec3d axis = vector(-1, 1), move = vector(-1, 1), scale = vector(0.5, 1.5);
            return GfMatrix4d().SetScale(scale) * turned(number(0, 360), move, axis);
        };
        const GfMatrix4d placeA = place(), placeB = place();
        World world;
        world.add(a, placeA);
        world.add(b, placeB);
        const double expected = commonLength(a, placeA, b, placeB), length = world.length();
        wrong += std::abs(length - expected) > 1e-4;
        open += !world.closed();
        meetings += expected > 0.0;
        // As one mesh the same, though one has no box of its own then.
        Shape both;
        both.add(a, placeA);
        both.add(b, placeB);
        World one;
        one.add(both);
        wrongOwn += std::abs(one.length() - expected) > 1e-4 || !one.closed();
    }
    check(meetings > 200, "surfaces run through each other: " + std::to_string(meetings) + " of 400 pairs");
    check(wrong == 0, "every line is found: " + std::to_string(wrong) + " wrong");
    check(open == 0, "and closed: " + std::to_string(open) + " are not");
    check(wrongOwn == 0, "also within one mesh: " + std::to_string(wrongOwn) + " wrong");
}

// Two shapes in a special position, as they are, turned and moved, far away, and the other way round.
void checkLength(const char* name, const Shape& a, const Shape& b, double expected, bool isClosed = true,
                 bool asOne = true)
{
    std::string wrong;
    const std::pair<const char*, GfMatrix4d> places[] = {
        {"as is", GfMatrix4d(1.0)},
        {"turned", turned(33)},
        {"turned and moved", turned(71, GfVec3d(0.1, 20.3, -7.7))},
        {"far away", turned(-20, GfVec3d(3000.1, -1000.7, 500.3))},
        {"stretched", GfMatrix4d().SetScale(GfVec3d(-1, 1, 1)) * turned(5)},
    };
    for (const auto& [how, place] : places)
        for (const bool swapped : {false, true})
            for (const bool own : {false, true})
            {
                if (own && !asOne)
                    continue;
                World world;
                if (own)
                {
                    Shape both;
                    both.add(swapped ? b : a, place);
                    both.add(swapped ? a : b, place);
                    world.add(both);
                }
                else
                {
                    world.add(swapped ? b : a, place);
                    world.add(swapped ? a : b, place);
                }
                const double length = world.length();
                if (std::abs(length - expected) > 0.02 * expected + 1e-9 || (isClosed && !world.closed()))
                    wrong += std::string(" ") + how + (swapped ? ", swapped" : "") + (own ? ", one mesh" : "") + ": " +
                             std::to_string(length);
            }
    check(wrong.empty(), std::string(name) + ": " + std::to_string(expected) + (wrong.empty() ? "" : ", but" + wrong));
}

void testExact()
{
    std::printf("-- exact\n");
    // The diamond's middle is a square of edges, which lie in the sheet. With cells of any size, their
    // corners and sides fall on those of the sheet or between them.
    const double around = 4.0 * 2.0 * std::sqrt(2.0);
    for (const int cells : {1, 2, 3, 6, 8, 12})
    {
        const std::string name = "diamond in a sheet of " + std::to_string(cells);
        checkLength((name + ", along its edges").c_str(), diamond(2), sheet(3, cells, 0), around);
        checkLength((name + ", half way up").c_str(), diamond(2), sheet(3, cells, 1), 0.5 * around);
    }
    checkLength("diamonds side by side, half in each other", diamond(2),
                [] { Shape s; s.add(diamond(2), GfMatrix4d().SetTranslate(GfVec3d(2, 0, 0))); return s; }(), around / 2.0);
    checkLength("ball at its equator", ball(2, 32), sheet(3, 4, 0), 32 * 2 * 2 * std::sin(M_PI / 32));
    checkLength("ball around an edge of a box", ball(1, 48), box(GfVec3f(0, 0, -3), GfVec3f(3, 3, 3)), 2 * M_PI);
    checkLength("box through a wall", box({-1, -1, -5}, {1, 1, 5}), box({-3, -3, -1}, {3, 3, 1}), 16.0);
    checkLength("box through a wall in the corner", box({-3, -3, -5}, {1, 1, 5}), box({-3, -3, -1}, {3, 3, 1}), 16.0, false);
    checkLength("crossed boxes", box({-3, -1, -1}, {3, 1, 1}), box({-0.5f, -2, -2}, {0.5f, 2, 2}), 16.0);

    // In one mesh this is an edge with four faces, which is a line anyway.
    checkLength("sheets that cross at their folds", bent(0, 180), bent(90, 270), 2.0, false, false);
    checkLength("sheets that cross at sharp folds", bent(0, 100), bent(50, 200), 2.0, false, false);
}

void testTouching()
{
    std::printf("-- touching\n");
    checkLength("sheets with folds side by side", bent(0, 100), bent(140, 250), 0.0);
    checkLength("sheets with one fold in the other", bent(0, 100), bent(20, 60), 0.0);
    checkLength("sheets with half of them the same", bent(0, 100), bent(0, 200), 0.0);
    const Shape cube = box(GfVec3f(-1), GfVec3f(1));
    checkLength("box on a floor", cube, sheet(5, 3, -1), 0.0);
    checkLength("box on a floor of the same size", cube, sheet(1, 1, -1), 0.0);
    checkLength("box under a ceiling", cube, sheet(5, 3, 1), 0.0);
    checkLength("boxes side by side", cube, box({1, -1, -1}, {3, 1, 1}), 0.0);
    checkLength("boxes in bond", cube, box({1, 0, 0}, {3, 2, 2}), 0.0);
    checkLength("boxes at an edge", cube, box({1, 1, -1}, {3, 3, 1}), 0.0);
    checkLength("boxes at a corner", cube, box({1, 1, 1}, {3, 3, 3}), 0.0);
    checkLength("the same box twice", cube, cube, 0.0);
    checkLength("the same ball twice", ball(2, 32), ball(2, 32), 0.0);
    checkLength("box in a box, three sides the same", cube, box({-1, -1, -1}, {0, 0, 0}), 0.0);
    checkLength("diamond on its corner", diamond(2), sheet(3, 4, -2), 0.0);
    checkLength("ball inside a box", ball(1, 32), box(GfVec3f(-2), GfVec3f(2)), 0.0);

    // Triangles around a point, seen from above, can't run through each other. But they are so flat that
    // rounding has some of them lie in the plane of others.
    std::mt19937 random(1);
    std::uniform_real_distribution<double> between(-1.0, 1.0);
    int crossed = 0;
    for (int i = 0; i < 2000; ++i)
    {
        const double height = std::pow(10.0, -4.0 + between(random));
        const GfVec3d middle(100.0, 100.0, 100.0);
        const int sides = 20;
        Shape flat;
        flat.points.push_back(GfVec3f(middle));
        for (int side = 0; side < sides; ++side)
        {
            const double angle = 2.0 * M_PI * (side + 0.3 * between(random)) / sides, r = 1.5 + 0.5 * between(random);
            flat.points.push_back(GfVec3f(middle + GfVec3d(r * std::cos(angle), r * std::sin(angle), height * between(random))));
            flat.triangles.push_back(GfVec3i(0, side + 1, (side + 1) % sides + 1));
        }
        World world;
        world.add(flat);
        crossed += world.length() > 0.0;
    }
    check(crossed == 0, "flat triangles around a point: " + std::to_string(crossed) + " of 2000 cross");
}

void testReuse()
{
    std::printf("-- reuse\n");
    World world;
    world.add(ball(1, 24));
    world.add(sheet(3, 4, 0));
    world.add(ball(1, 24), turned(0, GfVec3d(2.5, 0, 0)));
    world.update();
    const std::vector<usdcc_npr::Meeting> before = world.intersections.meetings();
    check(before.size() == 2, "two balls in a sheet: " + std::to_string(before.size()) + " meetings");
    world.update();
    check(before[0].crossings == world.intersections.meetings()[0].crossings, "nothing moved, nothing is done again");
    world.instances[2].transform = turned(0, GfVec3d(2.0, 0, 0.5));
    world.update();
    const std::vector<usdcc_npr::Meeting>& after = world.intersections.meetings();
    check(after.size() == 2 && after[0].crossings == before[0].crossings && after[1].crossings != before[1].crossings,
          "one moved, only its lines are new");
    world.instances[2].transform = turned(0, GfVec3d(1.0, 0, 0));
    world.update();
    check(world.intersections.meetings().size() == 3, "until it runs into the other");
    int asked = 0;
    world.instances[2].transform = turned(0, GfVec3d(1.0, 0, 0.2));
    const std::vector<char> wanted(3, 1);
    check(!world.intersections.update(world.instances, wanted, [&] { return ++asked > 1; }) &&
              world.intersections.meetings().empty(),
          "it stops when asked to");
    world.update();
    check(world.intersections.meetings().size() == 3, "and starts again");
    world.intersections.update(world.instances, {1, 0, 1}, [] { return false; });
    check(world.intersections.meetings().size() == 1, "one that nobody wants is left out");
}

// ---- In pictures

UsdPrim addStyle(const UsdStageRefPtr& stage, const char* path, float width, const GfVec3f& color)
{
    const UsdPrim style = stage->DefinePrim(SdfPath(path), TfToken("LineStyle"));
    style.CreateAttribute(TfToken("npr:width"), SdfValueTypeNames->Float, true).Set(width);
    style.CreateAttribute(TfToken("npr:color"), SdfValueTypeNames->Color3f, true).Set(color);
    return style;
}

float alpha(const Result& result, int x, int y) { return result.color[at(x, y) * 4 + 3]; }

// How far the ink is from a circle around the middle, at most, and whether that is there all around.
bool isCircle(const Result& result, double radius)
{
    std::vector<char> around(90, 0);
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
        {
            if (alpha(result, x, y) < 0.05f)
                continue;
            const double dx = x + 0.5 - 100.0, dy = y + 0.5 - 100.0;
            if (std::abs(std::hypot(dx, dy) - radius) > 0.75 + 0.71 + 0.15)
                return false;
            around[size_t((std::atan2(dy, dx) / M_PI + 1.0) * 44.99)] = 1;
        }
    return std::count(around.begin(), around.end(), 0) == 0;
}

// A ball half in a floor, seen from above, where the floor is out of view.
UsdStageRefPtr ballStage(double height)
{
    UsdStageRefPtr stage = newStage();
    addPanel(stage, "/Floor", 8.0f, 0.0f);
    UsdGeomSphere sphere = UsdGeomSphere::Define(stage, SdfPath("/Ball"));
    sphere.CreateRadiusAttr().Set(3.0);
    UsdGeomXformCommonAPI(sphere).SetTranslate(GfVec3d(0, 0, height));
    return stage;
}

void testPicture()
{
    std::printf("-- picture\n");
    // Its center is below the floor, so its outline is hidden: only the line in the floor shows.
    UsdStageRefPtr stage = ballStage(-1.0);
    Viewport viewport(stage, kCamera);
    Result result = viewport.render();
    check(isCircle(result, 20.0 * std::sqrt(8.0)), "a ball in a floor has a line around it");
    check(result.strokes == 1, "in one stroke: " + std::to_string(result.strokes));
    // Under the floor nothing shows, unless hidden lines do.
    UsdGeomXformCommonAPI(stage->GetPrimAtPath(SdfPath("/Ball"))).SetTranslate(GfVec3d(0, 0, 1.0));
    result = viewport.render();
    check(isCircle(result, 60.0), "from above, the wider part hides it");
    viewport.set("npr:hidden:show", VtValue(true));
    viewport.set("npr:hidden:color", VtValue(GfVec3f(1, 0, 0)));
    viewport.set("npr:hidden:width", VtValue(2.0f));
    result = viewport.render();
    bool red = false;
    for (int x = 100; x < 200; ++x)
        for (int y = 95; y < 105; ++y)
            red = red || (result.color[at(x, y) * 4] > 0.5f && std::abs(x - 100 - 20.0 * std::sqrt(8.0)) < 2.0);
    check(red, "a hidden one is drawn as hidden lines are");
    viewport.set("npr:hidden:show", VtValue(false));
    viewport.set("npr:hideOccluded", VtValue(false));
    check(viewport.render().strokes == 2, "without hidden line removal both show");
    viewport.set("npr:hideOccluded", VtValue(true));

    // It keeps up with edits, and has the ids of one of the two.
    UsdGeomXformCommonAPI(stage->GetPrimAtPath(SdfPath("/Ball"))).SetTranslate(GfVec3d(0, 0, -2.0));
    result = viewport.render();
    check(isCircle(result, 20.0 * std::sqrt(5.0)), "it follows an edit");
    int instance;
    const SdfPath picked = viewport.pick(100 + int(20.0 * std::sqrt(5.0)), 100, &instance);
    if (!picked.IsEmpty())
        check(picked == SdfPath("/Ball") || picked == SdfPath("/Floor"), "it can be picked: " + picked.GetString());
    viewport.set("npr:intersection:show", VtValue(false));
    check(viewport.render().linePixels() == 0, "a setting turns it off");
    viewport.set("npr:intersection:show", VtValue(true));

    // A cylinder that stands in the floor, one that stands on it, and a box. Those have edges there.
    stage->RemovePrim(SdfPath("/Ball"));
    UsdGeomCube cube = UsdGeomCube::Define(stage, SdfPath("/Cube"));
    cube.CreateSizeAttr().Set(2.0);
    UsdGeomXformCommonAPI place(cube);
    UsdGeomXformCommonAPI(UsdGeomCamera::Get(stage, kCamera)).SetTranslate(GfVec3d(0, -8, 8));
    UsdGeomXformCommonAPI(UsdGeomCamera::Get(stage, kCamera)).SetRotate(GfVec3f(45, 0, 0));
    const auto drawn = [&](double height) {
        place.SetTranslate(GfVec3d(0, 0, height));
        const Result with = viewport.render();
        viewport.set("npr:intersection:show", VtValue(false));
        const Result without = viewport.render();
        viewport.set("npr:intersection:show", VtValue(true));
        return std::make_pair(with, without);
    };
    auto [with, without] = drawn(1.0);
    check(with.color == without.color && with.segments == without.segments, "a box on the floor looks as before");
    std::tie(with, without) = drawn(0.5);
    // Its foot is at y = -1 and z = 0, which is 20 * sin(45) pixels below the middle.
    const int foot = 100 - int(std::floor(20.0 * std::sqrt(0.5))) - 1;
    check(alpha(without, 105, foot) < 0.05f && alpha(with, 105, foot) > 0.4f, "a box in the floor has a new line");
}

void testEdges()
{
    std::printf("-- edges\n");
    // A wall that goes through a panel along the edge in its middle. That edge is flat, so no line.
    UsdStageRefPtr stage = newStage();
    const UsdGeomMesh panel = addPanel(stage, "/Panel", 3.0f, 0.0f);
    UsdGeomXformCommonAPI(addPanel(stage, "/Wall", 2.0f, 0.0f)).SetRotate(GfVec3f(0, 90, 0));
    Viewport viewport(stage, kCamera);
    viewport.set("npr:border:show", VtValue(false));
    viewport.set("npr:intersection:color", VtValue(GfVec3f(1, 0, 0)));
    viewport.set("npr:authored:color", VtValue(GfVec3f(0, 1, 0)));
    viewport.set("npr:hideOccluded", VtValue(false));
    const auto channel = [&](size_t i) {
        const Result result = viewport.render();
        float most = 0.0f;
        for (size_t p = 0; p < result.primId.size(); ++p)
            most = std::max(most, result.color[p * 4 + i]);
        return most;
    };
    check(channel(0) > 0.7f, "a wall along an edge has a line there");
    setPairs(panel, "npr:forcedEdges", {1, 4});
    check(channel(0) == 0.0f && channel(1) > 0.7f, "but an edge that is a line already is drawn as that");
    setPairs(panel, "npr:forcedEdges", {});
    setPairs(panel, "npr:suppressedEdges", {1, 4});
    check(channel(0) == 0.0f && channel(3) == 0.0f, "and one that is suppressed is not drawn");
}

void testStyles()
{
    std::printf("-- styles\n");
    UsdStageRefPtr stage = ballStage(-1.0);
    addStyle(stage, "/Thin", 1.0f, GfVec3f(1, 0, 0));
    addStyle(stage, "/Thick", 4.0f, GfVec3f(0, 0, 1));
    addStyle(stage, "/None", 4.0f, GfVec3f(0, 1, 0))
        .CreateAttribute(TfToken("npr:show"), SdfValueTypeNames->Bool, true)
        .Set(false);
    const auto bind = [&](const char* prim, const char* style) {
        stage->GetPrimAtPath(SdfPath(prim))
            .CreateRelationship(TfToken("npr:intersection:style"), true)
            .SetTargets(style ? SdfPathVector{SdfPath(style)} : SdfPathVector());
    };
    Viewport viewport(stage, kCamera);
    const auto look = [&](GfVec3f* color, float* width) {
        const Result result = viewport.render();
        *width = 0.0f;
        *color = GfVec3f(0);
        for (int x = 120; x < 200; ++x)
        {
            *width += alpha(result, x, 100);
            for (int i = 0; i < 3; ++i)
                (*color)[i] = std::max((*color)[i], result.color[at(x, 100) * 4 + size_t(i)]);
        }
    };
    GfVec3f color;
    float width;
    bind("/Ball", "/Thin");
    look(&color, &width);
    check(std::abs(width - 1.5f) < 0.05f && color[0] < 0.1f, "the wider line of the two is drawn: " + std::to_string(width));
    bind("/Floor", "/Thick");
    look(&color, &width);
    check(std::abs(width - 4.0f) < 0.05f && color[2] > 0.9f, "whichever object asks for it: " + std::to_string(width));
    bind("/Ball", "/Thick");
    bind("/Floor", "/Thin");
    look(&color, &width);
    check(std::abs(width - 4.0f) < 0.05f && color[2] > 0.9f, "the other way round: " + std::to_string(width));
    bind("/Floor", "/None");
    look(&color, &width);
    check(width == 0.0f, "an object that shows none has none");
    bind("/Floor", nullptr);
    viewport.set("npr:intersection:width", VtValue(6.0f));
    look(&color, &width);
    check(std::abs(width - 6.0f) < 0.05f && color[2] < 0.1f, "a setting for the type: " + std::to_string(width));
}

void testInstances()
{
    std::printf("-- instances\n");
    UsdStageRefPtr stage = newStage();
    addPanel(stage, "/Floor", 8.0f, 0.0f);
    UsdGeomPointInstancer many = UsdGeomPointInstancer::Define(stage, SdfPath("/Many"));
    UsdGeomSphere::Define(stage, SdfPath("/Many/Ball")).CreateRadiusAttr().Set(1.0);
    many.CreatePrototypesRel().AddTarget(SdfPath("/Many/Ball"));
    many.CreateProtoIndicesAttr().Set(VtIntArray{0, 0, 0});
    many.CreatePositionsAttr().Set(VtVec3fArray{{-3, 0, -0.2f}, {3, 0, -0.2f}, {0, 3, 2}});
    many.CreateScalesAttr().Set(VtVec3fArray{{1, 1, 1}, {1.5f, 1.5f, 1.5f}, {1, 1, 1}});
    Viewport viewport(stage, kCamera);
    const Result result = viewport.render();
    check(result.strokes == 3, "two in the floor and one above it: " + std::to_string(result.strokes) + " strokes");
    // Two that run into each other. Both rise out of the floor.
    many.GetPositionsAttr().Set(VtVec3fArray{{-0.5f, 0, -0.2f}, {0.6f, 0, -0.2f}, {0, 3, 2}});
    const Result meeting = viewport.render();
    bool all = true;
    for (int y = 90; y < 110; ++y)
    {
        bool found = false;
        for (int x = 80; x < 101; ++x)
            found = found || alpha(meeting, x, y) > 0.4f;
        all = all && found;
    }
    check(all, "instances of one mesh have a line between them");
}

}  // namespace

// A ray has to get the same answer whatever its thread has asked before, or a picture would not be the same
// every time. Close to the sides of triangles that is hard.
void testRays()
{
    std::printf("-- rays\n");
    std::mt19937 random(3);
    const auto number = [&](double low, double high) { return low + (high - low) * double(random()) / 4294967296.0; };
    const auto goOn = [] { return false; };
    const auto fill = [&](usdcc_npr::Scene* scene, const Shape& shape, const GfMatrix4d& transform) {
        // The first one is what the points are on. It is out of the way.
        const GfMatrix4d places[] = {transform * GfMatrix4d().SetTranslate(GfVec3d(0, 0, 50)), transform};
        for (int i = 0; i < 2; ++i)
        {
            usdcc_npr::MeshInput input;
            input.points.assign(shape.points.begin(), shape.points.end());
            input.triangles.assign(shape.triangles.begin(), shape.triangles.end());
            const auto mesh = std::make_shared<usdcc_npr::Mesh>();
            mesh->build(input);
            usdcc_npr::Placement placement;
            placement.instances = {places[i]};
            placement.styles = {{}};
            placement.instanceStyles = {0};
            scene->setMesh(SdfPath(i == 0 ? "/A" : "/B"), mesh, placement);
        }
        scene->applyEdits();
        usdcc_npr::Frame frame;
        frame.width = frame.height = 100;
        scene->commit(frame, goOn);
    };
    // What a thread asks here makes it forget what it has asked of another scene.
    usdcc_npr::Scene other;
    fill(&other, sheet(1.0f, 1, 0.0f), GfMatrix4d(1.0));
    const usdcc_npr::Faces faces{{0, 0}, {0, 1}};
    check(other.occluded(GfVec3d(0.2, 0.1, -1), GfVec3d(0.2, 0.1, 1), faces), "a sheet hides what is behind it");

    for (const double away : {0.0, 700.0, 90000.0})
    {
        const Shape shape = ball(1.0, 24);
        const GfMatrix4d transform = turned(33.0, GfVec3d(away, -away, 0.3 * away), GfVec3d(1, 2, 3));
        usdcc_npr::Scene scene;
        fill(&scene, shape, transform);
        int different = 0, hidden = 0;
        for (int i = 0; i < 60000; ++i)
        {
            const GfVec3i& t = shape.triangles[random() % shape.triangles.size()];
            const int side = int(random() % 3);
            const auto point = [&](int k) {
                return transform.Transform(GfVec3d(shape.points[size_t(t[(side + k) % 3])]));
            };
            const GfVec3d a = point(0), b = point(1), c = point(2);
            const double along = number(0.0, 1.0), size = std::pow(10.0, number(-9.0, -2.0));
            const double beside = random() % 2 ? size : -size;
            const GfVec3d at = a * (1.0 - along) + b * along + (c - a) * beside, middle = (a + b + c) / 3.0;
            GfVec3d way;
            for (int k = 0; k < 3; ++k)
                way[k] = number(-1.0, 1.0);
            const GfVec3d from = at - way, to = at + way * 5.0;
            other.occluded(GfVec3d(0.2, 0.1, -1), GfVec3d(0.2, 0.1, 1), faces);
            const bool first = scene.occluded(from, to, faces);
            other.occluded(GfVec3d(0.2, 0.1, -1), GfVec3d(0.2, 0.1, 1), faces);
            // Now with this very triangle as the last one that hid something.
            scene.occluded(middle - (at - middle) * 1e-3 + way * 1e-3, middle - way * 1e-3, faces);
            hidden += first;
            different += scene.occluded(from, to, faces) != first;
        }
        std::printf("%d of 60000 points are hidden\n", hidden);
        check(different == 0 && hidden > 1000,
              std::to_string(different) + " answers differ, " + std::to_string(int(away)) + " away");
    }
}

// Two surfaces that lie to each other as two others do have the same lines, and they are found once.
void testPairs()
{
    std::printf("-- pairs\n");
    const GfMatrix4d tilted = turned(10, GfVec3d(0.3, 0, 0.2));
    // About as far out as each other: rounding is as coarse at both places.
    const GfMatrix4d here = turned(25, GfVec3d(-13.5, 11.75, 27.25));
    const GfMatrix4d there = turned(40, GfVec3d(27.25, -13.5, 11.75));
    // What a ball in a sheet has, with meshes of their own at that place.
    const auto alone = [&](const GfMatrix4d& ball, const GfMatrix4d& sheet) {
        World world;
        world.add(::ball(1, 24), ball);
        world.add(::sheet(3, 4, 0), sheet);
        return world.length();
    };
    const auto isClose = [](double a, double b) { return std::abs(a - b) <= 1e-5 * std::max(a, b); };

    World world;
    world.add(ball(1, 24), here);
    world.add(sheet(3, 4, 0), tilted * here);
    world.addLike(0, there);
    world.addLike(1, tilted * there);
    world.update();
    const std::vector<usdcc_npr::Meeting> first = world.intersections.meetings();
    check(first.size() == 2 && first[0].crossings == first[1].crossings,
          "two pairs that lie the same way have the same lines: " + std::to_string(first.size()));
    const double length = alone(GfMatrix4d(1.0), tilted);
    check(length > 6.0 && isClose(world.lengthOf(first[0]), length) && isClose(world.lengthOf(first[1]), length),
          "as long as those of a pair that is alone: " + std::to_string(world.lengthOf(first[1])) + " and " +
              std::to_string(length));
    check(isClose(alone(there, tilted * there), length), "wherever that is");

    const GfMatrix4d on = turned(-70, GfVec3d(-3, 14, 5), GfVec3d(0, 1, 0));
    world.place(2, there * on);
    world.place(3, tilted * there * on);
    world.update();
    check(world.intersections.meetings().size() == 2 && world.intersections.meetings()[1].crossings == first[1].crossings,
          "a pair that moves as one keeps its lines");
    world.place(3, turned(12, GfVec3d(0.3, 0, 0.2)) * there * on);
    world.update();
    check(world.intersections.meetings().size() == 2 && world.intersections.meetings()[1].crossings != first[1].crossings &&
              world.intersections.meetings()[0].crossings == first[0].crossings,
          "one that moves alone gets new ones, and the other pair keeps its own");

    const GfMatrix4d farOut = turned(40, GfVec3d(2725, -1350, 1175));
    world.place(2, farOut);
    world.place(3, tilted * farOut);
    world.update();
    const std::vector<usdcc_npr::Meeting> out = world.intersections.meetings();
    check(out.size() == 2 && out[1].crossings != first[0].crossings && std::abs(world.lengthOf(out[1]) - length) < 0.01,
          "far out, where rounding is coarser, a pair has lines of its own: " + std::to_string(world.lengthOf(out[1])));

    std::printf("-- sizes\n");
    const GfMatrix4d large = GfMatrix4d().SetScale(3.0) * there;
    world.place(2, large);
    world.place(3, tilted * large);
    world.update();
    const std::vector<usdcc_npr::Meeting> scaled = world.intersections.meetings();
    check(scaled.size() == 2 && scaled[1].isInMesh && isClose(world.lengthOf(scaled[1]), 3.0 * length),
          "a pair that is larger has lines three times as long: " + std::to_string(world.lengthOf(scaled[1])));
    const GfMatrix4d squashed = GfMatrix4d().SetScale(GfVec3d(1, 2, 0.5)) * there;
    world.place(2, squashed);
    world.place(3, tilted * squashed);
    world.update();
    const std::vector<usdcc_npr::Meeting> uneven = world.intersections.meetings();
    check(uneven.size() == 2 && !uneven[1].isInMesh && uneven[1].crossings != first[0].crossings,
          "a pair that is squashed has lines of its own");
    check(isClose(world.lengthOf(uneven[1]), alone(squashed, tilted * squashed)),
          "as long as with meshes of their own: " + std::to_string(world.lengthOf(uneven[1])));
}

int main(int argc, char** argv)
{
    const std::string name = argc > 1 ? argv[1] : "";
    if (argc > 2)
        method = argv[2];
    const std::map<std::string, std::function<void()>> cases = {
        {"any", testAny},         {"exact", testExact},   {"touching", testTouching},   {"reuse", testReuse},
        {"picture", testPicture}, {"styles", testStyles}, {"instances", testInstances}, {"edges", testEdges},
        {"rays", testRays},       {"pairs", testPairs},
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
