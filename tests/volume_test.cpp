// Tones of a volume and shapes in them, without Hydra.
#include "core/noise.h"
#include "core/places.h"
#include "core/renderer.h"
#include "core/scene.h"
#include "core/shapes.h"
#include "core/toneMap.h"

#include <pxr/base/arch/fileSystem.h>
#include <pxr/base/gf/frustum.h>
#include <pxr/base/gf/rotation.h>
#include <pxr/base/tf/fileUtils.h>
#include <pxr/base/tf/pathUtils.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace pxr;
using namespace usdcc_npr;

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
    check(Smoke(volume, toWorld, frame, strength).look(frame, scene, nullptr, &map), "a map is made");
    return map;
}

double strengthOf(const Volume& volume, const Frame& frame)
{
    return Smoke(volume, GfMatrix4d(1.0), frame, 0.0).strength();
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

    const double strength = strengthOf(smoke, frame);
    const ToneMap again = look(smoke, frame, strength);
    check(difference(map.alpha, again.alpha) == 0.0 && difference(map.lit, again.lit) == 0.0,
          "the strength it finds gives the same picture");
    check(isNear(strengthOf(smoke, frameOf(50, 40, false)), strength, 1e-9), "a smaller picture has the same strength");
    // The same smoke with twice the numbers is as strong with half the strength.
    Volume dense = smoke;
    for (float& value : dense.density)
        value *= 2.0f;
    check(isNear(strengthOf(dense, frame), 0.5 * strength, 1e-6 * strength), "denser smoke needs less strength");

    // What is hot is so where it is seen.
    smoke.heat.assign(smoke.density.size(), 0.0f);
    for (int z = 0; z < smoke.size[2]; ++z)
        for (int y = 0; y < smoke.size[1]; ++y)
            for (int x = 0; x < smoke.size[0] / 2; ++x)
                smoke.heat[smoke.index(x, y, z)] = 1.0f;
    const ToneMap hot = look(smoke, frame);
    check(hot.heat.at(70, 100) > 0.99f && hot.heat.at(130, 100) < 0.01f, "the left half is hot");
    for (float& value : smoke.heat)
        value *= 900.0f;
    check(difference(look(smoke, frame).heat, hot.heat) < 1e-5, "in any unit");
    ToneMap cooler;
    const Smoke cool(smoke, GfMatrix4d(1.0), frame, 0.0, 1800.0);
    check(cool.hottest() == 1800.0 && cool.look(frame, nullptr, nullptr, &cooler) &&
              isNear(cooler.heat.at(70, 100), 0.5, 0.01),
          "and as hot as one says");

    // Moved and turned by the prim it is of.
    const ToneMap moved = look(ball(), frame, strength, nullptr, GfMatrix4d().SetTranslate(GfVec3d(1.0, 0.0, 0.0)));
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
    check(difference(front.whole, alone.whole) < 1e-3 && difference(middle.whole, alone.whole) < 1e-3 &&
              difference(alone.whole, alone.alpha) == 0.0,
          "the map knows the smoke without the sheet");
    check(difference(front.lit, alone.lit) < 1e-6 && difference(middle.lit, alone.lit) < 2e-2,
          "and its light does not change beside it");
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
    const Volume empty = box(8, 1.0, [](const GfVec3d&) { return 0.0; });
    check(difference(look(empty, frame).alpha, none) == 0.0 && strengthOf(empty, frame) == 0.0, "no smoke in them");
    check(difference(look(ball(), frame, 0.0, nullptr, GfMatrix4d().SetScale(GfVec3d(1, 0, 1))).alpha, none) == 0.0, "made flat");
    check(difference(look(ball(), frame, 0.0, nullptr, GfMatrix4d().SetTranslate(GfVec3d(0, 0, 20))).alpha, none) == 0.0,
          "behind the camera");
    ToneMap map;
    const Volume smoke = ball();
    check(!Smoke(smoke, GfMatrix4d(1.0), frame, 0.0).look(frame, nullptr, [] { return true; }, &map), "it can be stopped");
}

VolumePlacement placed(const GfVec3d& where, VolumeLook::Fill fill = VolumeLook::Fill::kNone, int primId = 7)
{
    VolumePlacement placement;
    placement.instances = {GfMatrix4d().SetTranslate(where)};
    placement.styles = {{}};
    placement.instanceStyles = {0};
    placement.primId = primId;
    placement.look.fill = fill;
    return placement;
}

struct Drawn
{
    Image image;
    RenderStats stats;
    float alpha(int x, int y) const { return image.color[4 * (size_t(y) * size_t(image.width) + size_t(x)) + 3]; }
    GfVec3f color(int x, int y) const
    {
        const float* c = &image.color[4 * (size_t(y) * size_t(image.width) + size_t(x))];
        return GfVec3f(c[0], c[1], c[2]);
    }
    // The most that is drawn close to a place.
    float around(int x, int y, int reach = 3) const
    {
        float most = 0.0f;
        for (int j = std::max(y - reach, 0); j <= std::min(y + reach, image.height - 1); ++j)
            for (int i = std::max(x - reach, 0); i <= std::min(x + reach, image.width - 1); ++i)
                most = std::max(most, alpha(i, j));
        return most;
    }
};

Drawn draw(Scene* scene, const Frame& frame)
{
    Drawn drawn;
    scene->applyEdits();
    check(render(*scene, frame, [] { return false; }, &drawn.image, &drawn.stats), "a picture is made");
    return drawn;
}

