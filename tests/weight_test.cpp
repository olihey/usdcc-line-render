// The weight of lines: what the shape of a surface is at its outline, and the widths that follow from it and
// from the distance, first without Hydra and then in pictures.
#include "core/scene.h"
#include "core/surface.h"
#include "core/visibility.h"
#include "core/weight.h"

#include "viewport.h"

#include <pxr/base/gf/frustum.h>
#include <pxr/usd/usdGeom/cube.h>
#include <pxr/usd/usdGeom/sphere.h>

#include <functional>
#include <limits>

namespace {

constexpr double kTurn = 6.283185307179586;

bool isNear(double a, double b, double tolerance) { return std::abs(a - b) <= tolerance; }

std::string text(double value) { return std::to_string(value); }

// A grid of quads around two circles, or from pole to pole: `place` gets two numbers from 0 to 1. Each quad
// is two triangles, whose diagonal changes sides at random for `isMixed`.
usdcc_npr::MeshInput grid(int columns, int rows, const std::function<GfVec3d(double, double)>& place,
                          bool isMixed = false)
{
    usdcc_npr::MeshInput input;
    unsigned random = 1;
    for (int row = 0; row <= rows; ++row)
        for (int column = 0; column < columns; ++column)
            input.points.push_back(GfVec3f(place(double(column) / columns, double(row) / rows)));
    for (int row = 0; row < rows; ++row)
        for (int column = 0; column < columns; ++column)
        {
            const int right = (column + 1) % columns;
            const int a = row * columns + column, b = row * columns + right, c = b + columns, d = a + columns;
            random = random * 1103515245u + 12345u;
            const bool isOther = isMixed && (random >> 16) % 2;
            for (const GfVec3i& t : isOther ? std::vector<GfVec3i>{{a, b, d}, {b, c, d}}
                                            : std::vector<GfVec3i>{{a, b, c}, {a, c, d}})
            {
                input.triangles.push_back(t);
                input.triangleFaces.push_back(row * columns + column);
            }
        }
    return input;
}

GfVec3d onBall(double u, double v)
{
    const double ring = std::sin(0.5 * kTurn * v);
    return GfVec3d(ring * std::cos(kTurn * u), ring * std::sin(kTurn * u), -std::cos(0.5 * kTurn * v));
}

// The camera looks down -z from `distance` before the origin, or without a perspective, and 1 unit at the
// origin is 100 pixels.
usdcc_npr::Frame frameAt(double distance, bool isParallel)
{
    usdcc_npr::Frame frame;
    frame.width = frame.height = 800;
    frame.window = GfRect2i(GfVec2i(0, 0), GfVec2i(799, 799));
    GfFrustum frustum;
    if (isParallel)
        frustum.SetOrthographic(-4, 4, -4, 4, 0.1, 1000);
    else
        frustum.SetPerspective(2.0 * std::atan(4.0 / distance) * 360.0 / kTurn, 1.0, 0.1, 1000);
    frame.projection = frustum.ComputeProjectionMatrix();
    frame.view.SetTranslate(GfVec3d(0, 0, -distance));
    frame.settings.styles.line.shapeWeight = 1.0f;
    return frame;
}

std::vector<usdcc_npr::Segment> linesOf(const std::function<void(usdcc_npr::Mesh*)>& build, const GfMatrix4d& transform,
                                        const usdcc_npr::Frame& frame)
{
    usdcc_npr::Scene scene;
    const auto mesh = std::make_shared<usdcc_npr::Mesh>();
    build(mesh.get());
    usdcc_npr::Placement placement;
    placement.instances = {transform};
    placement.styles = {{}};
    placement.instanceStyles = {0};
    scene.setMesh(SdfPath("/Mesh"), mesh, placement);
    scene.applyEdits();
    const auto goOn = [] { return false; };
    scene.commit(frame, goOn);
    usdcc_npr::StyleTable styles(frame.settings.styles, [](const SdfPath&) { return nullptr; });
    styles.add({});
    std::vector<usdcc_npr::Segment> segments;
    usdcc_npr::findSegments(scene, frame, styles, {0}, goOn, &segments);
    return segments;
}

// How far the radius at an outline is from what it should be there, as a part of it: on average and at worst.
void checkRadius(const std::string& what, const std::vector<usdcc_npr::Segment>& segments,
                 const std::function<double(const GfVec2d&)>& expected, double tolerance)
{
    double worst = 0.0, sum = 0.0, length = 0.0;
    for (const usdcc_npr::Segment& segment : segments)
    {
        if (segment.style != usdcc_npr::StyleTable::index(usdcc_npr::kLineOutline, false))
            continue;
        const GfVec2d middle = (GfVec2d(segment.p[0]) + GfVec2d(segment.p[1])) * 0.5 - GfVec2d(400);
        const double wanted = expected(middle / 100.0);
        if (wanted < 0.0)
            continue;
        const double off = std::log(segment.turn.radius / wanted), piece = (segment.p[1] - segment.p[0]).GetLength();
        worst = std::max(worst, std::abs(off));
        sum += off * piece;
        length += piece;
    }
    check(length > 50.0 && std::abs(sum / length) < tolerance,
          what + ": off by " + text(length > 0.0 ? sum / length : -1.0) + " on average, " + text(worst) + " at worst");
}

void testRadius()
{
    std::printf("-- the radius of a surface at its outline\n");
    const auto round = [](usdcc_npr::RoundShape::Kind kind, int axis, double height, double bottom, double top) {
        return [=](usdcc_npr::Mesh* mesh) {
            mesh->setSurface(std::make_shared<usdcc_npr::RoundShape>(kind, axis, height, bottom, top));
        };
    };
    const auto of = [](const usdcc_npr::MeshInput& input) {
        return [=](usdcc_npr::Mesh* mesh) { mesh->build(input); };
    };
    const auto always = [](double radius) { return [=](const GfVec2d&) { return radius; }; };
    using Kind = usdcc_npr::RoundShape::Kind;
    const GfMatrix4d still(1.0);
    for (const double radius : {0.1, 1.0, 3.0})
        checkRadius("a ball of " + text(radius), linesOf(round(Kind::kSphere, 2, 0, radius, radius), still, frameAt(50, true)),
                    always(100 * radius), 0.02);
    // Its outline is nearer to the camera than its middle.
    checkRadius("a near ball", linesOf(round(Kind::kSphere, 2, 0, 1, 1), still, frameAt(5, false)),
                always(100 * 5 / (5 - 1.0 / 5)), 0.02);
    GfMatrix4d turned;
    turned.SetRotate(GfRotation(GfVec3d(1, 2, 3), 50));
    checkRadius("a mesh of a ball", linesOf(of(grid(48, 24, onBall)), turned, frameAt(50, true)), always(100), 0.03);
    checkRadius("with mixed diagonals", linesOf(of(grid(48, 24, onBall, true)), turned, frameAt(50, true)), always(100),
                0.03);
    checkRadius("a mirrored one",
                linesOf(of(grid(48, 24, onBall)), turned * GfMatrix4d().SetScale(GfVec3d(-1, 1, 1)), frameAt(50, true)),
                always(100), 0.03);
    // Three times as deep as wide: gentler at its outline, by the square of that.
    checkRadius("a stretched ball",
                linesOf(of(grid(64, 48, onBall)), GfMatrix4d().SetScale(GfVec3d(1, 1, 3)), frameAt(50, true)),
                always(900), 0.05);
    const auto isSide = [](double radius) {
        return [=](const GfVec2d& at) { return std::abs(at[1]) < 1.4 ? radius : -1.0; };
    };
    checkRadius("a cylinder", linesOf(round(Kind::kCylinder, 1, 3, 0.5, 0.5), still, frameAt(50, true)), isSide(50), 0.02);
    // A ring lying in the picture: inside its hole the surface is a saddle, and still bends as much away.
    const auto onRing = [](double u, double v) {
        const double ring = 2 + 0.5 * std::cos(kTurn * v);
        return GfVec3d(ring * std::cos(kTurn * u), ring * std::sin(kTurn * u), 0.5 * std::sin(kTurn * v));
    };
    checkRadius("a ring", linesOf(of(grid(96, 32, onRing)), still, frameAt(50, true)), always(50), 0.03);
    // Seen a little from the side its outline runs along both bends, and changes sharpness.
    GfMatrix4d tipped;
    tipped.SetRotate(GfRotation(GfVec3d(1, 0, 0), 90));
    checkRadius("a ring from the side", linesOf(of(grid(192, 64, onRing)), tipped, frameAt(50, true)),
                [](const GfVec2d& at) {
                    // On top it is flat along the view, at the far left and right it bends by the large circle.
                    return std::abs(at[0]) > 2.05 && std::abs(at[1]) < 0.4
                               ? 100 * (2 + std::sqrt(std::max(0.25 - at[1] * at[1], 0.0)))  / (std::sqrt(std::max(0.25 - at[1] * at[1], 0.0)) / 0.5)
                               : -1.0;
                },
                0.05);

    std::printf("-- edges\n");
    const auto sharpnessOf = [&](double degrees) {
        // A roof, seen from above.
        const double slope = std::tan(degrees * kTurn / 720.0);
        usdcc_npr::MeshInput roof;
        roof.points = {GfVec3f(-1, -1, float(-slope)), GfVec3f(0, -1, 0), GfVec3f(1, -1, float(-slope)),
                       GfVec3f(-1, 1, float(-slope)), GfVec3f(0, 1, 0), GfVec3f(1, 1, float(-slope))};
        roof.triangles = {GfVec3i(0, 1, 4), GfVec3i(0, 4, 3), GfVec3i(1, 2, 5), GfVec3i(1, 5, 4)};
        roof.triangleFaces = {0, 0, 1, 1};
        for (const usdcc_npr::Segment& segment : linesOf(of(roof), still, frameAt(50, true)))
            if (segment.style == usdcc_npr::StyleTable::index(usdcc_npr::kLineCrease, false))
                return segment.turn.radius == 0.0f ? double(segment.turn.sharpness) : -1.0;
        return -2.0;
    };
    check(sharpnessOf(29) == -2.0, "no crease below the crease angle");
    check(isNear(sharpnessOf(30.1), 0, 0.01) && isNear(sharpnessOf(60), 0.5, 0.01) && isNear(sharpnessOf(90), 1, 0.01) &&
              sharpnessOf(120) == 1.0,
          "a crease is as sharp as its angle");
}

usdcc_npr::StrokePoint point(double x, double distance, const usdcc_npr::Turn& turn = {})
{
    usdcc_npr::StrokePoint p{};
    p.p = GfVec2f(float(x), 0);
    p.distance = float(x);
    p.place = GfVec4d(0, 0, 0, 1) / distance;
    p.turn = turn;
    return p;
}

double widthAt(const std::vector<usdcc_npr::StrokePoint>& line, double x)
{
    for (size_t i = 0; i + 1 < line.size(); ++i)
        if (x <= line[i + 1].distance && line[i + 1].distance > line[i].distance)
            return mix(line[i], line[i + 1], (x - line[i].distance) / (line[i + 1].distance - line[i].distance)).width;
    return line.back().width;
}

void testWidths()
{
    std::printf("-- by distance\n");
    usdcc_npr::LineStyle style;
    style.width = 4;
    const auto weigh = [&](std::vector<usdcc_npr::StrokePoint> line, double middle = 10.0, bool isClosed = false) {
        usdcc_npr::weighLine(style, middle, isClosed, &line);
        return line;
    };
    check(weigh({point(0, 10), point(100, 20)}).size() == 2, "nothing without being asked for");
    style.distanceWeight = 1.0f;
    std::vector<usdcc_npr::StrokePoint> line = weigh({point(0, 10), point(100, 40)});
    check(isNear(widthAt(line, 0), 4, 1e-4) && isNear(widthAt(line, 100), 1, 1e-4), "as things get smaller");
    check(isNear(widthAt(line, 50), 4 * 10 * 0.5 * (1.0 / 10 + 1.0 / 40), 1e-3), "all along a line");
    line = weigh({point(0, 1), point(100, 1)});
    check(widthAt(line, 50) == 8.0, "twice as wide is the most");
    style.distanceWeight = 0.5f;
    line = weigh({point(0, 10), point(100, 160)});
    bool isRight = true;
    for (int x = 0; x <= 100; ++x)
        isRight = isRight && isNear(widthAt(line, x), 4 * std::sqrt(10 * (1.0 / 10 + (1.0 / 160 - 1.0 / 10) * x / 100)), 0.03);
    check(isRight && isNear(widthAt(line, 100), 1, 1e-4), "half as much");
    style.fullDistance = 40.0f;
    check(isNear(widthAt(weigh({point(0, 160), point(100, 160)}), 50), 2, 1e-4), "from another distance");
    check(isNear(widthAt(weigh({point(0, 160), point(100, 160)}, 0.0), 50), 4, 1e-4), "nothing without a perspective");
    style.distanceWeight = 0.0f;

    std::printf("-- by shape\n");
    const usdcc_npr::Turn half{32.0f, 1.0f}, gentle{1e9f, 1.0f}, tight{1e-3f, 1.0f}, flat{0.0f, 0.0f}, square;
    const auto widthOf = [&](float strength, const usdcc_npr::Turn& turn) {
        style.shapeWeight = strength;
        const double width = widthAt(weigh({point(0, 1, turn), point(100, 1, turn)}), 50) / 4;
        return std::round(width * 1000) / 1000;
    };
    check(widthOf(0.8f, gentle) == 0.2 && widthOf(0.8f, half) == 0.6 && widthOf(0.8f, tight) == 1, "thin where gentle");
    check(widthOf(-0.8f, gentle) == 1 && widthOf(-0.8f, half) == 0.6 && widthOf(-0.8f, tight) == 0.2, "thin where sharp");
    check(widthOf(0.8f, flat) == 0.2 && widthOf(0.8f, square) == 1, "a crease by its angle");
    check(widthOf(-0.8f, flat) == 1 && widthOf(-0.8f, square) == 1, "but not the other way round");

    std::printf("-- from one shape to the next\n");
    style.shapeWeight = 1.0f;
    const std::vector<usdcc_npr::StrokePoint> two = {point(0, 1, tight), point(100, 1, gentle), point(200, 1, gentle)};
    line = weigh(two);
    double steepest = 0.0;
    for (int x = 1; x <= 200; ++x)
        steepest = std::max(steepest, std::abs(widthAt(line, x) - widthAt(line, x - 1)));
    check(isNear(widthAt(line, 0), 4, 0.01) && isNear(widthAt(line, 100), 2, 0.01) && isNear(widthAt(line, 200), 0, 0.01) &&
              steepest < 0.1,
          "bit by bit: " + text(steepest));
    line = weigh(two, 10.0, true);
    check(isNear(widthAt(line, 0), 2, 0.01) && line.front().width == line.back().width, "also where a ring closes");
    std::vector<usdcc_npr::StrokePoint> steps;
    for (int i = 0; i <= 400; ++i)
        steps.push_back(point(i * 0.5, 1, i % 2 ? usdcc_npr::Turn{20, 1} : usdcc_npr::Turn{50, 1}));
    line = weigh(steps);
    double low = 1e9, high = 0.0;
    for (int x = 0; x <= 200; ++x)
    {
        low = std::min(low, widthAt(line, x));
        high = std::max(high, widthAt(line, x));
    }
    check(high - low < 0.05, "small steps do not show: " + text(high - low));
    check(weigh({point(5, 1), point(5, 1)}).size() == 2 && weigh({}).empty(), "lines without a length");
}

// How wide the lines between two pixels of a row are.
float across(const Result& result, int from, int to, int y)
{
    float sum = 0.0f;
    for (int x = from; x < to; ++x)
        sum += result.color[at(x, y) * 4 + 3];
    return sum;
}

void testPicture()
{
    // Each unit is 20 pixels at a distance of 10, where the camera is: a cube there, and one twice as far that
    // looks as large.
    const UsdStageRefPtr stage = newStage();
    const UsdGeomCamera camera = UsdGeomCamera::Get(stage, SdfPath("/Camera"));
    camera.GetProjectionAttr().Set(UsdGeomTokens->perspective);
    camera.CreateFocalLengthAttr().Set(100.0f);
    camera.GetClippingRangeAttr().Set(GfVec2f(1, 1000));
    const auto addCube = [&](const char* path, const GfVec3d& place, double size) {
        const UsdGeomCube cube = UsdGeomCube::Define(stage, SdfPath(path));
        cube.CreateSizeAttr().Set(size);
        UsdGeomXformCommonAPI(cube).SetTranslate(place);
    };
    // Their front faces are at 0 and at -10.
    addCube("/Near", GfVec3d(-2, 0, -1), 2);
    addCube("/Far", GfVec3d(4, 0, -12), 4);
    const UsdPrim style = stage->DefinePrim(SdfPath("/Style"), TfToken("LineStyle"));
    const auto set = [&](const char* name, float value) {
        style.CreateAttribute(TfToken(name), SdfValueTypeNames->Float, true).Set(value);
    };
    for (const char* const path : {"/Near", "/Far"})
        stage->GetPrimAtPath(SdfPath(path))
            .CreateRelationship(TfToken("npr:style"), true)
            .SetTargets({SdfPath("/Style")});
    set("npr:width", 4.0f);

    std::printf("-- the distance\n");
    Viewport viewport(stage, SdfPath("/Camera"));
    // The outer sides of both, which nothing else is close to.
    const auto nearWidth = [&](const Result& result) { return double(across(result, 30, 50, 100)); };
    const auto farWidth = [&](const Result& result) { return double(across(result, 150, 170, 100)); };
    const Result plain = viewport.render();
    check(isNear(nearWidth(plain), 4, 0.1) && isNear(farWidth(plain), 4, 0.1),
          "none unless asked for: " + text(nearWidth(plain)) + " and " + text(farWidth(plain)));
    set("npr:distanceWeight", 1.0f);
    const Result own = viewport.render();
    check(isNear(nearWidth(own) / farWidth(own), 2, 0.1) && nearWidth(own) > 4 && farWidth(own) < 4,
          "a line twice as far is half as wide: " + text(nearWidth(own)) + " and " + text(farWidth(own)));
    set("npr:fullDistance", 10.0f);
    Result result = viewport.render();
    check(isNear(nearWidth(result), 4, 0.1) && isNear(farWidth(result), 2, 0.1), "from a distance of one's own");
    set("npr:distanceWeight", 0.5f);
    result = viewport.render();
    check(isNear(nearWidth(result), 4, 0.1) && isNear(farWidth(result), 4 / std::sqrt(2.0), 0.1), "half as much");
    set("npr:distanceWeight", 1.0f);
    set("npr:fullDistance", 1.0f);
    result = viewport.render();
    check(result.linePixels() > 0 && nearWidth(result) < 1, "far beyond it lines are faint");
    set("npr:fullDistance", 1000.0f);
    check(isNear(nearWidth(viewport.render()), 8, 0.1), "and at most twice as wide before it");
    set("npr:distanceWeight", 0.0f);
    check(viewport.render().color == plain.color, "and back");

    std::printf("-- the shape\n");
    // Without a perspective, 20 pixels a unit: a ball of 40 pixels, and a cube beside it.
    const UsdStageRefPtr flat = newStage();
    const UsdGeomSphere ball = UsdGeomSphere::Define(flat, SdfPath("/Ball"));
    ball.CreateRadiusAttr().Set(2.0);
    UsdGeomXformCommonAPI(ball).SetTranslate(GfVec3d(-2.5, 0, 0));
    const UsdGeomCube cube = UsdGeomCube::Define(flat, SdfPath("/Cube"));
    cube.CreateSizeAttr().Set(2.0);
    UsdGeomXformCommonAPI(cube).SetTranslate(GfVec3d(2.5, 0, 0));
    Viewport shapes(flat, SdfPath("/Camera"));
    shapes.set("npr:width", VtValue(4.0f));
    const auto ballWidth = [&](const Result& r) { return double(across(r, 0, 20, 100)); };
    const auto cubeWidth = [&](const Result& r) { return double(across(r, 160, 180, 100)); };
    const Result even = shapes.render();
    check(isNear(ballWidth(even), 4, 0.1) && isNear(cubeWidth(even), 4, 0.1), "none unless asked for");
    // Half of the effect is at 8 widths, so a ball of 40 pixels is 40 / 72 of the way.
    const double gentle = 40.0 / 72.0;
    shapes.set("npr:shapeWeight", VtValue(0.9f));
    result = shapes.render();
    check(isNear(ballWidth(result), 4 * (1 - 0.9 * gentle), 0.1) && isNear(cubeWidth(result), 4, 0.1),
          "a round one is thinner than a sharp one: " + text(ballWidth(result)));
    shapes.set("npr:shapeWeight", VtValue(-0.9f));
    result = shapes.render();
    check(isNear(ballWidth(result), 4 * (1 - 0.9 * (1 - gentle)), 0.1) && isNear(cubeWidth(result), 4, 0.1),
          "thin where it turns sharply: " + text(ballWidth(result)));
    ball.CreateRadiusAttr().Set(0.5);
    const double little = across(shapes.render(), 30, 45, 100);
    check(little < ballWidth(result) - 0.3, "and thinner for a small ball: " + text(little));
    shapes.set("npr:shapeWeight", VtValue(0.0f));
    ball.CreateRadiusAttr().Set(2.0);
    check(shapes.render().color == even.color, "and back");
    // Only what lies under the line has it.
    shapes.set("npr:under:show", VtValue(true));
    shapes.set("npr:under:width", VtValue(12.0f));
    shapes.set("npr:under:shapeWeight", VtValue(0.9f));
    result = shapes.render();
    const double ballUnder = across(result, 0, 25, 100), cubeUnder = across(result, 155, 185, 100);
    check(ballUnder < cubeUnder - 1.0 && isNear(cubeUnder, 12, 0.1),
          "for a line under a line alone: " + text(ballUnder) + ", " + text(cubeUnder));
    shapes.set("npr:under:show", VtValue(false));
    shapes.set("npr:distanceWeight", VtValue(1.0f));
    check(shapes.render().color == even.color, "no distance without a perspective");

    std::printf("-- values that make no sense\n");
    const float nan = std::numeric_limits<float>::quiet_NaN(), infinite = std::numeric_limits<float>::infinity();
    for (const float value : {nan, infinite, -infinite, -1e30f, 1e30f})
    {
        for (const char* const name : {"npr:distanceWeight", "npr:fullDistance", "npr:shapeWeight"})
            set(name, value);
        const Result picture = viewport.render();
        check(std::all_of(picture.color.begin(), picture.color.end(), [](float c) { return std::isfinite(c); }),
              "a picture all the same: " + text(value));
    }
}

}  // namespace

int main(int argc, char** argv)
{
    const std::string name = argc > 1 ? argv[1] : "";
    if (argc > 2)
        method = argv[2];
    if (name == "radius")
        testRadius();
    else if (name == "widths")
        testWidths();
    else if (name == "picture")
        testPicture();
    else
        check(false, "knows the case " + name);
    return failures ? 1 : 0;
}
