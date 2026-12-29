// Tones of a volume and shapes in them, without Hydra.
#include "core/scene.h"
#include "core/shapes.h"
#include "core/toneMap.h"

#include <pxr/base/gf/frustum.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace pxr;
using namespace ulr;

namespace {

int failures = 0;

void check(bool ok, const std::string& what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++failures;
}

bool isNear(double a, double b, double tolerance) { return std::abs(a - b) <= tolerance; }

// `voxels` along each side of a box from -half to half, each with what `density` says of its place.
Volume box(int voxels, double half, const std::function<double(const GfVec3d&)>& density)
{
    Volume volume;
    volume.size[0] = volume.size[1] = volume.size[2] = voxels;
    volume.toObject = GfMatrix4d().SetScale(2.0 * half / (voxels - 1)) * GfMatrix4d().SetTranslate(GfVec3d(-half));
    volume.density.resize(size_t(voxels) * size_t(voxels) * size_t(voxels));
    for (int z = 0; z < voxels; ++z)
        for (int y = 0; y < voxels; ++y)
            for (int x = 0; x < voxels; ++x)
                volume.density[volume.index(x, y, z)] = float(density(volume.toObject.Transform(GfVec3d(x, y, z))));
    return volume;
}

// The same smoke everywhere from -1 to 1.
Volume block()
{
    return box(17, 1.0, [](const GfVec3d&) { return 1.0; });
}

// A ball with a soft border and a radius of about 1.
Volume ball()
{
    return box(48, 1.5, [](const GfVec3d& p) { return std::clamp((1.0 - p.GetLength()) / 0.2 + 0.5, 0.0, 1.0); });
}

// From z = 10 to the middle of the scene. The picture is 4 high at z = 0.
Frame frameOf(int width, int height, bool isParallel)
{
    GfFrustum frustum;
    frustum.SetPosition(GfVec3d(0, 0, 10));
    const double aspect = double(width) / double(height);
    if (isParallel)
        frustum.SetProjectionType(GfFrustum::Orthographic);
    const double half = isParallel ? 2.0 : 0.2;
    frustum.SetWindow(GfRange2d(GfVec2d(-half * aspect, -half), GfVec2d(half * aspect, half)));
    frustum.SetNearFar(GfRange1d(1.0, 100.0));
    Frame frame;
    frame.view = frustum.ComputeViewMatrix();
    frame.projection = frustum.ComputeProjectionMatrix();
    frame.width = width;
    frame.height = height;
    frame.window = GfRect2i(GfVec2i(0), width, height);
    return frame;
}

ToneMap look(const Volume& volume, const Frame& frame, double strength = 0.0, const Scene* scene = nullptr,
             const GfMatrix4d& toWorld = GfMatrix4d(1.0))
{
    ToneMap map;
    check(makeToneMap(volume, toWorld, frame, scene, strength, nullptr, &map), "a map is made");
    return map;
}

// The largest difference between two pictures.
double difference(const Field& a, const Field& b)
{
    if (a.values.size() != b.values.size())
        return HUGE_VAL;
    double most = 0.0;
    for (size_t i = 0; i < a.values.size(); ++i)
        most = std::max(most, double(std::abs(a.values[i] - b.values[i])));
    return most;
}

// A sheet that looks at the camera, from `left` to the right of the picture.
void addSheet(Scene* scene, double left, double z)
{
    MeshInput input;
    const float x = float(left), depth = float(z);
    input.points = {{x, -5, depth}, {5, -5, depth}, {5, 5, depth}, {x, 5, depth}};
    input.triangles = {{0, 1, 2}, {0, 2, 3}};
    const auto mesh = std::make_shared<Mesh>();
    mesh->build(input);
    Placement placement;
    placement.instances = {GfMatrix4d(1.0)};
    placement.styles = {{}};
    placement.instanceStyles = {0};
    scene->setMesh(SdfPath("/Sheet"), mesh, placement);
    scene->applyEdits();
}

void testTones()
{
    // What smoke hides that is the same everywhere is known.
    for (const bool isParallel : {true, false})
    {
        const ToneMap map = look(block(), frameOf(101, 101, isParallel), 0.7);
        const float middle = map.alpha.at(50, 50);
        check(isNear(middle, 1.0 - std::exp(-0.7 * 2.0), 1e-4), "a block hides as much as it is thick: " + std::to_string(middle));
        check(map.alpha.at(2, 50) == 0.0f && map.depth.at(2, 50) == 1.0f, "beside it is nothing");
    }

    const Frame frame = frameOf(200, 200, false);
    Volume smoke = ball();
    const ToneMap map = look(smoke, frame);
    check(map.alpha.at(100, 100) > 0.95f, "the body of the smoke hides what is behind it");
    check(map.lit.at(70, 130) > map.lit.at(130, 70) + 0.2f,
          "it is lit from the upper left: " + std::to_string(map.lit.at(70, 130)) + " and " + std::to_string(map.lit.at(130, 70)));
    float low = 1.0f, high = 0.0f;
    for (const Field* field : {&map.alpha, &map.lit, &map.heat, &map.depth})
        for (const float value : field->values)
        {
            low = std::min(low, value);
            high = std::max(high, value);
        }
    check(low >= 0.0f && high <= 1.0f, "all is from 0 to 1");
    check(difference(map.heat, Field(200, 200)) == 0.0, "nothing is hot in smoke that does not say so");

    const ToneMap again = look(smoke, frame, map.strength);
    check(difference(map.alpha, again.alpha) == 0.0 && difference(map.lit, again.lit) == 0.0,
          "the strength it finds gives the same picture");
    check(isNear(look(smoke, frameOf(50, 40, false)).strength, map.strength, 1e-9), "a smaller picture has the same strength");
    // The same smoke with twice the numbers is as strong with half the strength.
    Volume dense = smoke;
    for (float& value : dense.density)
        value *= 2.0f;
    check(isNear(look(dense, frame).strength, 0.5 * map.strength, 1e-6 * map.strength), "denser smoke needs less strength");

    // What is hot is so where it is seen.
    smoke.heat.assign(smoke.density.size(), 0.0f);
    for (int z = 0; z < smoke.size[2]; ++z)
        for (int y = 0; y < smoke.size[1]; ++y)
            for (int x = 0; x < smoke.size[0] / 2; ++x)
                smoke.heat[smoke.index(x, y, z)] = 1.0f;
    const ToneMap hot = look(smoke, frame);
    check(hot.heat.at(70, 100) > 0.99f && hot.heat.at(130, 100) < 0.01f, "the left half is hot");

    // Moved and turned by the prim it is of.
    const ToneMap moved = look(ball(), frame, map.strength, nullptr, GfMatrix4d().SetTranslate(GfVec3d(1.0, 0.0, 0.0)));
    check(moved.alpha.at(150, 100) > 0.95f && moved.alpha.at(40, 100) == 0.0f, "it is where its place says");
}

void testDepth()
{
    const Frame frame = frameOf(101, 101, false);
    const auto depthOf = [&](double z) {
        return (frame.view * frame.projection).Transform(GfVec3d(0, 0, z))[2] * 0.5 + 0.5;
    };
    const float thin = look(block(), frame, 0.001).depth.at(50, 50), thick = look(block(), frame, 1000.0).depth.at(50, 50);
    check(isNear(thin, depthOf(0.0), 1e-4), "thin smoke is as far as its middle");
    check(isNear(thick, depthOf(1.0), 1e-3), "thick smoke is as far as its front");
}

void testSurfaces()
{
    Frame frame = frameOf(100, 100, false);
    const auto goOn = [] { return false; };
    const ToneMap alone = look(block(), frame, 0.7);
    const auto behind = [&](double z) {
        Scene scene;
        addSheet(&scene, 0.0, z);
        scene.commit(frame, goOn);
        return look(block(), frame, 0.7, &scene);
    };
    const ToneMap front = behind(3.0), middle = behind(0.0), back = behind(-3.0);
    check(front.alpha.at(60, 50) == 0.0f && front.depth.at(60, 50) == 1.0f, "a sheet in front hides the smoke");
    check(front.alpha.at(40, 50) == alone.alpha.at(40, 50), "but not beside it");
    // The ray is a little longer than the way straight ahead.
    check(isNear(middle.alpha.at(55, 50), 1.0 - std::exp(-0.7), 2e-3),
          "one in the middle hides half of it: " + std::to_string(middle.alpha.at(55, 50)));
    check(difference(back.alpha, alone.alpha) == 0.0, "one behind it changes nothing");
    frame.settings.hideOccluded = false;
    check(difference(behind(3.0).alpha, alone.alpha) == 0.0, "nor does any if nothing hides anything");
}

void testParts()
{
    // A picture of a part of another.
    const Frame whole = frameOf(120, 90, false);
    Frame part = whole;
    part.width = 50;
    part.height = 40;
    part.window = GfRect2i(GfVec2i(-30, -20), 120, 90);
    const ToneMap all = look(ball(), whole), some = look(ball(), part);
    bool isSame = true;
    for (int y = 0; y < part.height; ++y)
        for (int x = 0; x < part.width; ++x)
            isSame = isSame && some.alpha.at(x, y) == all.alpha.at(x + 30, y + 20) &&
                     some.lit.at(x, y) == all.lit.at(x + 30, y + 20) && some.depth.at(x, y) == all.depth.at(x + 30, y + 20);
    check(isSame, "a part of a picture is the same by itself");
}

void testNothing()
{
    const Frame frame = frameOf(40, 40, false);
    const Field none(40, 40);
    check(difference(look(Volume(), frame).alpha, none) == 0.0, "no voxels");
    const ToneMap empty = look(box(8, 1.0, [](const GfVec3d&) { return 0.0; }), frame);
    check(difference(empty.alpha, none) == 0.0 && empty.strength == 0.0, "no smoke in them");
    check(difference(look(ball(), frame, 0.0, nullptr, GfMatrix4d().SetScale(GfVec3d(1, 0, 1))).alpha, none) == 0.0, "made flat");
    check(difference(look(ball(), frame, 0.0, nullptr, GfMatrix4d().SetTranslate(GfVec3d(0, 0, 20))).alpha, none) == 0.0,
          "behind the camera");
    ToneMap map;
    check(!makeToneMap(ball(), GfMatrix4d(1.0), frame, nullptr, 0.0, [] { return true; }, &map), "it can be stopped");
}

// How far a place is from the middle of a round shape, less its radius.
double beyond(const GfVec2f& p, double x, double y, double radius)
{
    return std::hypot(double(p[0]) - x, double(p[1]) - y) - radius;
}

void testBorders()
{
    // A ring around (50, 40).
    Field ring(100, 80);
    for (int y = 0; y < ring.height; ++y)
        for (int x = 0; x < ring.width; ++x)
            ring.set(x, y) = float(10.0 - std::abs(std::hypot(x + 0.5 - 50.0, y + 0.5 - 40.0) - 20.0));
    const std::vector<Border> borders = findBorders(ring, 0.0f, 10.0);
    check(borders.size() == 2, "a ring has two borders");
    if (borders.size() == 2)
    {
        check(isNear(areaOf(borders[0]), M_PI * 900.0, 20.0), "around it: " + std::to_string(areaOf(borders[0])));
        check(isNear(areaOf(borders[1]), -M_PI * 100.0, 10.0), "around the hole: " + std::to_string(areaOf(borders[1])));
        double worst = 0.0, shortest = 1e30, longest = 0.0;
        for (size_t i = 0; i < borders[0].size(); ++i)
        {
            worst = std::max(worst, std::abs(beyond(borders[0][i], 50.0, 40.0, 30.0)));
            const double step = double((borders[0][(i + 1) % borders[0].size()] - borders[0][i]).GetLength());
            shortest = std::min(shortest, step);
            longest = std::max(longest, step);
        }
        check(worst < 0.1, "it is where the level is, to " + std::to_string(worst) + " pixels");
        check(shortest > 2.3 && longest < 2.7, "its points are at even distances");
    }
    check(findBorders(ring, 0.0f, 400.0).size() == 1, "a small hole is left out");
    check(findBorders(ring, 11.0f, 0.0).empty(), "nothing is above a high level");

    // All of the picture, and two squares that touch at a corner.
    const std::vector<Border> all = findBorders(Field(30, 20, 1.0f), 0.5f, 10.0, 0.25f);
    check(all.size() == 1 && isNear(areaOf(all[0]), 600.0, 5.0), "a shape ends where the picture does: " + std::to_string(all.empty() ? 0.0 : areaOf(all[0])));
    Field corners(20, 20);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x)
            corners.set(x, y) = (x < 10) == (y < 10) ? 1.0f : 0.0f;
    check(findBorders(corners, 0.4f, 10.0).size() == 1, "two squares are one shape at a low level");
    check(findBorders(corners, 0.6f, 10.0).size() == 2, "and two at a high one");