void testShapes()
{
    // Pixels of 1 for 1 of the settings.
    Frame frame = frameOf(400, 400, false);
    frame.settings.styles.referenceHeight = 0.0f;
    const auto smoke = std::make_shared<const Volume>(ball());
    const ToneMap map = look(*smoke, frame);
    const int row = 400 * 200;
    for (const Medium medium : {Medium::kInk, Medium::kOil, Medium::kWatercolor})
    {
        Scene scene;
        StyleEdits paint;
        paint.medium = medium;
        paint.load = 1.6f;
        scene.setStyle(SdfPath("/Paint"), paint);
        VolumePlacement placement = placed(GfVec3d(0.0), VolumeLook::Fill::kShapes);
        placement.look.style = SdfPath("/Paint");
        placement.look.colors = {GfVec3f(0.1f, 0, 0), GfVec3f(0, 0.4f, 0), GfVec3f(0.8f, 0.8f, 0.9f)};
        scene.setVolume(SdfPath("/Smoke"), smoke, placement);
        const Drawn drawn = draw(&scene, frame);
        const std::string name = medium == Medium::kInk ? "ink" : medium == Medium::kOil ? "oil" : "watercolor";
        // A wash is thin.
        const float least = medium == Medium::kInk ? 0.99f : medium == Medium::kOil ? 0.5f : 0.02f;
        size_t open = 0, inside = 0, spilled = 0;
        for (int y = 0; y < 400; ++y)
            for (int x = 0; x < 400; ++x)
            {
                const float is = map.alpha.at(x, y);
                inside += is > 0.7f;
                open += is > 0.7f && drawn.alpha(x, y) < least;
                spilled += is < 0.2f && map.alpha.at(x - 1, y) < 0.2f && map.alpha.at(x + 1, y) < 0.2f &&
                           map.alpha.at(x, y - 1) < 0.2f && map.alpha.at(x, y + 1) < 0.2f && drawn.alpha(x, y) > 0.1f &&
                           medium == Medium::kInk;
            }
        check(inside > 10000 && open == 0,
              name + ": of " + std::to_string(inside) + " pixels of smoke " + std::to_string(open) + " are open");
        check(spilled == 0, "and " + std::to_string(spilled) + " beside it are not");
        check(drawn.stats.volumes.volumes == 1 && drawn.stats.volumes.areas > 3, "it is painted in strokes");
        if (medium != Medium::kInk)
            continue;
        check(GfIsClose(drawn.color(150, 250), GfVec3f(0.8f, 0.8f, 0.9f), 1e-5), "its light side has the light tone");
        check(GfIsClose(drawn.color(250, 150), GfVec3f(0.1f, 0, 0), 1e-5), "and its shadow the dark one");
        check(drawn.image.primId[size_t(row + 200)] == 7 && drawn.image.primId[size_t(row + 5)] == -1, "it has its id");
        check(isNear(drawn.image.depth[size_t(row + 200)], map.depth.at(200, 200), 2e-3), "and its depth");
    }

    // However thin the brush, an area takes a number of strokes that goes by its size, and is full. The first of these
    // still comes to an end if thin brushes do not get on, so that says so before one runs out of memory.
    for (const float width : {2.1f, 3.0f, 2.0f, 1.5f, 0.1f})
    {
        Scene scene;
        StyleEdits paint;
        paint.width = width;
        scene.setStyle(SdfPath("/Paint"), paint);
        VolumePlacement placement = placed(GfVec3d(0.0), VolumeLook::Fill::kShapes);
        placement.look.style = SdfPath("/Paint");
        scene.setVolume(SdfPath("/Smoke"), smoke, placement);
        const Drawn drawn = draw(&scene, frame);
        size_t open = 0;
        for (int y = 0; y < 400; ++y)
            for (int x = 0; x < 400; ++x)
                open += map.alpha.at(x, y) > 0.7f && drawn.alpha(x, y) < 0.99f;
        const size_t areas = drawn.stats.volumes.areas;
        check(open == 0 && areas > 3 && areas < 600, "a brush of " + std::to_string(width) + " fills it with " +
                                                         std::to_string(areas) + " strokes, " + std::to_string(open) +
                                                         " pixels are open");
        if (areas >= 600)
            return;
    }

    // A puff that is too small for a border gets no paint either.
    for (const double radius : {0.04, 0.12})
    {
        const auto two = std::make_shared<const Volume>(box(96, 1.5, [&](const GfVec3d& p) {
            const double nearest = std::min(p.GetLength() - 0.7, (p - GfVec3d(1.1, 0, 0)).GetLength() - radius);
            return std::clamp(0.5 - nearest / 0.05, 0.0, 1.0);
        }));
        VolumePlacement placement = placed(GfVec3d(0.0), VolumeLook::Fill::kShapes);
        placement.look.strength = 100.0;
        Scene scene;
        scene.setVolume(SdfPath("/Smoke"), two, placement);
        const Drawn drawn = draw(&scene, frame);
        check(drawn.around(200, 200) > 0.9f && (drawn.around(311, 200, 12) > 0.9f) == (radius > 0.1),
              radius > 0.1 ? "a small puff is painted" : "a speck is not");
    }

    // Smoke that goes on beyond the picture has no border there.
    Scene scene;
    scene.setVolume(SdfPath("/Smoke"), smoke, placed(GfVec3d(0, 0, 7)));
    const Drawn close = draw(&scene, frame);
    check(close.stats.volumes.volumes == 1 && close.around(0, 200) == 0.0f && close.around(200, 399) == 0.0f,
          "no line is along the picture's sides");

    // Settings that make lines wider for a larger picture do so with the brush, too.
    const auto areasAt = [&](int size) {
        Scene scaled;
        scaled.setVolume(SdfPath("/Smoke"), smoke, placed(GfVec3d(0.0), VolumeLook::Fill::kShapes));
        Frame larger = frameOf(size, size, false);
        larger.fullHeight = size;
        larger.settings.styles.referenceHeight = 400.0f;
        return draw(&scaled, larger).stats.volumes.areas;
    };
    const size_t low = areasAt(400), high = areasAt(800);
    check(high <= low + 2 && low <= high + 2,
          "a larger picture has as many strokes: " + std::to_string(low) + " and " + std::to_string(high));
}

void testHeat()
{
    // A block that gives off the same light everywhere, 2 deep. How much of it comes out is known.
    Frame frame = frameOf(400, 400, true);
    frame.settings.styles.referenceHeight = 0.0f;
    for (const float dims : {0.0f, 0.5f, 3.0f})
    {
        Volume glowing = block();
        glowing.heat.assign(glowing.density.size(), 0.8f);
        glowing.glows = true;
        glowing.dims = dims;
        // Whatever the strength of the paint is.
        for (const double strength : {0.5, 50.0})
        {
            const double light = dims > 0.0f ? 0.8 * (1.0 - std::exp(-2.0 * dims)) / dims : 1.6;
            const float heat = look(glowing, frame, strength).heat.at(200, 200);
            check(isNear(heat, light / (1.0 + light), 0.03),
                  "light through smoke of " + std::to_string(dims) + ": " + std::to_string(heat));
        }
        check(Smoke(glowing, GfMatrix4d(1.0), frame, 1.0).hottest() == 0.0, "it needs no hottest place");
    }

    // Three colors for what is hot, which gets hotter from the left to the right.
    auto burning = std::make_shared<Volume>(ball());
    burning->heat.resize(burning->density.size());
    for (int z = 0; z < burning->size[2]; ++z)
        for (int y = 0; y < burning->size[1]; ++y)
            for (int x = 0; x < burning->size[0]; ++x)
                burning->heat[burning->index(x, y, z)] = float(x) / float(burning->size[0] - 1);
    const GfVec3f gray(0.2f), red(1, 0, 0), green(0, 1, 0), blue(0, 0, 1);
    const auto scene = [&](VolumeLook::Fill fill, Medium medium) {
        auto made = std::make_unique<Scene>();
        StyleEdits paint;
        paint.medium = medium;
        made->setStyle(SdfPath("/Paint"), paint);
        VolumePlacement placement = placed(GfVec3d(0.0), fill);
        placement.look.style = SdfPath("/Paint");
        placement.look.strength = 20.0;
        placement.look.colors = {gray};
        placement.look.cuts.clear();
        placement.look.heatColors = {red, green, blue};
        placement.look.heatCuts = {0.35f, 0.5f, 0.65f};
        made->setVolume(SdfPath("/Smoke"), burning, placement);
        return made;
    };
    // The box is 300 pixels wide in the middle of the picture, and the heat goes by that.
    const auto shapes = scene(VolumeLook::Fill::kShapes, Medium::kInk);
    const Drawn flat = draw(shapes.get(), frame);
    const auto columnOf = [](double heat) { return int(std::lround(50.0 + 300.0 * heat)); };
    check(GfIsClose(flat.color(columnOf(0.28), 200), gray, 1e-4) && GfIsClose(flat.color(columnOf(0.42), 200), red, 1e-4) &&
              GfIsClose(flat.color(columnOf(0.57), 200), green, 1e-4) &&
              GfIsClose(flat.color(columnOf(0.75), 200), blue, 1e-4),
          "each heat has its color");
    size_t open = 0;
    for (int x = columnOf(0.25); x < columnOf(0.8); ++x)
        open += flat.alpha(x, 200) < 0.99f;
    check(open == 0, "and nothing is open between them");

    // Watercolor has washes of them, which are not under the ones of the smoke.
    const auto wet = scene(VolumeLook::Fill::kShapes, Medium::kWatercolor);
    const Drawn wash = draw(wet.get(), frame);
    const GfVec3f hottest = wash.color(columnOf(0.75), 200);
    check(wash.alpha(columnOf(0.75), 200) > 0.02f && hottest[2] >= hottest[0] && hottest[2] >= hottest[1],
          "so it has in watercolor");

    // Strokes have what is between two of them, too.
    const auto strokes = scene(VolumeLook::Fill::kStrokes, Medium::kInk);
    frame.time = 1.0;
    const Drawn painted = draw(strokes.get(), frame);
    size_t between = 0;
    for (int y = 120; y < 280; ++y)
        for (int x = columnOf(0.45); x < columnOf(0.6); ++x)
        {
            const GfVec3f color = painted.color(x, y);
            between += color[0] > 0.15f && color[1] > 0.15f && color[2] < 0.05f;
        }
    check(between > 200, "strokes have " + std::to_string(between) + " pixels between two of the colors");
}

