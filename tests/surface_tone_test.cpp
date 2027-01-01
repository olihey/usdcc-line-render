// How dark surfaces are and where they are seen, without Hydra: against what can be told without a ray.
#include "core/paint.h"
#include "core/scene.h"
#include "core/surfaceTone.h"
#include "solids.h"

#include <pxr/base/gf/rotation.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace pxr;
using namespace usdcc_npr;

namespace {

const GfVec3d kUp(0.0, 0.0, 1.0);  // towards the camera
// What the tone of an open place is that faces the light, looks away from it, or lies at an angle to it.
double openTone(double facing)
{
    return std::clamp(1.0 - 0.78 * std::pow(std::max(facing, 0.0), 0.8) - 0.34, 0.0, 1.0);
}

// Where in the world the middle of a pixel is on the plane z = 0, for a square picture.
GfVec2d placeOf(int x, int y, int size) { return GfVec2d(4.0 * (x + 0.5) / size - 2.0, 4.0 * (y + 0.5) / size - 2.0); }

SurfaceTone toneOf(Scene* scene, const Frame& frame, const std::optional<GfVec3d>& light,
                   const std::function<bool(const Instance&)>& isWanted = nullptr)
{
    check(scene->commit(frame, kGoOn), "the scene is made");
    std::vector<char> wanted;
    for (const Instance& instance : scene->instances())
        wanted.push_back(!isWanted || isWanted(instance) ? 1 : 0);
    SurfaceTone tone;
    check(findTone(*scene, frame, wanted, light, kGoOn, &tone), "a tone is found");
    return tone;
}

// Over the pixels that see something: their mean, and how far the farthest is from a value.
double meanOf(const SurfaceTone& tone)
{
    double sum = 0.0;
    size_t count = 0;
    for (size_t i = 0; i < tone.places.size(); ++i)
        if (tone.places[i].instance >= 0)
            sum += double(tone.dark.values[i]), ++count;
    return count ? sum / double(count) : -1.0;
}

double farthest(const SurfaceTone& tone, double value)
{
    double most = 0.0;
    for (size_t i = 0; i < tone.places.size(); ++i)
        if (tone.places[i].instance >= 0)
            most = std::max(most, std::abs(double(tone.dark.values[i]) - value));
    return most;
}

// A sheet by itself is as dark as it turns away from the light, everywhere.
void testLight()
{
    for (const bool isParallel : {true, false})
        for (const double degrees : {0.0, 30.0, 60.0, 85.0, 120.0})
        {
            Scene scene;
            addMesh(&scene, "/Sheet", sheet(1.0f));
            const double angle = degrees * M_PI / 180.0;
            const SurfaceTone tone =
                toneOf(&scene, frameOf(60, 60, isParallel), GfVec3d(0.0, 7.0 * std::sin(angle), 7.0 * std::cos(angle)));
            const double most = farthest(tone, openTone(std::cos(angle)));
            check(most < 1e-6, "with the light at " + text(degrees) + " degrees it is off by " + text(most));
            check(tone.dark.at(1, 1) == 0.0f && tone.at(1, 1).instance < 0 && tone.at(1, 1).depth == 1.0f, "beside it is nothing");
        }

    // The usual light goes with the camera, as that of paint does.
    Scene scene;
    addMesh(&scene, "/Sheet", sheet(1.0f));
    const Frame frame = frameOf(60, 60);
    const double usual = openTone(double(kLight[2]));
    check(farthest(toneOf(&scene, frame, std::nullopt), usual) < 1e-6, "the light is that of paint");
    check(farthest(toneOf(&scene, frame, GfVec3d(0.0)), usual) < 1e-6, "also for a light from nowhere");
    check(farthest(toneOf(&scene, frame, GfVec3d(std::numeric_limits<double>::quiet_NaN())), usual) < 1e-6, "and for one that is no number");
    // From behind: the back is seen, and has the light that falls on it.
    Frame behind = frame;
    behind.view = GfMatrix4d().SetRotate(GfRotation(GfVec3d(0, 1, 0), 180.0)) * frame.view;
    check(farthest(toneOf(&scene, behind, GfVec3d(0, 0, -1)), openTone(1.0)) < 1e-6, "the back of a sheet is lit from there");
    check(farthest(toneOf(&scene, behind, GfVec3d(0, 0, 1)), openTone(-1.0)) < 1e-6, "and not from the front");
}

// A small sheet over a large one. The light comes at 45 degrees, so the shadow is as far aside as the sheet is high.
void addTable(Scene* scene, bool shades)
{
    addMesh(scene, "/Floor", sheet(1.9f));
    addMesh(scene, "/Top", sheet(0.3f, 1.0f), {GfMatrix4d(1.0)}, shades);
}

const GfVec3d kAslant(-1.0, 0.0, 1.0);

void testShadow()
{
    constexpr int kSize = 200;
    const Frame frame = frameOf(kSize, kSize);
    const auto isFloor = [](const Instance& instance) { return instance.mesh->bounds().GetMax()[2] < 0.5; };
    // Pixels of the floor that are in the shadow and should not be, or the other way around, away from its border.
    const auto wrong = [&](const SurfaceTone& tone, bool hasShadow) {
        size_t count = 0;
        const double lit = openTone(std::sqrt(0.5));
        for (int y = 0; y < kSize; ++y)
            for (int x = 0; x < kSize; ++x)
            {
                const GfVec2d p = placeOf(x, y, kSize);
                const double beyond = std::max(std::abs(p[0] - 1.0), std::abs(p[1])) - 0.3;
                const bool isTop = std::max(std::abs(p[0]), std::abs(p[1])) < 0.33;
                if (std::max(std::abs(p[0]), std::abs(p[1])) > 1.88 || std::abs(beyond) < 0.03 || isTop)
                    continue;
                const bool isDark = double(tone.dark.at(x, y)) > lit + 0.4;
                count += isDark != (hasShadow && beyond < 0.0);
            }
        return count;
    };
    Scene scene;
    addTable(&scene, true);
    SurfaceTone tone = toneOf(&scene, frame, kAslant, isFloor);
    check(wrong(tone, true) == 0, "a shadow lies where it should");
    check(tone.at(100, 100).instance >= 0 && tone.dark.at(100, 100) == 0.0f, "what nobody asked for has no tone");
    check(isNear(tone.dark.at(20, 100), openTone(std::sqrt(0.5)), 1e-6), "far from it the floor is open");

    Scene without;
    addTable(&without, false);
    tone = toneOf(&without, frame, kAslant, isFloor);
    check(wrong(tone, false) == 0, "what throws no shadow throws none");
    size_t closed = 0, seen = 0;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
            if (const SurfaceTone::Place& place = tone.at(x, y); place.instance >= 0)
            {
                const bool isAsked = isFloor(without.instances()[size_t(place.instance)]);
                seen += !isAsked;
                closed += isAsked && std::abs(double(tone.dark.at(x, y)) - openTone(std::sqrt(0.5))) > 1e-6;
            }
    check(closed == 0, "and does not close the floor in either: " + std::to_string(closed));
    check(seen > 500, "but it hides the floor");

    // The floor throws none itself, and gets them all the same.
    Scene other;
    addMesh(&other, "/Floor", sheet(1.9f), {GfMatrix4d(1.0)}, false);
    addMesh(&other, "/Top", sheet(0.3f, 1.0f));
    check(wrong(toneOf(&other, frame, kAslant, isFloor), true) == 0, "what throws none gets those of others");

    // Glass.
    Frame through = frame;
    through.settings.styles.through.show = true;
    scene.setClearMaterial(SdfPath("/Top_Material"), 0.9f);
    scene.applyEdits();
    tone = toneOf(&scene, through, kAslant, isFloor);
    check(scene.hasClear() && wrong(tone, false) == 0, "what is clear throws none");

    // The same place on a thread is asked for lines and for light in turn: an answer to one must not do for the other.
    without.commit(frame, kGoOn);
    const int floor = isFloor(without.instances()[0]) ? 0 : 1;
    const Faces faces{{floor, floor}, {0, -1}};
    const GfVec3d from(0.1, -0.1, 0.0), to(0.1, -0.1, 5.0);
    bool isRight = true;
    for (int i = 0; i < 3; ++i)
        isRight = isRight && without.occluded(from, to, faces) && !without.shaded(from, to, faces);
    check(isRight, "it hides lines, and light goes through it");
}

// A place that others close in is darker.
void testOpen()
{
    constexpr int kSize = 160;
    Scene scene;
    addMesh(&scene, "/Floor", sheet(1.9f));
    // A wall on the right, whose foot is on the floor.
    addMesh(&scene, "/Wall", quad({1.0f, -1.9f, 0.0f}, {1.0f, 1.9f, 0.0f}, {1.0f, 1.9f, 3.0f}, {1.0f, -1.9f, 3.0f}));
    const SurfaceTone tone = toneOf(&scene, frameOf(kSize, kSize), GfVec3d(0, 0, 1));
    const auto meanAt = [&](double distance) {
        const int x = int((1.0 - distance + 2.0) / 4.0 * kSize);
        double sum = 0.0;
        for (int y = 60; y < 100; ++y)
            sum += double(tone.dark.at(x, y));
        return sum / 40.0;
    };
    // At the foot of the wall half of what is above cannot be seen: 0.34 * 0.5 less light than 1.12.
    const double foot = meanAt(0.02), far = meanAt(1.6);
    check(isNear(foot, 1.0 - 0.78 - 0.17, 0.02), "at the foot of a wall half is closed: " + text(foot));
    check(far == 0.0, "far from it nothing is");
    double last = 1.0;
    bool falls = true;
    for (const double distance : {0.02, 0.1, 0.2, 0.3, 0.5})
    {
        falls = falls && meanAt(distance) <= last + 0.004;
        last = meanAt(distance);
    }
    check(falls, "and it gets lighter on the way");
}

// Something round has an even tone, however coarse it is, and something with edges keeps them.
void testRound()
{
    constexpr int kSize = 200;
    const Frame frame = frameOf(kSize, kSize);
    const GfVec3d light = GfVec3d(-0.5, 0.5, 0.7).GetNormalized();
    for (const int around : {24, 200})
    {
        Scene scene;
        addMesh(&scene, "/Ball", ball(around, 1.5));
        const SurfaceTone tone = toneOf(&scene, frame, light);
        double off = 0.0, step = 0.0;
        for (int y = 0; y < kSize; ++y)
            for (int x = 0; x + 1 < kSize; ++x)
            {
                const GfVec2d p = placeOf(x, y, kSize);
                if (p.GetLength() > 1.4)
                    continue;
                const GfVec3d normal = GfVec3d(p[0], p[1], std::sqrt(2.25 - p.GetLengthSq())).GetNormalized();
                // Where the light only grazes it, a coarse one has the shadows of its faces.
                if (std::abs(GfDot(normal, light)) < 0.25)
                    continue;
                off = std::max(off, std::abs(double(tone.dark.at(x, y)) - openTone(GfDot(normal, light))));
                step = std::max(step, std::abs(double(tone.dark.at(x + 1, y) - tone.dark.at(x, y))));
            }
        const std::string of = " with " + std::to_string(around) + " faces around it";
        check(off < (around > 100 ? 0.01 : 0.03), "a ball" + of + " is lit as a round one, off by " + text(off));
        check(step < 0.04, "and evenly: " + text(step));
    }

    // A roof with 60 degrees between its sides, and one of 20.
    for (const double tilt : {30.0, 10.0})
    {
        const float z = float(-std::tan(tilt * M_PI / 180.0));
        MeshInput roof;
        roof.points = {{-1, -1, z}, {0, -1, 0}, {0, 1, 0}, {-1, 1, z}, {1, -1, z}, {1, 1, z}};
        roof.triangles = {{0, 1, 2}, {0, 2, 3}, {1, 4, 5}, {1, 5, 2}};
        roof.triangleFaces = {0, 0, 1, 1};
        Scene scene;
        addMesh(&scene, "/Roof", roof);
        const SurfaceTone tone = toneOf(&scene, frame, GfVec3d(-1, 0, 1));
        const double step = std::abs(double(tone.dark.at(99, 100) - tone.dark.at(100, 100)));
        check(tilt > 20.0 ? step > 0.3 : step < 0.02, "over an edge of " + text(2.0 * tilt) + " degrees it changes by " + text(step));
    }
}

// Where a pixel says it is on the mesh, it is.
void testPlace()
{
    constexpr int kSize = 60;
    const std::vector<GfMatrix4d> transforms = {
        GfMatrix4d(1.0),
        GfMatrix4d().SetScale(GfVec3d(0.5, 2.0, 1.0)) * GfMatrix4d().SetRotate(GfRotation(GfVec3d(1, 1, 0), 35.0)) *
            GfMatrix4d().SetTranslate(GfVec3d(0.2, -0.1, 0.5)),
        GfMatrix4d().SetScale(GfVec3d(-1.0, 1.0, 1.0)),
    };
    for (const bool isParallel : {true, false})
        for (const GfMatrix4d& transform : transforms)
        {
            Scene scene;
            addMesh(&scene, "/Ball", ball(40, 1.0), {transform});
            const Frame frame = frameOf(kSize, kSize, isParallel);
            const SurfaceTone tone = toneOf(&scene, frame, GfVec3d(0, 0, 1));
            const GfMatrix4d toClip = frame.view * frame.projection;
            double most = 0.0, depth = 0.0;
            size_t count = 0;
            for (int y = 0; y < kSize; ++y)
                for (int x = 0; x < kSize; ++x)
                    if (const SurfaceTone::Place& place = tone.at(x, y); place.instance >= 0)
                    {
                        const GfVec3d clip = toClip.Transform(transform.Transform(GfVec3d(place.own)));
                        most = std::max({most, std::abs((clip[0] * 0.5 + 0.5) * kSize - x - 0.5),
                                         std::abs((clip[1] * 0.5 + 0.5) * kSize - y - 0.5)});
                        depth = std::max(depth, std::abs(clip[2] * 0.5 + 0.5 - double(place.depth)));
                        ++count;
                    }
            check(count > 300 && most < 1e-3 && depth < 1e-5, "a place is under its pixel, off by " + text(most));
        }

    // A mirrored one is lit from the same side.
    Scene scene;
    addMesh(&scene, "/Ball", ball(100, 0.9), {GfMatrix4d().SetTranslate(GfVec3d(-1, 0, 0)),
                                              GfMatrix4d().SetScale(GfVec3d(-1, 1, 1)) * GfMatrix4d().SetTranslate(GfVec3d(1, 0, 0))});
    const SurfaceTone both = toneOf(&scene, frameOf(200, 200), GfVec3d(0, 1, 1));
    // They close each other in a bit, so the picture is the same from both sides, but for which rays a pixel has.
    double most = 0.0;
    for (int y = 0; y < 200; ++y)
        for (int x = 0; x < 100; ++x)
            if (std::hypot(x - 49.5, y - 99.5) < 38.0)
                most = std::max(most, std::abs(double(both.dark.at(x, y) - both.dark.at(199 - x, y))));
    check(most < 0.05, "a mirrored ball is as light as the other: " + text(most));
}

void testOdd()
{
    const Frame frame = frameOf(40, 40);
    Scene empty;
    check(meanOf(toneOf(&empty, frame, std::nullopt)) == -1.0, "nothing has no tone");

    // Nearly flat, so a disc, which is lit as one.
    Scene flat;
    addMesh(&flat, "/Ball", ball(40, 1.0), {GfMatrix4d().SetScale(GfVec3d(1, 1, 1e-5))});
    const SurfaceTone disc = toneOf(&flat, frame, GfVec3d(0, 0, 1));
    size_t bad = 0, seen = 0;
    for (size_t i = 0; i < disc.places.size(); ++i)
        if (disc.places[i].instance >= 0)
            ++seen, bad += !(double(disc.dark.values[i]) < 0.01);
    check(seen > 200 && bad == 0, "a flattened ball is a disc: " + std::to_string(bad) + " of " + std::to_string(seen));

    // Nothing left of it, or no height, no triangles, and points that are no numbers.
    Scene odd;
    MeshInput none;
    none.points = {{0, 0, 0}};
    addMesh(&odd, "/None", none);
    addMesh(&odd, "/Point", ball(12, 1.0), {GfMatrix4d().SetScale(0.0), GfMatrix4d().SetScale(GfVec3d(1, 1, 0))});
    const float nan = std::numeric_limits<float>::quiet_NaN();
    addMesh(&odd, "/Nan", quad({nan, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}));
    addMesh(&odd, "/Sheet", sheet(1.0f));
    const SurfaceTone tone = toneOf(&odd, frame, GfVec3d(0, 0, 1));
    check(std::all_of(tone.dark.values.begin(), tone.dark.values.end(), [](float d) { return d >= 0.0f && d <= 1.0f; }),
          "every tone is a number");
    check(tone.at(20, 20).instance >= 0 && tone.dark.at(12, 12) < 0.01f, "and the sheet beside them is lit");

    // The light is outside of it, and rays end before they get to the other side.
    Scene inside;
    addMesh(&inside, "/Ball", ball(40, 30.0));
    const double within = meanOf(toneOf(&inside, frame, GfVec3d(0, 0, 1)));
    check(within > 0.65 && within < 0.8, "inside of a ball is no light from without: " + text(within));

    Scene scene;
    addMesh(&scene, "/Sheet", sheet(1.0f));
    scene.commit(frame, kGoOn);
    SurfaceTone stopped;
    check(!findTone(scene, frame, {1}, std::nullopt, [] { return true; }, &stopped), "it stops when asked to");
    check(findTone(scene, frame, {0}, std::nullopt, [] { return true; }, &stopped) &&
              stopped.at(20, 20).instance < 0 && stopped.places.size() == 1600,
          "and does nothing if nobody asks for a tone");
}

// A sky around everything that throws no shadow changes nothing, however large it is.
void testSky()
{
    const Frame frame = frameOf(100, 100);
    const auto isTable = [](const Instance& instance) { return instance.mesh->bounds().GetMax()[2] < 10.0; };
    Scene scene, under;
    addTable(&scene, true);
    addTable(&under, true);
    addMesh(&under, "/Sky", ball(60, 5000.0), {GfMatrix4d(1.0)}, false);
    const SurfaceTone a = toneOf(&scene, frame, kAslant, isTable), b = toneOf(&under, frame, kAslant, isTable);
    check(a.dark.values == b.dark.values, "a sky without a shadow changes nothing");
}

// A tile has what the whole picture has there, and every run the same.
void testParts()
{
    const Frame whole = frameOf(120, 120, false);
    Scene scene;
    addTable(&scene, true);
    addMesh(&scene, "/Ball", ball(30, 0.4), {GfMatrix4d().SetTranslate(GfVec3d(-1, -1, 0.3))});
    const SurfaceTone all = toneOf(&scene, whole, kAslant), again = toneOf(&scene, whole, kAslant);
    check(all.dark.values == again.dark.values, "every run is the same");
    Frame tile = whole;
    tile.width = 50;
    tile.height = 40;
    tile.window = GfRect2i(GfVec2i(-15, -20), 120, 120);
    const SurfaceTone part = toneOf(&scene, tile, kAslant);
    bool isSame = true;
    for (int y = 0; y < 40; ++y)
        for (int x = 0; x < 50; ++x)
            isSame = isSame && part.dark.at(x, y) == all.dark.at(x + 15, y + 20) &&
                     part.at(x, y).own == all.at(x + 15, y + 20).own;
    check(isSame, "a tile has what the whole has there");
}

// A dark material makes a surface darker, as much as its marks say.
void testMaterial()
{
    check(isNear(lightnessOf(0.8), 1.0, 1e-9) && lightnessOf(1.0) == 1.0 && lightnessOf(0.0) == 0.0 &&
              lightnessOf(-1.0) == 0.0,
          "white paint is as light as paper, and black is not light at all");
    // The middle grey of a photographer looks half as light as white.
    check(isNear(lightnessOf(0.18), 0.54, 0.01), "a middle grey is " + text(lightnessOf(0.18)));
    double last = 0.0;
    bool isRising = true;
    for (int i = 1; i <= 80; ++i)
    {
        isRising = isRising && lightnessOf(i / 100.0) > last;
        last = lightnessOf(i / 100.0);
    }
    check(isRising, "a brighter one is lighter");

    const SdfPath grey("/Grey"), black("/Black");
    // A sheet whose second triangle may have a material of its own.
    const auto place = [&](Scene* scene, std::optional<float> much, bool hasPart, SurfaceMarks marks) {
        Placement placement;
        placement.instances = {GfMatrix4d(1.0)};
        StyleBinding binding;
        binding.marks.marks = marks;
        binding.marks.material = much;
        placement.styles = {binding};
        placement.instanceStyles = {0};
        placement.mirror.material = grey;
        if (hasPart)
        {
            placement.mirror.partMaterials = {black};
            placement.mirror.faceParts = std::make_shared<const std::vector<int>>(std::vector<int>{-1, 0});
        }
        MeshInput input;
        input.points = {GfVec3f(-1, -1, 0), GfVec3f(1, -1, 0), GfVec3f(1, 1, 0), GfVec3f(-1, 1, 0)};
        input.triangles = {GfVec3i(0, 1, 2), GfVec3i(0, 2, 3)};
        input.triangleFaces = {0, 1};
        const auto mesh = std::make_shared<Mesh>();
        mesh->build(input);
        scene->setMesh(SdfPath("/Sheet"), mesh, placement);
    };
    const Frame frame = frameOf(60, 60);
    const GfVec3d aside(0.0, 1.0, 1.0);
    const double open = openTone(std::sqrt(0.5));
    // The lower right half of the sheet is its first triangle, and the upper left one the second.
    const auto tones = [&](Scene* scene) {
        scene->applyEdits();
        const SurfaceTone tone = toneOf(scene, frame, aside);
        return std::pair<double, double>(tone.dark.at(40, 20), tone.dark.at(20, 40));
    };
    const auto expected = [&](double much, double brightness) {
        return 1.0 - (1.0 - open) * (1.0 - much * (1.0 - lightnessOf(brightness)));
    };
    const auto are = [&](Scene* scene, double first, double second, const std::string& what) {
        const auto [a, b] = tones(scene);
        check(isNear(a, first, 1e-6) && isNear(b, second, 1e-6),
              what + ": " + text(a) + " and " + text(b) + " for " + text(first) + " and " + text(second));
    };
    Scene scene;
    place(&scene, std::nullopt, true, SurfaceMarks::kEngraving);
    are(&scene, open, open, "materials that nobody told are white");
    scene.setColorMaterial(grey, {GfVec3f(0.2f), nullptr, ""});
    scene.setColorMaterial(black, {GfVec3f(0.0f), nullptr, ""});
    are(&scene, expected(0.5, 0.2), expected(0.5, 0.0), "usually it counts by half, and parts have their own");
    place(&scene, 1.0f, true, SurfaceMarks::kDots);
    are(&scene, expected(1.0, 0.2), 1.0, "with 1 black is as dark as can be in any light");
    place(&scene, 0.0f, true, SurfaceMarks::kEngraving);
    are(&scene, open, open, "with 0 all are white");
    place(&scene, 1.0f, false, SurfaceMarks::kEngraving);
    are(&scene, expected(1.0, 0.2), expected(1.0, 0.2), "without parts all of it has one");
    for (const float odd : {std::numeric_limits<float>::quiet_NaN(), -1.0f, 7.0f})
    {
        scene.setColorMaterial(grey, {GfVec3f(odd), nullptr, ""});
        are(&scene, open, open, "what is no color is white");
    }
    // Colors count as bright as they look, and each part keeps its own.
    const GfVec3f red(0.9f, 0.1f, 0.05f), blue(0.1f, 0.2f, 0.8f);
    place(&scene, 1.0f, true, SurfaceMarks::kEngraving);
    scene.setColorMaterial(grey, {red, nullptr, ""});
    scene.setColorMaterial(black, {blue, nullptr, ""});
    are(&scene, expected(1.0, 0.26647), expected(1.0, 0.22206), "red and blue");
    const Instance& colored = scene.instances().front();
    check(colorOf(colored, 0) == red && colorOf(colored, 1) == blue, "each part has its color");
    scene.setColorMaterial(grey, {GfVec3f(7.0f, 0.5f, 0.0f), nullptr, ""});
    scene.applyEdits();
    toneOf(&scene, frame, aside);
    check(colorOf(scene.instances().front(), 0) == GfVec3f(1.0f, 0.5f, 0.0f), "no part of a color is more than white has");
    scene.setColorMaterial(black, {GfVec3f(0.0f), nullptr, ""});
    place(&scene, 1.0f, false, SurfaceMarks::kEngraving);
    scene.setColorMaterial(grey, {});
    are(&scene, open, open, "one that is taken away is white again");

    // One that has to be looked up is when a picture needs it, and once.
    int loads = 0;
    const auto loaded = [&](std::optional<float> value, const char* key) {
        const auto load = [&loads, value] {
            ++loads;
            return value ? std::optional<GfVec3f>(GfVec3f(*value)) : std::nullopt;
        };
        return ColorMaterial{GfVec3f(1.0f), load, key};
    };
    scene.setColorMaterial(grey, loaded(0.1f, "one"));
    place(&scene, 0.0f, true, SurfaceMarks::kEngraving);
    tones(&scene);
    place(&scene, 1.0f, true, SurfaceMarks::kNone);
    tones(&scene);
    check(loads == 0, "none is looked up without need");
    place(&scene, 1.0f, true, SurfaceMarks::kEngraving);
    scene.setColorMaterial(black, loaded(0.1f, "one"));
    are(&scene, expected(1.0, 0.1), expected(1.0, 0.1), "one that is looked up");
    tones(&scene);
    check(loads == 1, "two that are the same are looked up once: " + std::to_string(loads));
    scene.setColorMaterial(grey, loaded(0.3f, "other"));
    are(&scene, expected(1.0, 0.3), expected(1.0, 0.1), "one that has changed");
    check(loads == 2, "is looked up again, and no other: " + std::to_string(loads));
    scene.setColorMaterial(grey, loaded(std::nullopt, "lost"));
    are(&scene, open, expected(1.0, 0.1), "one that can't say it is white");
}

// Only where it is asked for, and with fewer rays.
void testSome()
{
    Scene scene;
    addMesh(&scene, "/Ball", ball(40, 0.8), {GfMatrix4d().SetTranslate(GfVec3d(0, 0, 0.4))});
    addMesh(&scene, "/Sheet", sheet(1.8f, -0.5f));
    const Frame frame = frameOf(100, 100);
    const SurfaceTone all = toneOf(&scene, frame, std::nullopt);
    const std::vector<char> wanted(scene.instances().size(), 1);
    SurfaceTone some;
    std::vector<char> where(all.places.size(), 0);
    for (size_t i = 0; i < where.size(); i += 3)
        where[i] = 1;
    check(findSurfaces(scene, frame, wanted, kGoOn, &some) &&
              *std::max_element(some.dark.values.begin(), some.dark.values.end()) == 0.0f,
          "places have no tone yet");
    check(findSurfaceTone(scene, frame, wanted, std::nullopt, kToneRays, where, kGoOn, &some), "some have one");
    size_t wrong = 0;
    for (size_t i = 0; i < where.size(); ++i)
        wrong += some.dark.values[i] != (where[i] ? all.dark.values[i] : 0.0f) || some.places[i].normal != all.places[i].normal;
    check(wrong == 0, "the one they have among all, and others none: " + std::to_string(wrong));

    SurfaceTone quick;
    findTone(scene, frame, wanted, std::nullopt, kGoOn, &quick, kPreviewToneRays);
    double off = 0.0;
    for (size_t i = 0; i < where.size(); ++i)
        off = std::max(off, std::abs(double(quick.dark.values[i]) - double(all.dark.values[i])));
    check(isNear(meanOf(quick), meanOf(all), 0.005) && off > 0.0 && off < 0.15,
          "with fewer rays it is as dark: " + text(meanOf(quick)) + " and " + text(meanOf(all)) + ", " + text(off));
}

}  // namespace

int main(int argc, char** argv)
{
    const std::map<std::string, void (*)()> cases = {{"light", testLight}, {"shadow", testShadow}, {"open", testOpen},
                                                     {"round", testRound}, {"place", testPlace},   {"odd", testOdd},
                                                     {"sky", testSky},     {"parts", testParts},
                                                     {"some", testSome},   {"material", testMaterial}};
    const auto found = argc > 1 ? cases.find(argv[1]) : cases.end();
    if (found == cases.end())
    {
        std::fprintf(stderr, "usage: surface_tone_test <case>\n");
        return 2;
    }
    found->second();
    return failures == 0 ? 0 : 1;
}