    // Those of smoke.
    const ToneMap map = look(ball(), frameOf(200, 200, false));
    const std::vector<Border> round = findBorders(map.alpha, 0.5f, 20.0);
    const double pixels = double(std::count_if(map.alpha.values.begin(), map.alpha.values.end(), [](float a) { return a >= 0.5f; }));
    check(round.size() == 1 && isNear(areaOf(round[0]), pixels, 0.01 * pixels), "a ball of smoke has one border");
}

void testDepthInside()
{
    // Against the distance to every pixel that is not inside.
    Field field(37, 29);
    for (int y = 0; y < field.height; ++y)
        for (int x = 0; x < field.width; ++x)
            field.set(x, y) = float(std::sin(0.4 * x) + std::cos(0.31 * y) + 0.6);
    const Field found = depthInside(field, 0.0f);
    double worst = 0.0;
    for (int y = 0; y < field.height; ++y)
        for (int x = 0; x < field.width; ++x)
        {
            double nearest = 1e30;
            for (int j = -1; j <= field.height; ++j)
                for (int i = -1; i <= field.width; ++i)
                    if (i < 0 || j < 0 || i >= field.width || j >= field.height || field.at(i, j) < 0.0f)
                        nearest = std::min(nearest, std::hypot(i - x, j - y));
            worst = std::max(worst, std::abs(double(found.at(x, y)) - std::max(nearest - 0.5, 0.0)));
        }
    check(worst < 1e-3, "the depth inside a shape is right to " + std::to_string(worst));
}