void testHides()
{
    Frame frame = frameOf(400, 400, true);
    frame.settings.styles.referenceHeight = 0.0f;
    const auto smoke = std::make_shared<const Volume>(ball());
    // The sheet's left side is a line in the middle of the picture. The ball's border is 100 pixels from there.
    for (const Visibility method : {Visibility::kRounding, Visibility::kClip})
    {
        frame.settings.visibility = method;
        Scene scene;
        addSheet(&scene, 0.0, -3.0);
        scene.setVolume(SdfPath("/Smoke"), smoke, placed(GfVec3d(0.0)));
        const Drawn behind = draw(&scene, frame);
        check(behind.around(200, 200) == 0.0f && behind.around(200, 280) == 0.0f, "smoke hides a line behind it");
        check(behind.around(200, 340) > 0.7f && behind.around(200, 60) > 0.7f, "but not beside it");
        check(behind.around(100, 200, 6) > 0.7f && behind.around(300, 200, 6) > 0.7f, "it has an outline");

        addSheet(&scene, 0.0, 3.0);
        const Drawn before = draw(&scene, frame);
        check(before.around(200, 200) > 0.7f, "a line in front of it is there");
        check(before.around(100, 200, 6) > 0.7f && before.around(300, 200, 10) == 0.0f, "the sheet hides its outline");
        check(before.around(206, 250, 2) == 0.0f, "and where that cuts it off it has none");

        frame.settings.hideOccluded = false;
        addSheet(&scene, 0.0, -3.0);
        check(draw(&scene, frame).around(200, 200) > 0.7f, "nothing hides anything if the settings say so");
        frame.settings.hideOccluded = true;

        // With a style for hidden lines what is behind the smoke is one.
        frame.settings.styles.hidden.show = true;
        const Drawn hidden = draw(&scene, frame);
        check(hidden.around(200, 200, 12) > 0.2f, "a hidden line is drawn as one");
        frame.settings.styles.hidden.show.reset();

        scene.removeVolume(SdfPath("/Smoke"));
        const Drawn without = draw(&scene, frame);
        check(without.around(200, 200) > 0.7f && without.around(100, 200, 6) == 0.0f, "without it all is as it was");
    }

    // One before the other: the near one's paint lies over the far one's, whatever their paths are.
    for (const double z : {-3.0, 3.0})
    {
        Scene scene;
        VolumePlacement first = placed(GfVec3d(-0.5, 0, 0), VolumeLook::Fill::kShapes, 1);
        VolumePlacement second = placed(GfVec3d(0.5, 0, z), VolumeLook::Fill::kShapes, 2);
        first.look.colors = {GfVec3f(1, 0, 0)};
        second.look.colors = {GfVec3f(0, 1, 0)};
        first.look.cuts = second.look.cuts = {};
        scene.setVolume(SdfPath("/A"), smoke, first);
        scene.setVolume(SdfPath("/B"), smoke, second);
        const Drawn two = draw(&scene, frame);
        check(two.color(200, 200) == (z > 0.0 ? GfVec3f(0, 1, 0) : GfVec3f(1, 0, 0)), "the near one is over the far one");
        check(two.image.primId[400 * 200 + 200] == (z > 0.0 ? 2 : 1), "and what there is to pick");
        // The far one's outline would be here.
        check(two.color(z > 0.0 ? 250 : 150, 200) == two.color(200, 200), "it hides the other's outline");
    }

    // Tags as those of meshes.
    Scene scene;
    VolumePlacement guide = placed(GfVec3d(0.0));
    guide.renderTag = TfToken("guide");
    scene.setVolume(SdfPath("/Smoke"), smoke, guide);
    frame.renderTags = {TfToken("geometry")};
    check(draw(&scene, frame).stats.volumes.volumes == 0, "one with another tag is not there");
    frame.renderTags.push_back(TfToken("guide"));
    check(draw(&scene, frame).stats.volumes.volumes == 1, "but is if that is shown");
}

// A ball of smoke that rises and grows. If it is rough every frame has other lumps and holes.
Volume puffAt(int frame, double rough)
{
    const double t = 0.01 * frame;
    return box(48, 1.6, [&](const GfVec3d& p) {
        const GfVec3d q = p - GfVec3d(0, t, 0);
        const double lumps = 0.25 * kNoiseScale * noise(q * 2.0, 5u) +
                             0.12 * rough * kNoiseScale * noise(p * 6.0, 100u + uint32_t(frame));
        const double thin = std::max(0.0, 1.0 + rough * kNoiseScale * noise(p * 9.0, 200u + uint32_t(frame)));
        return thin * std::clamp((1.0 + 0.3 * t + lumps - q.GetLength()) / 0.2 + 0.5, 0.0, 1.0);
    });
}

// Of the pixels that show smoke, the part with a tone that is there for one frame only, in percent.
double flickerOf(double rough, bool isOverTime)
{
    constexpr int kFrames = 8;
    Frame frame = frameOf(200, 200, false);
    frame.settings.styles.referenceHeight = 0.0f;
    std::vector<std::shared_ptr<const Volume>> puffs;
    for (int i = 0; i < kFrames + 2; ++i)
        puffs.push_back(std::make_shared<const Volume>(puffAt(i, rough)));
    const double strength = strengthOf(*puffs[kFrames / 2], frame);
    std::vector<std::vector<int>> tones;
    for (int i = 1; i <= kFrames; ++i)
    {
        Scene scene;
        VolumePlacement placement = placed(GfVec3d(0.0), VolumeLook::Fill::kShapes);
        placement.look.colors = {GfVec3f(0.2f), GfVec3f(0.6f), GfVec3f(1.0f)};
        placement.look.strength = strength;
        if (isOverTime)
        {
            placement.before = puffs[size_t(i - 1)];
            placement.after = puffs[size_t(i + 1)];
        }
        scene.setStyle(SdfPath("/None"), [] { StyleEdits none; none.show = false; return none; }());
        placement.styles[0].all = SdfPath("/None");
        scene.setVolume(SdfPath("/Smoke"), puffs[size_t(i)], placement);
        scene.applyEdits();
        Image image;
        RenderStats stats;
        if (!render(scene, frame, [] { return false; }, &image, &stats))
            return HUGE_VAL;
        std::vector<int>& tone = tones.emplace_back();
        for (size_t p = 0; p < image.color.size(); p += 4)
            tone.push_back(image.color[p + 3] < 0.5f ? 0 : image.color[p] < 0.4f ? 1 : image.color[p] < 0.8f ? 2 : 3);
    }
    size_t smoke = 0, once = 0;
    for (size_t i = 1; i + 1 < tones.size(); ++i)
        for (size_t p = 0; p < tones[i].size(); ++p)
        {
            smoke += tones[i][p] != 0;
            once += tones[i][p] != tones[i - 1][p] && tones[i - 1][p] == tones[i + 1][p];
        }
    return smoke > 0 ? 100.0 * double(once) / double(smoke) : HUGE_VAL;
}

