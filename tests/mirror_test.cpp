// Lines in flat mirrors: what counts as one, and whether it shows what a flipped copy of the scene behind an opening
// does. First without Hydra, then in pictures.
#include "core/mirror.h"
#include "core/scene.h"
#include "core/surface.h"
#include "core/visibility.h"

#include "viewport.h"

#include <pxr/base/gf/rotation.h>
#include <pxr/usd/usdGeom/cube.h>
#include <pxr/usd/usdGeom/cylinder.h>
#include <pxr/usd/usdGeom/pointInstancer.h>
#include <pxr/usd/usdGeom/scope.h>
#include <pxr/usd/usdGeom/subset.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/shader.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>

namespace {

std::string text(double value) { return std::to_string(value); }

// -- without Hydra

const auto kGoOn = [] { return false; };

void addQuad(usdcc_npr::MeshInput* input, const GfVec3d& a, const GfVec3d& b, const GfVec3d& c, const GfVec3d& d)
{
    const int first = int(input->points.size()), face = int(input->triangles.size()) / 2;
    for (const GfVec3d& p : {a, b, c, d})
        input->points.push_back(GfVec3f(p));
    for (const GfVec3i& t : {GfVec3i(0, 1, 2), GfVec3i(0, 2, 3)})
    {
        input->triangles.push_back(t + GfVec3i(first));
        input->triangleFaces.push_back(face);
    }
}

usdcc_npr::MeshInput box(const GfVec3d& low, const GfVec3d& high)
{
    usdcc_npr::MeshInput input;
    const auto at = [&](int x, int y, int z) {
        return GfVec3d(x ? high[0] : low[0], y ? high[1] : low[1], z ? high[2] : low[2]);
    };
    addQuad(&input, at(0, 0, 0), at(0, 1, 0), at(1, 1, 0), at(1, 0, 0));
    addQuad(&input, at(0, 0, 1), at(1, 0, 1), at(1, 1, 1), at(0, 1, 1));
    addQuad(&input, at(0, 0, 0), at(1, 0, 0), at(1, 0, 1), at(0, 0, 1));
    addQuad(&input, at(0, 1, 0), at(0, 1, 1), at(1, 1, 1), at(1, 1, 0));
    addQuad(&input, at(0, 0, 0), at(0, 0, 1), at(0, 1, 1), at(0, 1, 0));
    addQuad(&input, at(1, 0, 0), at(1, 1, 0), at(1, 1, 1), at(1, 0, 1));
    return input;
}

// The floor is squares of 0.5, 10 each way around the origin. Some are not there: a bay and a hole.
constexpr int kSquares = 10;
constexpr double kSquare = 0.5;

bool isSquare(int x, int y)
{
    if (x < 0 || y < 0 || x >= kSquares || y >= kSquares)
        return false;
    const bool isBay = x >= 6 && y < 4, isHole = x >= 2 && x < 4 && y >= 3 && y < 6;
    return !isBay && !isHole;
}

// The squares that are there, or else what is around them, far beyond the picture.
usdcc_npr::MeshInput floorOf(bool isMirror)
{
    usdcc_npr::MeshInput input;
    const double low = -0.5 * kSquares * kSquare, reach = 20.0;
    const auto place = [&](int i) { return i < 0 ? -reach : i > kSquares ? reach : low + i * kSquare; };
    for (int y = -1; y <= kSquares; ++y)
        for (int x = -1; x <= kSquares; ++x)
            if (isSquare(x, y) == isMirror)
                addQuad(&input, GfVec3d(place(x), place(y), 0), GfVec3d(place(x + 1), place(y), 0),
                        GfVec3d(place(x + 1), place(y + 1), 0), GfVec3d(place(x), place(y + 1), 0));
    return input;
}

struct Object
{
    std::string name;
    std::function<void(usdcc_npr::Mesh*)> build;
    GfMatrix4d transform{1.0};
    bool isMirror = false, isDoubleSided = false;
};

Object object(const std::string& name, const usdcc_npr::MeshInput& input, const GfMatrix4d& transform = GfMatrix4d(1.0))
{
    return {name, [input](usdcc_npr::Mesh* mesh) { mesh->build(input); }, transform};
}

Object ball(const std::string& name, double radius, const GfVec3d& place)
{
    return {name,
            [radius](usdcc_npr::Mesh* mesh) {
                mesh->setSurface(std::make_shared<usdcc_npr::RoundShape>(usdcc_npr::RoundShape::Kind::kSphere, 2,
                                                                         2.0 * radius, radius, radius));
            },
            GfMatrix4d().SetTranslate(place)};
}

Object mirror(Object of, bool isDoubleSided = false)
{
    of.isMirror = true;
    of.isDoubleSided = isDoubleSided;
    return of;
}

GfMatrix4d turned(const GfVec3d& axis, double degrees, const GfVec3d& place)
{
    return GfMatrix4d().SetRotate(GfRotation(axis, degrees)) * GfMatrix4d().SetTranslate(place);
}

void fill(usdcc_npr::Scene* scene, const std::vector<Object>& objects)
{
    for (size_t i = 0; i < objects.size(); ++i)
    {
        const auto mesh = std::make_shared<usdcc_npr::Mesh>();
        objects[i].build(mesh.get());
        usdcc_npr::Placement placement;
        placement.instances = {objects[i].transform};
        placement.styles = {{}};
        placement.instanceStyles = {0};
        placement.primId = int(i);
        placement.mirror.isMirror = objects[i].isMirror;
        placement.mirror.isDoubleSided = objects[i].isDoubleSided;
        scene->setMesh(SdfPath("/" + objects[i].name), mesh, placement);
    }
    scene->applyEdits();
}

struct Lines
{
    std::vector<usdcc_npr::Segment> direct, reflected;
    size_t mirrors = 0;
};

Lines linesOf(const std::vector<Object>& objects, const usdcc_npr::Frame& frame)
{
    usdcc_npr::Scene scene;
    fill(&scene, objects);
    Lines lines;
    if (!scene.commit(frame, kGoOn))
        return lines;
    usdcc_npr::StyleTable styles(frame.settings.styles, [](const SdfPath&) { return nullptr; });
    const std::vector<int> bases(scene.instances().size(), styles.add({}));
    scene.intersect(std::vector<char>(bases.size(), 1), kGoOn);
    std::vector<usdcc_npr::Segment> segments;
    usdcc_npr::findSegments(scene, frame, styles, bases, kGoOn, &segments);
    for (const usdcc_npr::Segment& segment : segments)
        (usdcc_npr::StyleTable::isReflection(segment.style) ? lines.reflected : lines.direct).push_back(segment);
    lines.mirrors = scene.mirrors().size();
    return lines;
}

usdcc_npr::Frame frameFrom(const GfVec3d& eye, const GfVec3d& center, bool isParallel)
{
    usdcc_npr::Frame frame;
    frame.width = frame.height = 800;
    frame.window = GfRect2i(GfVec2i(0), 800, 800);
    GfFrustum frustum;
    if (isParallel)
        frustum.SetOrthographic(-3, 3, -3, 3, 0.1, 40);
    else
        frustum.SetPerspective(40.0, 1.0, 0.1, 40.0);
    frame.projection = frustum.ComputeProjectionMatrix();
    frame.view.SetLookAt(eye, center, GfVec3d(0, 0, 1));
    frame.settings.visibility = method == "clip" ? usdcc_npr::Visibility::kClip : usdcc_npr::Visibility::kRounding;
    frame.settings.styles.reflection.show = true;
    return frame;
}

double distanceTo(const std::vector<usdcc_npr::Segment>& segments, const GfVec2d& p)
{
    double least = HUGE_VAL;
    for (const usdcc_npr::Segment& segment : segments)
    {
        const GfVec2d a(segment.p[0]), along = GfVec2d(segment.p[1]) - a;
        const double square = along.GetLengthSq();
        const double t = square > 0.0 ? std::clamp(GfDot(p - a, along) / square, 0.0, 1.0) : 0.0;
        least = std::min(least, (a + along * t - p).GetLength());
    }
    return least;
}

// Pixels a fifth apart, and both ends.
void walk(const std::vector<usdcc_npr::Segment>& segments, const std::function<void(const GfVec2d&)>& use)
{
    for (const usdcc_npr::Segment& segment : segments)
    {
        const GfVec2d a(segment.p[0]), b(segment.p[1]);
        const int count = int((b - a).GetLength() * 5.0) + 1;
        for (int i = 0; i <= count; ++i)
            use(a + (b - a) * (double(i) / count));
    }
}

// Whether two sets of lines cover each other. A few places of a thousand may not: rays miss what is smaller than the way
// from one to the next.
void checkSame(const std::string& what, const std::vector<usdcc_npr::Segment>& a,
               const std::vector<usdcc_npr::Segment>& b, double tolerance, double mostOff)
{
    size_t total = 0, off = 0;
    double worst = 0.0;
    for (const bool isBack : {false, true})
        walk(isBack ? b : a, [&](const GfVec2d& p) {
            const double distance = distanceTo(isBack ? a : b, p);
            ++total;
            off += distance > tolerance ? 1 : 0;
            worst = std::max(worst, distance);
        });
    check(total > 1000 && double(off) <= mostOff * double(total),
          what + ": " + text(double(total) / 5.0) + " pixels, " + std::to_string(off) + " places off, at worst " +
              text(worst));
}

std::vector<Object> furniture()
{
    return {object("Tilted", box(GfVec3d(-0.4, -0.3, -0.5), GfVec3d(0.4, 0.3, 0.5)),
                   turned(GfVec3d(1, 2, 0.5), 35, GfVec3d(-1.1, 0.6, 1.2))),
            object("Low", box(GfVec3d(-0.5, -0.2, 0.1), GfVec3d(0.5, 0.2, 0.9)),
                   turned(GfVec3d(0, 0, 1), 25, GfVec3d(0.9, 1.2, 0))),
            // In front of all that, on the way from the mirror to the camera.
            object("Post", box(GfVec3d(-0.08, -0.08, 0.05), GfVec3d(0.08, 0.08, 1.7)),
                   GfMatrix4d().SetTranslate(GfVec3d(-0.2, -1.6, 0))),
            // Between things and the mirror.
            object("Shelf", box(GfVec3d(-1.6, 0.2, 0.3), GfVec3d(-0.9, 0.9, 0.35)))};
}

std::vector<Object> flipped(const std::vector<Object>& objects)
{
    std::vector<Object> result;
    for (Object of : objects)
    {
        of.name += "Copy";
        of.transform = of.transform * GfMatrix4d().SetScale(GfVec3d(1, 1, -1));
        result.push_back(of);
    }
    return result;
}

template <class T>
std::vector<T> operator+(std::vector<T> a, const std::vector<T>& b)
{
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

// What of the direct lines belongs to a copy, as the last `count` objects.
std::vector<usdcc_npr::Segment> linesOfLast(const Lines& lines, size_t objects, size_t count)
{
    std::vector<usdcc_npr::Segment> result;
    for (const usdcc_npr::Segment& segment : lines.direct)
        if (segment.primId >= int(objects - count))
            result.push_back(segment);
    return result;
}

const Object kMirror = mirror(object("Floor", floorOf(true)));
const Object kAround = object("Floor", floorOf(false));

void testCopy()
{
    for (const bool isParallel : {false, true})
        for (const bool isRound : {false, true})
        {
            const std::string name = std::string(isRound ? "a ball" : "boxes") + (isParallel ? ", parallel" : "");
            std::printf("-- a mirror and an opening: %s\n", name.c_str());
            usdcc_npr::Frame frame = frameFrom(GfVec3d(0.7, -6, 3.2), GfVec3d(0, 0, 0.1), isParallel);
            frame.settings.curveTolerance = 0.02f;
            std::vector<Object> objects = furniture();
            if (isRound)
                objects = {ball("Ball", 0.6, GfVec3d(-0.8, 0.9, 0.9)), objects[2]};
            const Lines seen = linesOf(std::vector<Object>{kMirror} + objects, frame);
            const std::vector<Object> copies = flipped(objects);
            const std::vector<Object> all = std::vector<Object>{kAround} + objects + copies;
            const Lines through = linesOf(all, frame);
            const bool isClip = method == "clip";
            // Points are floats, and a ball in the copy may have triangles of another size.
            checkSame(name, seen.reflected, linesOfLast(through, all.size(), copies.size()),
                      isRound ? 0.1 : isClip ? 0.02 : 0.1, isClip ? 0.0 : 0.003);
            check(seen.mirrors == 1 && through.mirrors == 0, "with one mirror");
        }
}

void testCovered()
{
    const usdcc_npr::Frame frame = frameFrom(GfVec3d(0.7, -6, 3.2), GfVec3d(0, 0, 0.1), false);
    const std::vector<Object> objects = std::vector<Object>{kMirror} + furniture();
    const Lines lines = linesOf(objects, frame);

    std::printf("-- the border\n");
    // Back from the picture to the floor.
    const GfMatrix4d toWorld = (frame.view * frame.projection).GetInverse();
    double worst = 0.0;
    walk(lines.reflected, [&](const GfVec2d& p) {
        const GfVec3d ndc(p[0] / 400.0 - 1.0, p[1] / 400.0 - 1.0, 0.0);
        const GfVec3d a = toWorld.Transform(ndc - GfVec3d(0, 0, 1)), b = toWorld.Transform(ndc + GfVec3d(0, 0, 0.9));
        const GfVec3d on = a + (b - a) * (a[2] / (a[2] - b[2]));
        double off = HUGE_VAL;
        for (int y = 0; y < kSquares; ++y)
            for (int x = 0; x < kSquares; ++x)
                if (isSquare(x, y))
                {
                    const GfVec2d middle((x + 0.5) * kSquare - 2.5, (y + 0.5) * kSquare - 2.5);
                    const GfVec2d beyond(std::max(std::abs(on[0] - middle[0]) - 0.5 * kSquare, 0.0),
                                         std::max(std::abs(on[1] - middle[1]) - 0.5 * kSquare, 0.0));
                    off = std::min(off, beyond.GetLength());
                }
        worst = std::max(worst, off);
    });
    // A pixel is 0.006 there, and rays find a border to 1/16 of one.
    check(worst < 1e-3, "nothing is beyond it by more than " + text(worst));

    std::printf("-- behind the mirror\n");
    const Lines more = linesOf(objects + std::vector<Object>{object("Under", box(GfVec3d(-2, -1, -3), GfVec3d(2, 2, -0.1)))},
                               frame);
    checkSame("what is behind changes nothing", lines.reflected, more.reflected, 1e-3, 0.0);

    std::printf("-- on the mirror\n");
    const auto post = [&](double bottom) {
        return linesOf({kMirror, object("Post", box(GfVec3d(-0.1, 0.2, bottom), GfVec3d(0.3, 0.6, 1)))}, frame);
    };
    const Lines standing = post(0.0), floating = post(0.01), sunk = post(-0.3);
    double length[3] = {};
    int i = 0;
    for (const Lines* const of : {&standing, &floating, &sunk})
    {
        for (const usdcc_npr::Segment& segment : of->reflected)
            length[i] += double((segment.p[1] - segment.p[0]).GetLength());
        ++i;
    }
    check(length[0] < length[1] - 50.0, "where a post stands there is no second line: " + text(length[0]) + " of " +
                                            text(length[1]));
    check(std::abs(length[0] - length[2]) < 1.0, "and none of a sunk one either: " + text(length[2]));
    check(!standing.reflected.empty(), "but it is in the mirror");

    std::printf("-- without hiding lines\n");
    usdcc_npr::Frame open = frame;
    open.settings.hideOccluded = false;
    const Lines all = linesOf(objects, open);
    double before = 0.0, after = 0.0;
    walk(lines.reflected, [&](const GfVec2d& p) { before = std::max(before, distanceTo(all.reflected, p)); });
    walk(all.reflected, [&](const GfVec2d& p) { after = std::max(after, distanceTo(lines.reflected, p)); });
    check(before < 0.1 && after > 5.0, "all lines are in the mirror: " + text(before) + ", " + text(after));

    std::printf("-- what a line is named after\n");
    bool isMirror = !lines.reflected.empty(), isPlane = true;
    const GfMatrix4d toClip = frame.view * frame.projection;
    for (const usdcc_npr::Segment& segment : lines.reflected)
    {
        isMirror = isMirror && segment.mirror[0] == 0 && segment.mirror[2] >= 0 && segment.primId > 0;
        for (int k = 0; k < 2; ++k)
        {
            const GfVec3d ndc(segment.p[k][0] / 400.0 - 1.0, segment.p[k][1] / 400.0 - 1.0,
                              2.0 * segment.depth[k] - 1.0);
            isPlane = isPlane && std::abs(toClip.GetInverse().Transform(ndc)[2]) < 0.01;
        }
    }
    check(isMirror, "the mirror, and the object");
    check(isPlane, "its depth is the one of the mirror");
    check(std::none_of(lines.direct.begin(), lines.direct.end(),
                       [](const usdcc_npr::Segment& segment) { return segment.mirror[0] >= 0; }),
          "no other line has one");
}

// An object that is in the mirror only is as fine as one in the picture.
void testFine()
{
    const usdcc_npr::Frame frame = frameFrom(GfVec3d(0.7, -6, 3.2), GfVec3d(0, -0.5, 0), false);
    const std::vector<Object> objects = {ball("Ball", 0.7, GfVec3d(0.2, 1.2, 3.6))};
    const Lines seen = linesOf(std::vector<Object>{kMirror} + objects, frame);
    const std::vector<Object> all = std::vector<Object>{kAround} + objects + flipped(objects);
    const Lines through = linesOf(all, frame);
    checkSame("a ball above the picture", seen.reflected, linesOfLast(through, all.size(), 1), 0.25, 0.003);
    check(linesOfLast(seen, 2, 1).empty(), "that is not in the picture itself");
    const size_t outlines = linesOfLast(through, all.size(), 1).size();
    check(seen.reflected.size() >= outlines, "has pieces as small: " + std::to_string(seen.reflected.size()) + " and " +
                                                 std::to_string(outlines));
}

void testPlanes()
{
    const auto flatsOf = [](const std::function<void(usdcc_npr::Mesh*)>& build) {
        usdcc_npr::Mesh mesh;
        build(&mesh);
        return usdcc_npr::findFlats(mesh, [](int) { return true; });
    };
    const auto count = [&](const char* what, const std::function<void(usdcc_npr::Mesh*)>& build, size_t expected) {
        const size_t found = flatsOf(build).size();
        check(found == expected, std::string(what) + ": " + std::to_string(found) + " flat parts");
    };
    const auto of = [](const usdcc_npr::MeshInput& input) {
        return [input](usdcc_npr::Mesh* mesh) { mesh->build(input); };
    };
    const auto round = [](usdcc_npr::RoundShape::Kind kind, double top) {
        return [=](usdcc_npr::Mesh* mesh) {
            mesh->setSurface(std::make_shared<usdcc_npr::RoundShape>(kind, 2, 2.0, 1.0, top));
        };
    };

    std::printf("-- the flat parts of a mesh\n");
    count("a box", of(box(GfVec3d(-1), GfVec3d(1, 2, 3))), 6);
    count("a floor with a hole", of(floorOf(true)), 1);
    count("a ball", round(usdcc_npr::RoundShape::Kind::kSphere, 1.0), 0);
    count("a cylinder", round(usdcc_npr::RoundShape::Kind::kCylinder, 1.0), 2);
    count("a cone", round(usdcc_npr::RoundShape::Kind::kCylinder, 0.0), 1);
    usdcc_npr::MeshInput globe;
    const int columns = 40, rows = 20;
    const auto onBall = [&](int u, int v) {
        const double a = 2.0 * M_PI * u / columns, b = M_PI * v / rows;
        return GfVec3d(std::sin(b) * std::cos(a), std::sin(b) * std::sin(a), std::cos(b));
    };
    for (int v = 0; v < rows; ++v)
        for (int u = 0; u < columns; ++u)
            addQuad(&globe, onBall(u, v), onBall(u, v + 1), onBall(u + 1, v + 1), onBall(u + 1, v));
    count("a ball of faces", of(globe), 0);
    double area = 0.0;
    for (const usdcc_npr::Flat& flat : flatsOf(of(floorOf(true))))
        area += flat.area;
    check(std::abs(area - (100 - 16 - 6) * 0.25) < 1e-6, "of the right size: " + text(area));

    std::printf("-- tiles in one plane\n");
    // Placed one by one, turned, and far from the origin.
    const GfMatrix4d place = turned(GfVec3d(1, -2, 0.7), 73, GfVec3d(310, -120, 95));
    std::vector<usdcc_npr::MirrorPart> parts;
    usdcc_npr::Mesh tile;
    tile.build(box(GfVec3d(-0.45, -0.45, -0.1), GfVec3d(0.45, 0.45, 0)));
    const std::vector<usdcc_npr::Flat> flats = usdcc_npr::findFlats(tile, [](int) { return true; });
    const usdcc_npr::Flat top =
        *std::find_if(flats.begin(), flats.end(), [](const usdcc_npr::Flat& f) { return f.normal[2] > 0.9; });
    for (int i = 0; i < 900; ++i)
    {
        const GfMatrix4d at(GfMatrix4f(GfMatrix4d().SetTranslate(GfVec3d(i % 30, i / 30, 0)) * place));
        parts.push_back(usdcc_npr::placeFlat(top, i, at, usdcc_npr::roundingOf(tile, at), false));
    }
    std::vector<usdcc_npr::MirrorPlane> planes = usdcc_npr::findPlanes(parts);
    check(planes.size() == 1 && planes[0].parts.size() == 900, "are one mirror: " + std::to_string(planes.size()));
    check(std::abs(planes[0].area - 900 * 0.81) < 1e-3, "as large as all of them: " + text(planes[0].area));
    // A tilt of 1/10 of a degree is not flat, and neither is a step.
    for (const GfMatrix4d& off : {turned(GfVec3d(1, 0, 0), 0.1, GfVec3d(40, 0, 0)),
                                  turned(GfVec3d(1, 0, 0), 0.0, GfVec3d(40, 0, 1e-3))})
    {
        std::vector<usdcc_npr::MirrorPart> with = parts;
        with.push_back(usdcc_npr::placeFlat(top, 900, off * place, usdcc_npr::roundingOf(tile, off * place), false));
        planes = usdcc_npr::findPlanes(with);
        check(planes.size() == 2 && planes[0].parts.size() == 900, "but not with one that is not in the plane");
    }
}

// Many flat parts that are no mirror take no time to speak of. How long that is depends on what else the machine
// does, so the work is counted: each part is gone through only so often, however many there are.
void testMany()
{
    usdcc_npr::MeshInput globe;
    const int columns = 700, rows = 350;
    const auto onBall = [&](int u, int v) {
        const double a = 2.0 * M_PI * u / columns, b = M_PI * v / rows;
        return GfVec3f(float(std::sin(b) * std::cos(a)), float(std::sin(b) * std::sin(a)), float(std::cos(b)));
    };
    for (int v = 0; v <= rows; ++v)
        for (int u = 0; u < columns; ++u)
            globe.points.push_back(onBall(u, v));
    for (int v = 0; v < rows; ++v)
        for (int u = 0; u < columns; ++u)
        {
            const int a = v * columns + u, b = v * columns + (u + 1) % columns;
            globe.triangles.push_back(GfVec3i(a, a + columns, b + columns));
            globe.triangles.push_back(GfVec3i(a, b + columns, b));
        }
    usdcc_npr::Mesh mesh;
    mesh.build(globe);
    const auto start = std::chrono::steady_clock::now();
    size_t steps = 0;
    const size_t found = usdcc_npr::findFlats(mesh, [](int) { return true; }, &steps).size();
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    const size_t triangles = mesh.triangles().size();
    std::printf("     %.2f s\n", seconds);
    check(found == 0, "a ball of " + std::to_string(triangles) + " triangles is no mirror");
    // Five times what it is. With a plane for each part it would be some 50000.
    check(steps < 1000 * triangles, "and that takes " + std::to_string(steps / triangles) + " steps a triangle");
}

void testLimits()
{
    const usdcc_npr::Frame frame = frameFrom(GfVec3d(0.7, -6, 3.2), GfVec3d(0, 0, 0.1), false);
    const Object thing = object("Thing", box(GfVec3d(-0.5, -0.5, 0.2), GfVec3d(0.5, 0.5, 1)));
    const auto mirrorsOf = [&](const std::vector<Object>& objects, const usdcc_npr::Frame& of) {
        return linesOf(objects + std::vector<Object>{thing}, of);
    };
    std::printf("-- which side\n");
    const usdcc_npr::Frame below = frameFrom(GfVec3d(0.7, -6, -3.2), GfVec3d(0, 0, -0.1), false);
    Lines lines = mirrorsOf({kMirror}, below);
    check(lines.mirrors == 0 && lines.reflected.empty(), "the back of a mirror is none");
    const Object under = object("Under", box(GfVec3d(-0.5, -0.5, -1), GfVec3d(0.5, 0.5, -0.2)));
    lines = linesOf({mirror(kMirror, true), under}, below);
    check(lines.mirrors == 1 && !lines.reflected.empty(), "but for one with two sides");
    Object turnedOver = kMirror;
    turnedOver.transform.SetScale(GfVec3d(-1, 1, 1));
    check(mirrorsOf({turnedOver}, frame).mirrors == 1, "a mirrored mirror still faces the same way");
    std::printf("-- in the picture\n");
    Object away = kMirror;
    away.transform.SetTranslate(GfVec3d(30, 0, 0));
    check(mirrorsOf({away}, frame).mirrors == 0, "one beside the picture is none");
    Object edgeOn = kMirror;
    edgeOn.transform.SetTranslate(GfVec3d(0, 0, 3.2));
    check(mirrorsOf({edgeOn}, frame).mirrors == 0, "nor one seen from its side");

    std::printf("-- too many\n");
    std::vector<Object> steps;
    for (int i = 0; i < 10; ++i)
    {
        const double size = 0.1 + 0.05 * i;
        usdcc_npr::MeshInput step;
        addQuad(&step, GfVec3d(-size, 0, 0), GfVec3d(size, 0, 0), GfVec3d(size, size, 0), GfVec3d(-size, size, 0));
        steps.push_back(mirror(object("Step" + std::to_string(i), step,
                                      GfMatrix4d().SetTranslate(GfVec3d(0.3 * i - 1.5, -1.5, -0.05 * i)))));
    }
    usdcc_npr::Scene scene;
    fill(&scene, steps);
    scene.commit(frame, kGoOn);
    check(scene.mirrors().size() == 8, "eight count: " + std::to_string(scene.mirrors().size()));
    check(scene.leftOutMirrors().find("</Step1>") != std::string::npos, "and it says which do not: " +
                                                                            scene.leftOutMirrors());
    usdcc_npr::Frame more = frame;
    more.settings.mirrors = 10;
    scene.commit(more, kGoOn);
    check(scene.mirrors().size() == 10 && scene.leftOutMirrors().empty(), "or as many as one asks for");
    more.settings.mirrors = 0;
    scene.commit(more, kGoOn);
    check(scene.mirrors().empty(), "or none");
    more = frame;
    more.settings.styles.reflection.show = false;
    scene.commit(more, kGoOn);
    check(scene.mirrors().empty(), "nor are there any if nobody asks for lines in them");
}

// -- in pictures

// Looks down -z, so in this mirror it looks along y, at a cube that is not in the picture itself.
struct Stage
{
    UsdStageRefPtr stage = newStage();
    UsdGeomMesh mirror;
    UsdGeomCube cube;

    explicit Stage(bool hasMirror = true)
    {
        mirror = addPanel(stage, "/Mirror", 3.0f, 0.0f);
        UsdGeomXformCommonAPI(mirror).SetRotate(GfVec3f(-45, 0, 0));
        if (hasMirror)
            setMirror(mirror.GetPrim(), true);
        cube = UsdGeomCube::Define(stage, SdfPath("/World/Cube"));
        cube.CreateSizeAttr().Set(2.0);
        UsdGeomXformCommonAPI(cube).SetTranslate(GfVec3d(0.5, 9, 0.3));
        UsdGeomXformCommonAPI(cube).SetRotate(GfVec3f(20, 35, 10));
    }

    static void setMirror(const UsdPrim& prim, bool isMirror)
    {
        UsdGeomPrimvarsAPI(prim)
            .CreatePrimvar(TfToken("npr:mirror"), SdfValueTypeNames->Bool, UsdGeomTokens->constant)
            .Set(isMirror);
    }

    void bind(const UsdPrim& prim, const char* style, const char* relationship = "npr:reflection:style")
    {
        prim.CreateRelationship(TfToken(relationship), false).SetTargets({SdfPath(style)});
    }

    UsdPrim style(const char* path)
    {
        return stage->DefinePrim(SdfPath(path), TfToken("LineStyle"));
    }
};

// Pixels with something in them, well within the mirror's borders and to one side of its middle, or to both.
int pixelsInMirror(const Result& result, int side = 0)
{
    int count = 0;
    for (int y = 65; y < 135; ++y)
        for (int x = 45; x < 155; ++x)
            if (std::abs(x - 100) > 2 && (side == 0 || (x > 100) == (side > 0)) && result.color[4 * at(x, y) + 3] > 0.0f)
                ++count;
    return count;
}

const char* const kShow = "npr:reflection:show";

void testPicture()
{
    Stage scene;
    Viewport viewport(scene.stage, SdfPath("/Camera"));
    const Result without = viewport.render();
    check(pixelsInMirror(without) == 0, "nothing without the setting");
    viewport.set(kShow, VtValue(true));
    const Result with = viewport.render();
    check(pixelsInMirror(with) > 200, "a cube in the mirror: " + std::to_string(pixelsInMirror(with)) + " pixels");
    float most = 0.0f;
    int others = 0, wrong = 0;
    const int mirrorId = *std::max_element(without.primId.begin(), without.primId.end());
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
        {
            const size_t i = at(x, y);
            if (without.primId[i] >= 0 || with.primId[i] < 0)
                continue;
            ++others;
            most = std::max(most, with.color[4 * i + 3]);
            // The plane is z = -y, 1 unit is 20 pixels, and the camera is 10 before it and sees 20 more.
            const double depth = (10.0 + (y + 0.5 - 100.0) / 20.0 - 1.0) / 20.0;
            if (with.primId[i] != mirrorId || std::abs(double(with.depth[i]) - depth) > 0.02)
                ++wrong;
        }
    check(others > 200 && wrong == 0, "with the mirror's id and depth: " + std::to_string(wrong) + " of " +
                                          std::to_string(others) + " are wrong");
    check(std::abs(most - 0.5f) < 0.01f, "half as strong: " + text(double(most)));
    int instance = 0;
    bool isPicked = false;
    for (int x = 60; x < 140 && !isPicked && engineParameters().gpuEnabled; ++x)
        if (std::abs(x - 100) > 5 && with.color[4 * at(x, 110) + 3] > 0.3f)
            isPicked = viewport.pick(x, 110, &instance) == SdfPath("/Mirror");
    // Hydra picks on a graphics device only. Without one there is nothing to check but the ids above.
    check(isPicked || !engineParameters().gpuEnabled, "a click there picks the mirror");

    std::printf("-- settings\n");
    viewport.set("npr:reflection:opacity", VtValue(1.0f));
    viewport.set("npr:reflection:width", VtValue(4.0f));
    viewport.set("npr:reflection:color", VtValue(GfVec3f(1, 0, 0)));
    const Result wide = viewport.render();
    double red = 0.0, all = 0.0;
    for (int y = 65; y < 135; ++y)
        for (int x = 45; x < 155; ++x)
            if (std::abs(x - 100) > 2)
            {
                red += double(wide.color[4 * at(x, y)]);
                all += double(wide.color[4 * at(x, y) + 3]);
            }
    check(all > 0.0 && std::abs(red / all - 1.0) < 1e-3, "a color");
    check(pixelsInMirror(wide) > pixelsInMirror(with) * 3 / 2, "a width: " + std::to_string(pixelsInMirror(wide)));
    viewport.set("npr:reflection:mirrors", VtValue(0));
    check(viewport.render().color == without.color, "no mirrors");
    viewport.set("npr:reflection:mirrors", VtValue(8));
    viewport.set(kShow, VtValue(false));
    check(viewport.render().color == without.color, "and off again");

    std::printf("-- a file\n");
    viewport.set(kShow, VtValue(true));
    viewport.render();
    const std::filesystem::path file = std::filesystem::temp_directory_path() / ("usdcc_npr_mirror_" + method + ".svg");
    check(viewport.invoke("writeSvg", {{"file", VtValue(file.string())}}), "is written");
    std::ifstream stream(file);
    std::stringstream content;
    content << stream.rdbuf();
    stream.close();
    std::filesystem::remove(file);
    check(content.str().find("reflection-crease") != std::string::npos ||
              content.str().find("reflection-outline") != std::string::npos,
          "has the lines in groups of their own");
}

void testStyles()
{
    Stage scene;
    UsdGeomCube second = UsdGeomCube::Define(scene.stage, SdfPath("/World/Second"));
    second.CreateSizeAttr().Set(1.0);
    UsdGeomXformCommonAPI(second).SetTranslate(GfVec3d(-1.8, 9, 0));
    UsdGeomXformCommonAPI(scene.cube).SetTranslate(GfVec3d(1.8, 9, 0));
    Viewport viewport(scene.stage, SdfPath("/Camera"));
    const UsdPrim pale = scene.style("/Pale"), none = scene.style("/None");
    pale.CreateAttribute(TfToken("npr:color"), SdfValueTypeNames->Color3f).Set(GfVec3f(0, 0, 1));
    none.CreateAttribute(TfToken("npr:show"), SdfValueTypeNames->Bool).Set(false);
    check(pixelsInMirror(viewport.render()) == 0, "nothing by itself");
    scene.bind(second.GetPrim(), "/Pale");
    const Result one = viewport.render();
    check(pixelsInMirror(one, -1) > 50 && pixelsInMirror(one, 1) == 0,
          "one object asks for it: " + std::to_string(pixelsInMirror(one, -1)) + " and " +
              std::to_string(pixelsInMirror(one, 1)));
    double blue = 0.0;
    for (size_t i = 0; i < one.color.size(); i += 4)
        blue = std::max(blue, double(one.color[i + 2]));
    check(blue > 0.3, "in its color");
    scene.bind(second.GetPrim(), "/None");
    viewport.set(kShow, VtValue(true));
    const Result other = viewport.render();
    check(pixelsInMirror(other, -1) == 0 && pixelsInMirror(other, 1) > 50, "or wants none");
    scene.bind(scene.stage->GetPrimAtPath(SdfPath("/World")), "/None");
    second.GetPrim().RemoveProperty(TfToken("npr:reflection:style"));
    check(pixelsInMirror(viewport.render()) == 0, "and so do the prims below one");
}

// How far two pictures differ at most, in any color or the coverage of any pixel.
double difference(const std::vector<float>& a, const std::vector<float>& b)
{
    double most = a.size() == b.size() ? 0.0 : HUGE_VAL;
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i)
        most = std::max(most, std::abs(double(a[i]) - double(b[i])));
    return most;
}

double coverage(const std::vector<float>& color)
{
    double sum = 0.0;
    for (size_t i = 3; i < color.size(); i += 4)
        sum += double(color[i]);
    return sum;
}

std::vector<float> over(const std::vector<float>& top, const std::vector<float>& bottom)
{
    std::vector<float> result = top;
    for (size_t i = 0; i < top.size(); ++i)
        result[i] += bottom[i] * (1.0f - top[i / 4 * 4 + 3]);
    return result;
}

// The lines in mirrors by themselves, and all the others.
void testParts()
{
    const char *const kReflection = "npr:reflection", *const kDirect = "npr:direct";
    Stage scene;
    // In front of the mirror, across what is in it.
    UsdGeomCube bar = UsdGeomCube::Define(scene.stage, SdfPath("/Bar"));
    bar.CreateSizeAttr().Set(1.0);
    UsdGeomXformCommonAPI(bar).SetTranslate(GfVec3d(0.7, 0.2, 6));
    UsdGeomXformCommonAPI(bar).SetRotate(GfVec3f(10, 20, 30));
    // In the picture and in the mirror.
    UsdGeomCube twice = UsdGeomCube::Define(scene.stage, SdfPath("/Twice"));
    twice.CreateSizeAttr().Set(0.8);
    UsdGeomXformCommonAPI(twice).SetTranslate(GfVec3d(-1.2, 1.5, 1));
    UsdGeomXformCommonAPI(twice).SetRotate(GfVec3f(15, 25, 5));
    Viewport viewport(scene.stage, SdfPath("/Camera"));
    const std::vector<float> without = viewport.render().color;
    viewport.set(kShow, VtValue(true));
    const std::vector<float> pale = viewport.render().color;
    viewport.addColors({kReflection, kDirect});
    std::printf("-- how strong they are\n");
    check(difference(viewport.render().color, pale) == 0.0, "asking for them changes nothing in the picture");
    const std::vector<float> strong = viewport.color(kReflection);
    const auto most = [](const std::vector<float>& color) {
        float alpha = 0.0f;
        for (size_t i = 3; i < color.size(); i += 4)
            alpha = std::max(alpha, color[i]);
        return alpha;
    };
    check(most(strong) == 1.0f, "a line in a mirror is as strong as another by itself: " + text(most(strong)));
    viewport.set("npr:opacity", VtValue(0.75f));
    viewport.render();
    check(most(viewport.color(kReflection)) == 0.75f, "also if that is not whole");
    viewport.set("npr:opacity", VtValue(1.0f));
    const UsdPrim faint = scene.style("/Faint");
    faint.CreateAttribute(TfToken("npr:opacity"), SdfValueTypeNames->Float).Set(0.25f);
    const TfToken styleOf("npr:reflection:style");
    for (const UsdPrim& prim : scene.stage->GetPseudoRoot().GetChildren())
        prim.CreateRelationship(styleOf).SetTargets({SdfPath("/Faint")});
    viewport.render();
    check(most(viewport.color(kReflection)) == 0.25f,
          "unless a style of the object says otherwise: " + text(most(viewport.color(kReflection))));
    for (UsdPrim prim : scene.stage->GetPseudoRoot().GetChildren())
        prim.RemoveProperty(styleOf);
    std::printf("-- with an opacity\n");
    viewport.set("npr:reflection:opacity", VtValue(0.4f));
    viewport.addColors({});
    const std::vector<float> with = viewport.render().color;
    viewport.addColors({kReflection, kDirect});
    // A half has 11 bits.
    constexpr double kHalf = 2e-3;
    const auto parts = [&](const char* what, double tolerance) {
        const std::vector<float> all = viewport.render().color;
        const std::vector<float> reflected = viewport.color(kReflection), direct = viewport.color(kDirect);
        const double off = difference(over(direct, reflected), all);
        check(coverage(reflected) > 100.0 && coverage(direct) > 100.0 && off <= tolerance,
              std::string(what) + ": one over the other is the picture, but for " + text(off));
        return all;
    };
    check(difference(parts("ink", kHalf), with) == 0.0, "which is the same as if nobody asked for them");
    check(difference(viewport.color(kDirect), without) == 0.0, "the others are what there is without mirrors");
    int both = 0;
    const std::vector<float> reflected = viewport.color(kReflection), direct = viewport.color(kDirect);
    for (size_t i = 3; i < reflected.size(); i += 4)
        both += reflected[i] > 0.2f && direct[i] > 0.5f ? 1 : 0;
    check(both > 5, "what lies under another line is there: " + std::to_string(both) + " pixels");
    viewport.addColors({kReflection});
    viewport.render();
    check(difference(viewport.color(kReflection), reflected) == 0.0, "one can have one of them");
    viewport.addColors({kReflection, kDirect});

    std::printf("-- hidden lines\n");
    viewport.set("npr:hidden:show", VtValue(true));
    viewport.render();
    check(difference(viewport.color(kReflection), reflected) == 0.0, "are not among those in mirrors");
    const double more = coverage(viewport.color(kDirect)) - coverage(direct);
    check(more > 5.0, "but among the others: " + text(more));
    viewport.set("npr:hidden:show", VtValue(false));

    std::printf("-- a sheet\n");
    viewport.set("npr:paper:show", VtValue(true));
    const std::vector<float> sheet = viewport.render().color;
    check(coverage(sheet) == double(kSize) * kSize, "is under the picture");
    check(difference(viewport.color(kReflection), reflected) == 0.0 &&
              difference(viewport.color(kDirect), direct) == 0.0,
          "and in neither part");
    viewport.set("npr:paper:show", VtValue(false));

    std::printf("-- a brush\n");
    viewport.set("npr:medium", VtValue(TfToken("oil")));
    viewport.set("npr:width", VtValue(6.0f));
    viewport.set(kShow, VtValue(false));
    const std::vector<float> painted = viewport.render().color;
    check(coverage(viewport.color(kReflection)) == 0.0, "nothing is in mirrors if nobody asks for lines there");
    check(difference(viewport.color(kDirect), painted) == 0.0, "and the others are all there is");
    viewport.set(kShow, VtValue(true));
    viewport.render();
    check(coverage(viewport.color(kReflection)) > 100.0 && difference(viewport.color(kDirect), painted) == 0.0,
          "a line has the same brush with mirrors: " + text(difference(viewport.color(kDirect), painted)));
    viewport.set("npr:medium", VtValue(TfToken("ink")));
    // Every line runs into the paper in its own way.
    viewport.set("npr:bleed", VtValue(4.0f));
    parts("ink that bleeds", kHalf);
    viewport.set("npr:bleed", VtValue(0.0f));
    viewport.set("npr:width", VtValue(1.5f));

    std::printf("-- a lens\n");
    UsdGeomCamera camera(scene.stage->GetPrimAtPath(SdfPath("/Camera")));
    camera.CreateProjectionAttr().Set(UsdGeomTokens->perspective);
    camera.CreateFocalLengthAttr().Set(100.0f);
    camera.CreateFocusDistanceAttr().Set(4.0f);  // the bar
    camera.CreateFStopAttr().Set(2.0f);
    viewport.render();
    const std::vector<float> sharp = viewport.color(kReflection), bar1 = viewport.color(kDirect);
    viewport.set("npr:depthOfField", VtValue(true));
    viewport.render();
    const std::vector<float> blurred = viewport.color(kReflection);
    const auto strongest = [](const std::vector<float>& color) {
        double most = 0.0;
        for (size_t i = 3; i < color.size(); i += 4)
            most = std::max(most, double(color[i]));
        return most;
    };
    check(coverage(sharp) > 50.0 && strongest(blurred) < 0.8 * strongest(sharp),
          "blurs the lines in mirrors: " + text(strongest(sharp)) + " to " + text(strongest(blurred)));
    check(difference(viewport.color(kDirect), bar1) > 0.1, "and others that are not in focus");
}

struct Look
{
    const char* what;
    const char* shader;
    std::map<std::string, VtValue> inputs;
    bool isMirror;
    const char* connected = nullptr;
};

UsdShadeMaterial addMaterial(const UsdStageRefPtr& stage, const std::string& path, const Look& look)
{
    UsdShadeMaterial material = UsdShadeMaterial::Define(stage, SdfPath(path));
    UsdShadeShader shader = UsdShadeShader::Define(stage, SdfPath(path + "/Surface"));
    shader.CreateIdAttr().Set(TfToken(look.shader));
    for (const auto& [name, value] : look.inputs)
        shader
            .CreateInput(TfToken(name), value.IsHolding<GfVec3f>() ? SdfValueTypeNames->Color3f
                                        : value.IsHolding<int>()   ? SdfValueTypeNames->Int
                                                                   : SdfValueTypeNames->Float)
            .Set(value);
    if (look.connected)
    {
        UsdShadeShader texture = UsdShadeShader::Define(stage, SdfPath(path + "/Texture"));
        texture.CreateIdAttr().Set(TfToken("UsdUVTexture"));
        shader.CreateInput(TfToken(look.connected), SdfValueTypeNames->Float)
            .ConnectToSource(texture.CreateOutput(TfToken("r"), SdfValueTypeNames->Float));
    }
    const bool isMaterialX = std::string(look.shader).rfind("ND_", 0) == 0;
    material.CreateSurfaceOutput(isMaterialX ? TfToken("mtlx") : UsdShadeTokens->universalRenderContext)
        .ConnectToSource(shader.CreateOutput(isMaterialX ? TfToken("out") : TfToken("surface"),
                                             SdfValueTypeNames->Token));
    return material;
}

const char* const kPreview = "UsdPreviewSurface";
const char* const kStandard = "ND_standard_surface_surfaceshader";
const char* const kOpen = "ND_open_pbr_surface_surfaceshader";

void testMaterials()
{
    const VtValue zero(0.0f), one(1.0f), black(GfVec3f(0.0f)), white(GfVec3f(1.0f));
    // An index of refraction of 1.576 reflects 5 %.
    const std::vector<Look> looks = {
        {"a default one", kPreview, {}, false},
        {"plain gloss", kPreview, {{"roughness", zero}}, false},
        {"a little under 5 %", kPreview, {{"roughness", zero}, {"ior", VtValue(1.57f)}}, false},
        {"a little over", kPreview, {{"roughness", zero}, {"ior", VtValue(1.58f)}}, true},
        {"metal", kPreview, {{"roughness", zero}, {"metallic", one}, {"diffuseColor", white}}, true},
        {"black metal", kPreview, {{"roughness", zero}, {"metallic", one}, {"diffuseColor", black}}, false},
        {"metal, just sharp", kPreview, {{"roughness", VtValue(0.05f)}, {"metallic", one}}, true},
        {"metal, just not", kPreview, {{"roughness", VtValue(0.06f)}, {"metallic", one}}, false},
        {"specular", kPreview, {{"roughness", zero}, {"useSpecularWorkflow", VtValue(1)}, {"specularColor", white}}, true},
        {"a coat", kPreview, {{"clearcoat", one}, {"ior", VtValue(1.8f)}}, true},
        {"a textured roughness", kPreview, {{"metallic", one}}, false, "roughness"},
        {"textured metal", kPreview, {{"roughness", zero}}, false, "metallic"},
        {"a default one", kStandard, {}, false},
        {"a dense one", kStandard, {{"specular_roughness", zero}, {"specular_IOR", VtValue(1.9f)}}, true},
        {"its color does not matter", kStandard,
         {{"specular_roughness", zero}, {"specular_IOR", VtValue(1.9f)}}, true, "base"},
        {"half of it", kStandard, {{"specular_roughness", zero}, {"specular_IOR", VtValue(1.9f)}, {"specular", VtValue(.5f)}},
         false},
        {"metal", kStandard, {{"specular_roughness", zero}, {"metalness", one}}, true},
        {"metal of a textured color", kStandard, {{"specular_roughness", zero}, {"metalness", one}}, false, "base"},
        {"a coat", kStandard, {{"coat", one}, {"coat_roughness", zero}, {"coat_IOR", VtValue(1.6f)}}, true},
        {"a rough coat", kStandard, {{"coat", one}, {"coat_IOR", VtValue(1.6f)}}, false},
        {"a default one", kOpen, {}, false},
        {"a dense one", kOpen, {{"specular_roughness", zero}, {"specular_ior", VtValue(1.9f)}}, true},
        {"metal", kOpen, {{"specular_roughness", zero}, {"base_metalness", one}}, true},
        {"a coat", kOpen, {{"coat_weight", one}}, true},
        {"half a coat", kOpen, {{"coat_weight", VtValue(0.5f)}}, false},
        {"an unknown one", "ND_something_surfaceshader", {{"specular_roughness", zero}}, false},
    };
    Stage scene(false);
    Viewport viewport(scene.stage, SdfPath("/Camera"));
    viewport.set(kShow, VtValue(true));
    const auto binding = UsdShadeMaterialBindingAPI::Apply(scene.mirror.GetPrim());
    check(pixelsInMirror(viewport.render()) == 0, "no material, no mirror");
    for (size_t i = 0; i < looks.size(); ++i)
    {
        binding.Bind(addMaterial(scene.stage, "/Looks/M" + std::to_string(i), looks[i]));
        const bool isMirror = pixelsInMirror(viewport.render()) > 200;
        check(isMirror == looks[i].isMirror, std::string(looks[i].shader) + ", " + looks[i].what + ": " +
                                                 (isMirror ? "a mirror" : "none"));
    }

    std::printf("-- changes\n");
    UsdShadeMaterial material = addMaterial(scene.stage, "/Looks/Changing", {"", kStandard, {}, false});
    binding.Bind(material);
    check(pixelsInMirror(viewport.render()) == 0, "at first it is none");
    UsdShadeShader shader(scene.stage->GetPrimAtPath(SdfPath("/Looks/Changing/Surface")));
    // By way of the material's own inputs, as many tools have them.
    UsdShadeInput polish = material.CreateInput(TfToken("polish"), SdfValueTypeNames->Float);
    polish.Set(0.0f);
    shader.CreateInput(TfToken("specular_roughness"), SdfValueTypeNames->Float).ConnectToSource(polish);
    shader.CreateInput(TfToken("specular_IOR"), SdfValueTypeNames->Float).Set(1.9f);
    check(pixelsInMirror(viewport.render()) > 200, "then it is polished");
    polish.Set(0.3f);
    check(pixelsInMirror(viewport.render()) == 0, "and rough again");
    Stage::setMirror(scene.mirror.GetPrim(), true);
    check(pixelsInMirror(viewport.render()) > 200, "a mesh can be one whatever its material is");
    polish.Set(0.0f);
    Stage::setMirror(scene.mirror.GetPrim(), false);
    check(pixelsInMirror(viewport.render()) == 0, "or none");
    scene.mirror.GetPrim().RemoveProperty(TfToken("primvars:npr:mirror"));
    check(pixelsInMirror(viewport.render()) > 200, "or what its material says");

    std::printf("-- a part of a mesh\n");
    binding.UnbindAllBindings();
    UsdGeomSubset subset = UsdGeomSubset::CreateGeomSubset(scene.mirror, TfToken("Right"), UsdGeomTokens->face,
                                                           VtIntArray{1}, UsdShadeTokens->materialBind);
    UsdShadeMaterialBindingAPI::Apply(subset.GetPrim()).Bind(material);
    Result result = viewport.render();
    check(pixelsInMirror(result, -1) == 0 && pixelsInMirror(result, 1) > 50,
          "only that one mirrors: " + std::to_string(pixelsInMirror(result, -1)) + " and " +
              std::to_string(pixelsInMirror(result, 1)));
    binding.Bind(material);
    const UsdShadeMaterial dull(scene.stage->GetPrimAtPath(SdfPath("/Looks/M0")));
    UsdShadeMaterialBindingAPI(subset.GetPrim()).Bind(dull);
    result = viewport.render();
    check(pixelsInMirror(result, -1) > 50 && pixelsInMirror(result, 1) == 0, "or all the others");
}

// Mirrors that are not simply a mesh.
void testShapes()
{
    Stage scene;
    Viewport viewport(scene.stage, SdfPath("/Camera"));
    viewport.set(kShow, VtValue(true));
    const Result flat = viewport.render();
    const int expected = pixelsInMirror(flat);
    const auto compare = [&](const char* what, double most) {
        const Result result = viewport.render();
        double worst = 0.0;
        for (int y = 65; y < 135; ++y)
            for (int x = 45; x < 155; ++x)
                if (std::abs(x - 100) > 2)
                    worst = std::max(worst, std::abs(double(result.color[4 * at(x, y) + 3] - flat.color[4 * at(x, y) + 3])));
        check(expected > 200 && worst <= most, std::string(what) + ": differs by " + text(worst));
    };
    scene.mirror.CreateSubdivisionSchemeAttr().Set(UsdGeomTokens->catmullClark);
    compare("a flat surface", 0.02);
    scene.mirror.CreateSubdivisionSchemeAttr().Set(UsdGeomTokens->none);
    scene.mirror.CreateOrientationAttr().Set(UsdGeomTokens->leftHanded);
    check(pixelsInMirror(viewport.render()) == 0, "one that faces the other way is none");
    scene.mirror.CreateDoubleSidedAttr().Set(true);
    compare("but for one with two sides", 0.0);

    scene.mirror.GetPrim().SetActive(false);
    UsdGeomCylinder plate = UsdGeomCylinder::Define(scene.stage, SdfPath("/Plate"));
    plate.CreateRadiusAttr().Set(4.0);
    plate.CreateHeightAttr().Set(0.5);
    plate.CreateAxisAttr().Set(UsdGeomTokens->z);
    const double lower = 0.25 * std::sqrt(0.5);
    UsdGeomXformCommonAPI(plate).SetTranslate(GfVec3d(0, -lower, -lower));
    UsdGeomXformCommonAPI(plate).SetRotate(GfVec3f(-45, 0, 0));
    Stage::setMirror(plate.GetPrim(), true);
    compare("the end of a cylinder", 0.02);
    plate.GetPrim().SetActive(false);

    // Of nine tiles, that have borders of their own: only what they show is compared.
    UsdGeomPointInstancer tiles = UsdGeomPointInstancer::Define(scene.stage, SdfPath("/Tiles"));
    UsdGeomMesh tile = addPanel(scene.stage, "/Tiles/Tile", 1.0f, 0.0f);
    Stage::setMirror(tile.GetPrim(), true);
    const UsdPrim none = scene.style("/None");
    none.CreateAttribute(TfToken("npr:show"), SdfValueTypeNames->Bool).Set(false);
    scene.bind(tile.GetPrim(), "/None", "npr:style");
    tiles.CreatePrototypesRel().SetTargets({tile.GetPath()});
    VtVec3fArray places;
    for (int i = 0; i < 9; ++i)
        places.push_back(GfVec3f(float(i % 3 - 1) * 2.0f, float(i / 3 - 1) * 2.0f, 0.0f));
    tiles.CreatePositionsAttr().Set(places);
    tiles.CreateProtoIndicesAttr().Set(VtIntArray(9, 0));
    UsdGeomXformCommonAPI(tiles).SetRotate(GfVec3f(-45, 0, 0));
    compare("nine tiles", 0.02);
}

}  // namespace

int main(int argc, char** argv)
{
    const std::string name = argc > 1 ? argv[1] : "";
    if (argc > 2)
        method = argv[2];
    const std::map<std::string, std::function<void()>> cases = {
        {"copy", testCopy},       {"covered", testCovered}, {"fine", testFine},     {"planes", testPlanes},
        {"many", testMany},       {"limits", testLimits},   {"picture", testPicture}, {"styles", testStyles},
        {"parts", testParts},     {"shapes", testShapes},   {"materials", testMaterials},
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