void testBlur()
{
    Field dot(41, 41);
    dot.set(20, 20) = 1.0f;
    const Field soft = blur(dot, 2.0);
    double sum = 0.0;
    for (const float value : soft.values)
        sum += double(value);
    check(isNear(sum, 1.0, 1e-4), "a blur takes nothing away");
    check(isNear(double(soft.at(20, 20)), 1.0 / (2.0 * M_PI * 4.0), 1e-3), "and is as wide as it says");
    check(difference(blur(dot, 0.0), dot) == 0.0, "none changes nothing");
    check(difference(blur(Field(9, 9, 0.7f), 3.0), Field(9, 9, 0.7f)) < 1e-6, "the sides of the picture stay");
}

}  // namespace

int main(int argc, char** argv)
{
    const std::map<std::string, void (*)()> cases = {
        {"tones", testTones},     {"depth", testDepth},     {"surfaces", testSurfaces}, {"parts", testParts},
        {"nothing", testNothing}, {"borders", testBorders}, {"inside", testDepthInside}, {"blur", testBlur}};
    const auto found = argc > 1 ? cases.find(argv[1]) : cases.end();
    if (found == cases.end())
    {
        std::fprintf(stderr, "usage: volume_test <case>\n");
        return 2;
    }
    found->second();
    return failures == 0 ? 0 : 1;
}