void testFrames()
{
    const double still = flickerOf(0.0, false), rough = flickerOf(0.5, false), held = flickerOf(0.5, true);
    check(still < 0.5, "smooth smoke holds by itself: " + std::to_string(still) + " % flicker");
    check(rough > 2.0, "rough smoke does not: " + std::to_string(rough) + " %");
    check(held < 0.3 * rough, "but does over three frames: " + std::to_string(held) + " %");

    // Smoke that is the same in all three is drawn as by itself.
    Frame frame = frameOf(200, 200, true);
    frame.settings.styles.referenceHeight = 0.0f;
    const auto smoke = std::make_shared<const Volume>(ball());
    using Shared = std::shared_ptr<const Volume>;
    const auto drawnWith = [&](const Shared& before, const Shared& after) {
        Scene scene;
        addSheet(&scene, 0.0, -3.0);
        VolumePlacement placement = placed(GfVec3d(0.0), VolumeLook::Fill::kShapes);
        placement.before = before;
        placement.after = after;
        scene.setVolume(SdfPath("/Smoke"), smoke, placement);
        return draw(&scene, frame);
    };
    const Drawn alone = drawnWith(nullptr, nullptr);
    const Drawn same = drawnWith(std::make_shared<const Volume>(ball()), std::make_shared<const Volume>(ball()));
    float most = 0.0f, deepest = 0.0f;
    for (size_t i = 0; i < alone.image.color.size(); ++i)
        most = std::max(most, std::abs(alone.image.color[i] - same.image.color[i]));
    for (size_t i = 0; i < alone.image.depth.size(); ++i)
        deepest = std::max(deepest, std::abs(alone.image.depth[i] - same.image.depth[i]));
    check(most < 0.02f && deepest < 1e-3f,
          "three equal frames are one: " + std::to_string(most) + ", in depth " + std::to_string(deepest));

    // Paint covers small shapes to where they are deepest. A pixel would be left there that is unlike all around it.
    size_t pinholes = 0;
    Frame large = frameOf(800, 800, false);
    large.settings.styles.referenceHeight = 0.0f;
    for (int i = 0; i < 4; ++i)
    {
        Scene scene;
        VolumePlacement placement = placed(GfVec3d(0.0), VolumeLook::Fill::kShapes);
        placement.look.smooth = 1.5f;
        scene.setVolume(SdfPath("/Smoke"), std::make_shared<const Volume>(puffAt(i, 1.0)), placement);
        const Drawn drawn = draw(&scene, large);
        for (int y = 1; y + 1 < 800; ++y)
            for (int x = 1; x + 1 < 800; ++x)
            {
                const GfVec3f beside = drawn.color(x - 1, y);
                bool isAlone = drawn.alpha(x, y) > 0.0f && !GfIsClose(drawn.color(x, y), beside, 1e-3);
                for (int j = -1; j <= 1 && isAlone; ++j)
                    for (int k = -1; k <= 1 && isAlone; ++k)
                        isAlone = (j == 0 && k == 0) || GfIsClose(drawn.color(x + k, y + j), beside, 1e-3);
                pinholes += isAlone;
            }
    }
    check(pinholes == 0, "paint has " + std::to_string(pinholes) + " pinholes");

    // What is there, or missing, in one frame only is not seen.
    const auto nothing = std::make_shared<const Volume>(box(8, 1.5, [](const GfVec3d&) { return 0.0; }));
    const auto drawnAs = [&](const Shared& now, const Shared& beside) {
        Scene scene;
        VolumePlacement placement = placed(GfVec3d(0.0), VolumeLook::Fill::kShapes);
        placement.look.strength = 5.0;
        placement.before = placement.after = beside;
        scene.setVolume(SdfPath("/Smoke"), now, placement);
        return draw(&scene, frame).alpha(100, 100);
    };
    check(drawnAs(smoke, nothing) == 0.0f, "a puff in one frame is not there");
    check(drawnAs(nothing, smoke) > 0.99f, "nor is a hole");
}

// A ball that stands still while its smoke goes to the right, so far in a second.
std::shared_ptr<const Volume> streamingBall(float way)
{
    const auto volume = std::make_shared<Volume>(ball());
    volume->flow.size[0] = volume->flow.size[1] = volume->flow.size[2] = 2;
    volume->flow.step = 47.0;
    volume->flow.ways.assign(8, GfVec3f(way, 0.0f, 0.0f));
    return volume;
}

float differenceOf(const Drawn& a, const Drawn& b)
{
    float most = 0.0f;
    for (size_t i = 0; i < a.image.color.size(); ++i)
        most = std::max(most, std::abs(a.image.color[i] - b.image.color[i]));
    return most;
}

void testStrokes()
{
    Frame frame = frameOf(400, 400, true);
    frame.settings.styles.referenceHeight = 0.0f;
    const auto smoke = streamingBall(2.4f);  // ten pixels a frame
    const auto add = [&](Scene* scene) {
        VolumePlacement placement = placed(GfVec3d(0.0), VolumeLook::Fill::kStrokes);
        placement.look.strength = 5.0;
        scene->setVolume(SdfPath("/Smoke"), smoke, placement);
    };
    const auto at = [&](Scene* scene, double time) {
        frame.time = time;
        return draw(scene, frame);
    };
    Scene scene;
    add(&scene);
    const Drawn first = at(&scene, 1.0);
    size_t open = 0;
    for (int y = 0; y < 400; ++y)
        for (int x = 0; x < 400; ++x)
            open += std::hypot(x - 200, y - 200) < 90.0 && first.alpha(x, y) < 0.99f;
    check(first.stats.volumes.carried > 100 && open == 0,
          std::to_string(first.stats.volumes.carried) + " strokes leave " + std::to_string(open) + " pixels open");
    check(first.stats.volumes.anew == 1 && first.stats.volumes.fresh == first.stats.volumes.carried,
          "the first frame begins anew");
    check(differenceOf(first, at(&scene, 1.0)) == 0.0f, "a frame drawn again is the same");
    const Drawn second = at(&scene, 2.0), third = at(&scene, 3.0), fourth = at(&scene, 4.0);
    check(second.stats.volumes.anew == 0 && second.stats.volumes.fresh * 4 < second.stats.volumes.carried,
          "the next one has most of its strokes: " + std::to_string(second.stats.volumes.fresh) + " are new");
    check(differenceOf(first, second) > 0.1f, "and they have moved");
    // Back, and forth again.
    check(differenceOf(at(&scene, 2.0), second) == 0.0f && differenceOf(at(&scene, 4.0), fourth) == 0.0f &&
              differenceOf(at(&scene, 3.0), third) == 0.0f,
          "frames are the same in any order once they were drawn");
    check(differenceOf(at(&scene, 1.0), first) == 0.0f, "the first one too");
    check(at(&scene, 0.5).stats.volumes.anew == 1, "but not one before them that nobody has drawn");
    Scene other;
    add(&other);
    check(differenceOf(at(&other, 3.0), third) > 0.1f && at(&other, 5.0).stats.volumes.anew == 0,
          "one that begins later has others, and goes on over a gap");
    frame.time.reset();
    check(draw(&other, frame).stats.volumes.anew == 1, "without a time all begin anew");

    // The strokes of a stream go with it.
    Scene calm;
    calm.setVolume(SdfPath("/Smoke"), std::make_shared<const Volume>(ball()),
                   placed(GfVec3d(0.0), VolumeLook::Fill::kStrokes));
    const VolumeStats one = at(&calm, 1.0).stats.volumes, two = at(&calm, 2.0).stats.volumes;
    check(two.carried - two.fresh == one.carried && two.fresh * 10 < two.carried,
          "without a flow all of them stay: " + std::to_string(one.carried) + ", and " + std::to_string(two.fresh) +
              " come");

    // Something hot changes the light by it, and not on the other side.
    auto burning = std::make_shared<Volume>(ball());
    burning->heat.assign(burning->density.size(), 0.0f);
    for (int z = 0; z < burning->size[2]; ++z)
        for (int y = 0; y < burning->size[1]; ++y)
            for (int x = burning->size[0] * 3 / 4; x < burning->size[0]; ++x)
                burning->heat[burning->index(x, y, z)] = 1.0f;
    Scene cold, hot;
    for (Scene* const one : {&cold, &hot})
    {
        VolumePlacement placement = placed(GfVec3d(0.0), VolumeLook::Fill::kStrokes);
        placement.look.strength = 5.0;
        one->setVolume(SdfPath("/Smoke"), one == &hot ? burning : std::make_shared<Volume>(ball()), placement);
    }
    const Drawn plain = at(&cold, 1.0), lit = at(&hot, 1.0);
    float left = 0.0f, side = 0.0f;
    for (int y = 0; y < 400; ++y)
        for (int x = 0; x < 400; ++x)
        {
            float& most = x < 180 ? left : side;
            most = std::max(most, (plain.color(x, y) - lit.color(x, y)).GetLength());
        }
    check(left < 1e-3f && side > 0.1f, "what is hot changes the paint by it only: " + std::to_string(left));

    // A shot begins with as many strokes as it goes on with.
    Scene seen;
    seen.setVolume(SdfPath("/Smoke"), std::make_shared<const Volume>(ball()),
                   placed(GfVec3d(0.0), VolumeLook::Fill::kStrokes));
    Frame around = frame;
    size_t began = 0, most = 0;
    for (int i = 0; i < 12; ++i)
    {
        around.time = double(i + 1);
        around.view = GfMatrix4d().SetRotate(GfRotation(GfVec3d(0, 1, 0), 5.0 * i)) * frame.view;
        const size_t count = draw(&seen, around).stats.volumes.carried;
        began = i == 0 ? count : began;
        most = std::max(most, count);
    }
    check(double(most) < 1.25 * double(began),
          "a camera that goes around begins with " + std::to_string(began) + " strokes, and has " +
              std::to_string(most) + " at most");

    // A part of a picture has the strokes of the whole. In ink, as paint feels the canvas, which begins with the image.
    Scene whole, part;
    StyleEdits ink;
    ink.medium = Medium::kInk;
    for (Scene* const one : {&whole, &part})
    {
        one->setStyle(SdfPath("/Ink"), ink);
        VolumePlacement inked = placed(GfVec3d(0.0), VolumeLook::Fill::kStrokes);
        inked.look.strength = 5.0;
        inked.look.style = SdfPath("/Ink");
        one->setVolume(SdfPath("/Smoke"), smoke, inked);
    }
    const Drawn large = at(&whole, 1.0);
    Frame right = frame;
    right.width = 150;
    right.window = GfRect2i(GfVec2i(-200, 0), 400, 400);
    const Drawn tile = draw(&part, right);
    float seam = 0.0f;
    for (int y = 0; y < 400; ++y)
        for (int x = 0; x < 150; ++x)
            seam = std::max(seam, std::abs(tile.alpha(x, y) - large.alpha(x + 200, y)) +
                                      (tile.color(x, y) - large.color(x + 200, y)).GetLength());
    check(seam < 0.02f, "a part is the same by itself: " + std::to_string(seam));

    // A surface in front of the left half has none on it.
    Scene halved;
    add(&halved);
    addSheet(&halved, 0.0, 2.0);
    const Drawn cut = at(&halved, 1.0);
    float over = 0.0f;
    for (int y = 0; y < 400; ++y)
        for (int x = 204; x < 380; ++x)
            over = std::max(over, cut.alpha(x, y));
    check(over == 0.0f && cut.alpha(150, 200) > 0.99f, "strokes end before a surface: " + std::to_string(over));

    // Washes get darker where they lie over each other.
    Scene wet;
    StyleEdits water;
    water.medium = Medium::kWatercolor;
    wet.setStyle(SdfPath("/Wash"), water);
    VolumePlacement washed = placed(GfVec3d(0.0), VolumeLook::Fill::kStrokes);
    washed.look.style = SdfPath("/Wash");
    wet.setVolume(SdfPath("/Smoke"), smoke, washed);
    const Drawn wash = at(&wet, 1.0);
    check(wash.stats.volumes.carried == 0 && wash.stats.volumes.areas > 0, "watercolor has areas in their place");
}

void testPlaces()
{
    const PlaceBook::Key smoke(SdfPath("/A/Smoke"), 0), second(SdfPath("/A/Smoke"), 1);
    const std::string folder = ArchMakeTmpSubdir(ArchGetTmpDir(), "usdcc_npr_places");
    const std::string file = folder + "/new/smoke.places";
    const auto placesOf = [](uint32_t first) {
        return StrokePlaces{{GfVec3f(float(first), 0, 0), GfVec2f(0, 1), first, 1},
                            {GfVec3f(0, 1, 0), GfVec2f(1, 0), first + 1, 0}};
    };
    const std::vector<GfVec3f> steps(2, GfVec3f(0.5f, 0, 0));
    std::string problem;
    PlaceBook book;
    const auto draw = [&](PlaceBook* in, const PlaceBook::Key& key, double time, bool writes = true) {
        PlaceBook::Opened began = in->open(key, time, 24.0, file);
        const PlaceBook::Opened copy = began;
        StrokePlaces places = began.places.empty() ? placesOf(key.second ? 10 : 1) : began.places;
        check(in->close(key, time, file, writes, std::move(began), std::move(places), std::vector<GfVec3f>(steps),
                        &problem),
              "frame " + std::to_string(time) + " is kept " + problem);
        return copy;
    };
    check(draw(&book, smoke, 1.0).start == PlaceBook::Start::kAnew && !TfPathExists(file),
          "one that begins anew is not written");
    draw(&book, second, 1.0);
    const PlaceBook::Opened two = draw(&book, smoke, 2.0), three = draw(&book, smoke, 3.0);
    check(two.start == PlaceBook::Start::kFollows && isNear(two.places[0].at[0], 1.5, 1e-6) &&
              isNear(three.places[0].at[0], 2.0, 1e-6),
          "places go on by their steps");
    const PlaceBook::Opened otherTwo = draw(&book, second, 2.0);
    check(otherTwo.places[0].id == 10, "each instance has its own");

    const auto sizeOf = [&] { return ArchGetFileLength(file.c_str()); };
    const int64_t size = sizeOf();
    PlaceBook later;
    const PlaceBook::Opened read = later.open(smoke, 3.0, 24.0, file);
    check(read.start == PlaceBook::Start::kStored && read.places == three.places, "another run finds them in the file");
    check(later.open(second, 2.0, 24.0, file).places == otherTwo.places, "those of an instance too");
    check(later.open(smoke, 4.0, 24.0, file).start == PlaceBook::Start::kAnew, "but not what was not drawn");
    draw(&later, smoke, 3.0);
    draw(&later, smoke, 2.0);
    check(sizeOf() == size, "what is there already is not written again");
    draw(&later, smoke, 3.0, false);
    draw(&later, smoke, 4.0, false);
    check(sizeOf() == size, "nor is anything by someone who only looks");

    // A record that someone is still writing, and something that is none.
    std::string text(size_t(size), '\0');
    FILE* const in = ArchOpenFile(file.c_str(), "rb");
    check(in && std::fread(text.data(), 1, text.size(), in) == text.size(), "the file can be read");
    std::fclose(in);
    const auto write = [&](const std::string& all) {
        FILE* const out = ArchOpenFile(file.c_str(), "wb");
        std::fwrite(all.data(), 1, all.size(), out);
        std::fclose(out);
    };
    const size_t record = text.find("nprPlac1", 1);
    const std::string odd = text.substr(0, record) + "nprPlac1 what is this" + text.substr(record);
    write(odd.substr(0, odd.size() - 5));
    PlaceBook broken;
    check(broken.open(smoke, 2.0, 24.0, file).places == two.places &&
              broken.open(smoke, 3.0, 24.0, file).places == three.places &&
              broken.open(second, 2.0, 24.0, file).start == PlaceBook::Start::kAnew,
          "a broken file has what is whole in it");
    write(odd);
    check(broken.open(second, 2.0, 24.0, file).places == otherTwo.places, "and is read on when it grows");

    const PlaceBook::Opened began{PlaceBook::Start::kFollows, placesOf(1)};
    check(!book.close(smoke, 9.0, folder, true, PlaceBook::Opened(began), {}, {}, &problem) && !problem.empty(),
          "a folder is no file: " + problem);
    TfRmTree(folder);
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

    // A large square with a small hole, and a small one beside it.
    Field specks(60, 40, -1.0f);
    for (int y = 5; y < 35; ++y)
        for (int x = 5; x < 35; ++x)
            specks.set(x, y) = x >= 15 && x < 20 && y >= 15 && y < 20 ? -1.0f : 1.0f;
    for (int y = 10; y < 15; ++y)
        for (int x = 45; x < 50; ++x)
            specks.set(x, y) = 1.0f;
    check(findBorders(specks, 0.0f, 0.0).size() == 3, "there are a shape, a hole and a speck");
    const Field clean = withoutSpecks(specks, 26.0);
    check(findBorders(clean, 0.0f, 0.0).size() == 1 && clean.at(17, 17) > 0.0f && clean.at(47, 12) <= 0.0f,
          "small ones are gone");
    check(difference(withoutSpecks(specks, 25.0), specks) == 0.0, "and others as they were");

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

// What is taken in parts, and left out where there is nothing, is the same as each pixel by itself.
void testWhole()
{
    const int width = 90, height = 70;
    for (const uint32_t seed : {1u, 2u, 3u})
    {
        // Rough on one side, up to the picture's, and with nothing on the other.
        Field field(width, height);
        for (int y = 0; y < height; ++y)
            for (int x = int(seed) * 14; x < width; ++x)
                if (const double value = unitOf(uint32_t(x), uint32_t(y), seed); value > 0.45)
                    field.set(x, y) = float(value);
        const std::string name = "field " + std::to_string(seed) + ": ";

        const double sigma = 2.3;
        const Field soft = blur(field, sigma);
        double most = 0.0;
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                double sum = 0.0, weights = 0.0;
                for (int j = -7; j <= 7; ++j)
                    for (int i = -7; i <= 7; ++i)
                    {
                        const double weight = std::exp(-0.5 * (i * i + j * j) / (sigma * sigma));
                        sum += weight * double(field.at(x + i, y + j));
                        weights += weight;
                    }
                most = std::max(most, std::abs(sum / weights - double(soft.at(x, y))));
            }
        check(most < 1e-5, name + "blurred, off by " + std::to_string(most));

        Field shape = field;
        for (float& value : shape.values)
            value -= 0.5f;
        // From pixel to pixel, as far as the sign is the same.
        const auto partsOf = [&](const Field& of, bool isShape) {
            std::vector<std::vector<size_t>> parts;
            std::vector<char> seen(of.values.size(), 0);
            for (size_t start = 0; start < seen.size(); ++start)
            {
                if (seen[start] || (of.values[start] >= 0.0f) != isShape)
                    continue;
                seen[start] = 1;
                std::vector<size_t> part = {start};
                for (size_t k = 0; k < part.size(); ++k)
                    for (const GfVec2i& way : {GfVec2i(1, 0), GfVec2i(-1, 0), GfVec2i(0, 1), GfVec2i(0, -1)})
                    {
                        const int x = int(part[k]) % width + way[0], y = int(part[k]) / width + way[1];
                        const size_t next = size_t(y * width + x);
                        if (x < 0 || y < 0 || x >= width || y >= height || seen[next] ||
                            (of.values[next] >= 0.0f) != isShape)
                            continue;
                        seen[next] = 1;
                        part.push_back(next);
                    }
                parts.push_back(part);
            }
            return parts;
        };
        Field wanted = shape;
        size_t specks = 0;
        for (const bool isShape : {true, false})
            for (const std::vector<size_t>& part : partsOf(wanted, isShape))
                if (part.size() < 9)
                {
                    ++specks;
                    for (const size_t p : part)
                        wanted.values[p] = isShape ? std::min(-wanted.values[p], -1e-6f) : -wanted.values[p];
                }
        check(specks > 20 && withoutSpecks(shape, 9.0).values == wanted.values,
              name + "without " + std::to_string(specks) + " specks and holes");
    }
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

using Set = std::function<void(VolumeLook*)>;
using Look = VolumeLook;

// Every way to draw smoke that has a pattern of its own.
std::vector<std::pair<std::string, Set>> patterns()
{
    const auto marks = [](Look::Marks kind, Look::Pattern pattern) {
        return [=](Look* look) { look->marks = kind, look->pattern = pattern; };
    };
    const auto edge = [](Look::Edge kind) {
        return [=](Look* look) { look->fill = Look::Fill::kShapes, look->edge = kind, look->edgeAmount = 0.8f; };
    };
    return {{"contours", marks(Look::Marks::kContours, Look::Pattern::kPlain)},
            {"engraving", marks(Look::Marks::kEngraving, Look::Pattern::kPlain)},
            {"crossed engraving", marks(Look::Marks::kEngraving, Look::Pattern::kCrossed)},
            {"a spiral", marks(Look::Marks::kEngraving, Look::Pattern::kSpiral)},
            {"hatching", marks(Look::Marks::kHatching, Look::Pattern::kCrossed)},
            {"loose hatching", marks(Look::Marks::kHatching, Look::Pattern::kLoose)},
            {"dots", marks(Look::Marks::kDots, Look::Pattern::kPlain)},
            {"loose dots", marks(Look::Marks::kDots, Look::Pattern::kLoose)},
            {"ribbons", marks(Look::Marks::kRibbons, Look::Pattern::kPlain)},
            {"a torn edge", edge(Look::Edge::kBroken)},
            {"a scalloped edge", edge(Look::Edge::kScalloped)},
            {"a jagged edge", edge(Look::Edge::kJagged)},
            {"tongues", edge(Look::Edge::kTongues)},
            {"a lost outline", [](Look* look) { look->lost = 0.5f; }},
            {"layers", [](Look* look) { look->fill = Look::Fill::kLayers, look->shadow = 6.0f; }},
            {"facets", [](Look* look) { look->fill = Look::Fill::kFacets; }}};
}

// A ball with lumps, whose smoke goes up and around. It lies a little to the right by `moved`.
std::shared_ptr<const Volume> lumps(double moved = 0.0)
{
    const auto volume = std::make_shared<Volume>(box(64, 1.7, [&](const GfVec3d& p) {
        const GfVec3d q = p - GfVec3d(moved, 0.0, 0.0);
        const double lump = 0.12 * (std::sin(7.0 * q[0]) + std::sin(6.0 * q[1] + 1.0) + std::sin(8.0 * q[2] + 2.0));
        return std::clamp((1.05 + lump - q.GetLength()) / 0.15 + 0.5, 0.0, 1.0);
    }));
    Flow& flow = volume->flow;
    flow.size[0] = flow.size[1] = flow.size[2] = 8;
    flow.step = 9.0;
    for (int z = 0; z < 8; ++z)
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                flow.ways.push_back(GfVec3f(float(std::sin(0.9 * y)), 1.0f, float(0.4 * std::cos(0.8 * x))));
    return volume;
}

Drawn drawLook(const std::shared_ptr<const Volume>& smoke, const Frame& frame, const Set& set)
{
    Scene scene;
    VolumePlacement placement = placed(GfVec3d(0.0));
    placement.look.strength = 6.0;
    set(&placement.look);
    scene.setVolume(SdfPath("/Smoke"), smoke, placement);
    return draw(&scene, frame);
}

// What a pixel shows on white paper, on average over all pixels from one column on: how much two pictures differ.
double changeOf(const Drawn& a, const Drawn& b, int fromB = 0)
{
    double sum = 0.0;
    for (int y = 0; y < a.image.height; ++y)
        for (int x = 0; x < a.image.width; ++x)
        {
            const GfVec3f one = a.color(x, y) + GfVec3f(1.0f - a.alpha(x, y));
            const GfVec3f two = b.color(x + fromB, y) + GfVec3f(1.0f - b.alpha(x + fromB, y));
            sum += double((one - two).GetLength()) / std::sqrt(3.0);
        }
    return sum / (double(a.image.width) * a.image.height);
}

void testPatterns()
{
    Frame frame = frameOf(400, 400, false);
    frame.settings.styles.referenceHeight = 0.0f;
    const auto smoke = lumps();
    const Drawn plain = drawLook(smoke, frame, [](Look*) {});
    for (const auto& [name, set] : patterns())
    {
        const Drawn whole = drawLook(smoke, frame, set);
        check(changeOf(whole, plain) > 0.002, name + " is something else: " + std::to_string(changeOf(whole, plain)));
        check(differenceOf(whole, drawLook(smoke, frame, set)) == 0.0f, "  the same when it is drawn again");
        // A part of a picture by itself, from the middle of the smoke on.
        Frame part = frame;
        part.width = 170;
        part.window = GfRect2i(GfVec2i(-190, 0), 400, 400);
        const double seam = changeOf(drawLook(smoke, part, set), whole, 190);
        check(seam < 0.002, "  a part of it is as in the whole: " + std::to_string(seam));
        // Smoke that moves by a tenth of a pixel changes next to nothing.
        const double jump = changeOf(drawLook(lumps(0.001), frame, set), whole);
        check(jump < 0.006, "  it does not jump: " + std::to_string(jump));
        // Twice as large a picture has the same marks twice as large.
        Frame little = frame, large = frameOf(800, 800, false);
        little.fullHeight = 400;
        large.fullHeight = 800;
        little.settings.styles.referenceHeight = large.settings.styles.referenceHeight = 400.0f;
        const Drawn twice = drawLook(smoke, large, set), once = drawLook(smoke, little, set);
        double inkOnce = 0.0, inkTwice = 0.0;
        for (size_t i = 3; i < once.image.color.size(); i += 4)
            inkOnce += once.image.color[i];
        for (size_t i = 3; i < twice.image.color.size(); i += 4)
            inkTwice += 0.25 * twice.image.color[i];
        check(isNear(inkTwice, inkOnce, 0.08 * inkOnce), "  a larger picture has as much of it: " + std::to_string(inkTwice / inkOnce));
    }
}

void testMarks()
{
    Frame frame = frameOf(400, 400, false);
    frame.settings.styles.referenceHeight = 0.0f;
    frame.settings.styles.line.show = false;
    const auto smoke = std::make_shared<const Volume>(ball());
    // The light is at the upper left.
    const auto inkOf = [&](const Drawn& drawn, int x, int y) {
        double sum = 0.0;
        for (int j = y - 20; j < y + 20; ++j)
            for (int i = x - 20; i < x + 20; ++i)
                sum += drawn.alpha(i, j);
        return sum / 1600.0;
    };
    for (const Look::Marks kind : {Look::Marks::kEngraving, Look::Marks::kHatching, Look::Marks::kDots})
    {
        const Drawn dark = drawLook(smoke, frame, [&](Look* look) { look->marks = kind; });
        const Drawn pale = drawLook(smoke, frame, [&](Look* look) { look->marks = kind, look->marksLight = true; });
        const double shadow = inkOf(dark, 250, 150), light = inkOf(dark, 150, 250);
        check(shadow > light + 0.15, "marks are in the shadow: " + std::to_string(shadow) + " and " + std::to_string(light));
        check(inkOf(pale, 150, 250) > inkOf(pale, 250, 150) + 0.15, "or in the light");
        check(dark.around(30, 30, 20) == 0.0f && dark.around(200, 330, 10) == 0.0f, "and none beside the smoke");
        check(dark.stats.volumes.marks > 10, std::to_string(dark.stats.volumes.marks) + " of them");
    }

    // As much so with a pen that is drawn by hand, which weighs its lines anew.
    {
        Scene scene;
        StyleEdits edits;
        edits.taper = 2.0f;
        scene.setStyle(SdfPath("/Pen"), edits);
        VolumePlacement placement = placed(GfVec3d(0.0));
        placement.look.marks = Look::Marks::kEngraving;
        placement.look.markStyle = SdfPath("/Pen");
        scene.setVolume(SdfPath("/Smoke"), smoke, placement);
        const Drawn drawn = draw(&scene, frame);
        check(inkOf(drawn, 250, 150) > inkOf(drawn, 150, 250) + 0.15, "marks by hand are in the shadow too");
    }

    // Contour lines with two colors look like a relief.
    const Drawn relief = drawLook(smoke, frame, [](Look* look) {
        look->marks = Look::Marks::kContours;
        look->lightColor = GfVec3f(1, 0, 0);
    });
    double red[2] = {0.0, 0.0}, dark[2] = {0.0, 0.0};
    for (int y = 0; y < 400; ++y)
        for (int x = 0; x < 400; ++x)
        {
            const int side = x - y > 0 ? 1 : 0;  // 0 for the upper left
            red[side] += relief.color(x, y)[0] > 0.5f;
            dark[side] += relief.alpha(x, y) > 0.5f && relief.color(x, y)[0] < 0.1f;
        }
    check(red[0] > 50.0 * std::max(red[1], 1.0) && dark[1] > 50.0 * std::max(dark[0], 1.0),
          "lines are pale to the light and dark away from it");

    // Ribbons go where the smoke goes: along a stream to the right they are flat, and along one that rises they are not.
    const auto streaming = [&](const GfVec3f& way) {
        const auto volume = std::make_shared<Volume>(ball());
        volume->flow.size[0] = volume->flow.size[1] = volume->flow.size[2] = 2;
        volume->flow.step = 47.0;
        volume->flow.ways.assign(8, way);
        const Drawn drawn = drawLook(volume, frame, [](Look* look) { look->marks = Look::Marks::kRibbons; });
        double across = 0.0, up = 0.0;
        for (int y = 120; y < 280; ++y)
            for (int x = 120; x < 280; ++x)
            {
                across += std::abs(drawn.alpha(x + 1, y) - drawn.alpha(x, y));
                up += std::abs(drawn.alpha(x, y + 1) - drawn.alpha(x, y));
            }
        return up / std::max(across, 1.0);
    };
    const double flat = streaming(GfVec3f(1, 0, 0)), steep = streaming(GfVec3f(0, 1, 0));
    check(flat > 2.0 && steep < 0.5, "ribbons go with the smoke: " + std::to_string(flat) + " and " + std::to_string(steep));
}

void testEdges()
{
    Frame frame = frameOf(400, 400, false);
    frame.settings.styles.referenceHeight = 0.0f;
    frame.settings.styles.line.show = false;
    const auto smoke = std::make_shared<const Volume>(ball());
    const auto areaOf = [&](const Drawn& drawn) {
        double sum = 0.0;
        for (size_t i = 3; i < drawn.image.color.size(); i += 4)
            sum += drawn.image.color[i];
        return sum;
    };
    const Set shapes = [](Look* look) { look->fill = Look::Fill::kShapes; };
    const double plain = areaOf(drawLook(smoke, frame, shapes));
    for (const Look::Edge edge : {Look::Edge::kScalloped, Look::Edge::kJagged, Look::Edge::kTongues})
    {
        const auto with = [&](float amount) {
            return [=](Look* look) { shapes(look), look->edge = edge, look->edgeAmount = amount; };
        };
        const double some = areaOf(drawLook(smoke, frame, with(0.4f))), more = areaOf(drawLook(smoke, frame, with(0.9f)));
        check(some > plain && more > some, "an edge gets out of the smoke: " + std::to_string(some / plain) + " and " +
                                               std::to_string(more / plain));
        check(areaOf(drawLook(smoke, frame, with(0.0f))) == plain, "not without an amount");
        // Not over a surface that is before it.
        Scene scene;
        VolumePlacement placement = placed(GfVec3d(0.0));
        with(0.9f)(&placement.look);
        scene.setVolume(SdfPath("/Smoke"), smoke, placement);
        addSheet(&scene, 0.0, 3.0);
        const Drawn cut = draw(&scene, frame);
        float over = 0.0f;
        for (int y = 0; y < 400; ++y)
            for (int x = 206; x < 400; ++x)
                over = std::max(over, cut.alpha(x, y));
        check(over == 0.0f && cut.alpha(130, 200) > 0.99f, "nor over a surface: " + std::to_string(over));
    }
    const Drawn tongues = drawLook(smoke, frame, [&](Look* look) { shapes(look), look->edge = Look::Edge::kTongues, look->edgeAmount = 1.0f; });
    check(tongues.around(200, 325, 12) > 0.9f && tongues.around(200, 75, 12) == 0.0f, "tongues go up");

    // The outline goes from the light on.
    frame.settings.styles.line.show = true;
    size_t before = 1u << 30;
    for (const float lost : {0.0f, 0.3f, 0.6f, 1.0f})
    {
        const Drawn drawn = drawLook(smoke, frame, [&](Look* look) { look->lost = lost, look->colors.resize(1), look->cuts.clear(); });
        size_t ink = 0;
        for (size_t i = 3; i < drawn.image.color.size(); i += 4)
            ink += drawn.image.color[i] > 0.3f;
        check(ink < before, "less is left of an outline: " + std::to_string(ink));
        if (lost == 0.6f)
            check(drawn.around(128, 272, 12) == 0.0f && drawn.around(272, 128, 12) > 0.3f, "on the side of the light");
        if (lost == 1.0f)
            check(ink == 0, "and in the end nothing");
        before = ink;
    }
}

void testMist()
{
    // The sheet's side is a line behind the ball.
    Frame frame = frameOf(400, 400, true);
    frame.settings.styles.referenceHeight = 0.0f;
    for (const Medium medium : {Medium::kInk, Medium::kPencil, Medium::kOil})
    {
        frame.settings.styles.line.medium = medium;
        frame.settings.styles.line.width = 6.0f;
        const auto inkAt = [&](const Drawn& drawn, int y) {
            double sum = 0.0;
            for (int j = y - 3; j <= y + 3; ++j)
                for (int x = 190; x < 210; ++x)
                    sum += drawn.alpha(x, j) / 7.0;
            return sum;
        };
        const auto with = [&](Look::Fill fill, double z) {
            Scene scene;
            addSheet(&scene, 0.0, z);
            VolumePlacement placement = placed(GfVec3d(0.0), fill);
            placement.look.lost = 1.0f;
            placement.look.colors.resize(1);
            placement.look.cuts.clear();
            placement.look.strength = 1.0;
            scene.setVolume(SdfPath("/Smoke"), std::make_shared<const Volume>(ball()), placement);
            return draw(&scene, frame);
        };
        const Drawn mist = with(Look::Fill::kMist, -3.0);
        const double beside = inkAt(mist, 360), middle = inkAt(mist, 200);
        check(beside > 1.0 && middle < 0.45 * beside, "a line gets thinner in mist: " + std::to_string(beside) + " to " + std::to_string(middle));
        double steepest = 0.0;
        for (int y = 200; y < 360; ++y)
            steepest = std::max(steepest, std::abs(inkAt(mist, y + 4) - inkAt(mist, y)));
        check(steepest < 0.55 * beside, "bit by bit: " + std::to_string(steepest));
        check(inkAt(with(Look::Fill::kNone, -3.0), 200) == 0.0, "and is cut off by other smoke");
        check(inkAt(with(Look::Fill::kMist, 3.0), 200) > 0.95 * beside, "one before it stays");
        frame.settings.hideOccluded = false;
        check(inkAt(with(Look::Fill::kMist, -3.0), 200) > 0.95 * beside, "nothing gets thinner if nothing hides anything");
        frame.settings.hideOccluded = true;
    }
}

void testLayers()
{
    Frame frame = frameOf(400, 400, false);
    frame.settings.styles.referenceHeight = 0.0f;
    frame.settings.styles.line.show = false;
    const auto smoke = std::make_shared<const Volume>(ball());
    const GfVec3f back(1, 0, 0), between(0, 1, 0), front(0, 0, 1);
    const Set layers = [&](Look* look) {
        look->fill = Look::Fill::kLayers;
        look->colors = {back, between, front};
        look->cuts = {0.35f, 0.8f};
    };
    const Drawn drawn = drawLook(smoke, frame, layers);
    check(drawn.color(200, 200) == front, "the nearest layer is in the middle of a ball");
    int left = 0, right = 399;
    while (left < 200 && drawn.alpha(left, 200) < 0.99f)
        ++left;
    while (right > 200 && drawn.alpha(right, 200) < 0.99f)
        --right;
    check(drawn.color(left + 1, 200) == back && drawn.color(right - 1, 200) == back,
          "the farthest at its sides, whatever the light is");
    const auto hasBetween = [&](int y) {
        for (int x = 100; x < 200; ++x)
            if (drawn.color(x, y) == between)
                return true;
        return false;
    };
    check(hasBetween(200), "and the other between them");
    const auto darkOf = [&](float shadow) {
        const Drawn with = drawLook(smoke, frame, [&](Look* look) { layers(look), look->shadow = shadow; });
        size_t dark[2] = {0, 0};
        for (int y = 0; y < 400; ++y)
            for (int x = 0; x < 400; ++x)
                if (const GfVec3f c = with.color(x, y); with.alpha(x, y) > 0.99f && c[0] + c[1] + c[2] < 0.5f)
                    ++dark[x - y > 0 ? 1 : 0];
        return std::make_pair(dark[0], dark[1]);
    };
    const auto none = darkOf(0.0f), some = darkOf(8.0f);
    check(none.first + none.second == 0 && some.second > 500 && some.second > 20 * std::max(some.first, size_t(1)),
          "shadows fall away from the light: " + std::to_string(some.second) + " pixels, and " + std::to_string(some.first));

    // Facets have straight sides: few colors, and each in patches.
    const Drawn cut = drawLook(smoke, frame, [](Look* look) { look->fill = Look::Fill::kFacets, look->facets = 50.0f; });
    size_t open = 0, inks = 0;
    for (int y = 0; y < 400; ++y)
        for (int x = 0; x < 400; ++x)
        {
            open += std::hypot(x - 200, y - 200) < 70.0 && cut.alpha(x, y) < 0.99f;
            inks += cut.alpha(x, y) > 0.99f;
        }
    check(open == 0 && inks > 20000, "facets leave nothing open: " + std::to_string(open));
}

}  // namespace

int main(int argc, char** argv)
{
    const std::map<std::string, void (*)()> cases = {
        {"tones", testTones},     {"depth", testDepth},     {"surfaces", testSurfaces}, {"parts", testParts},
        {"nothing", testNothing}, {"borders", testBorders}, {"inside", testDepthInside}, {"blur", testBlur},
        {"shapes", testShapes},   {"hides", testHides}, {"heat", testHeat}, {"frames", testFrames},
        {"strokes", testStrokes}, {"places", testPlaces},   {"whole", testWhole}, {"patterns", testPatterns},
        {"marks", testMarks},     {"edges", testEdges},     {"mist", testMist},     {"layers", testLayers}};
    const auto found = argc > 1 ? cases.find(argv[1]) : cases.end();
    if (found == cases.end())
    {
        std::fprintf(stderr, "usage: volume_test <case>\n");
        return 2;
    }
    found->second();
    return failures == 0 ? 0 : 1;
}
