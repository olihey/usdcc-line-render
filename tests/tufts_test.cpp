// Fur on meshes without a groom, without Hydra: where tufts are and how many, what they look like, and what keeps them
// where they are.
#include "core/renderer.h"
#include "core/subdivision.h"
#include "core/surface.h"
#include "core/tufts.h"
#include "solids.h"

#include <pxr/base/gf/rotation.h>
#include <pxr/base/work/threadLimits.h>
#include <pxr/imaging/pxOsd/meshTopology.h>
#include <pxr/imaging/pxOsd/tokens.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace pxr;
using namespace usdcc_npr;

namespace {

constexpr int kSize = 400;  // of the picture, in which a length of 1 is 100 pixels at the middle of the scene
const GfVec3d kLightFrom = GfVec3d(-0.6, 0.7, 0.4).GetNormalized();

// Lengths are pixels of the picture, and the light is the same wherever the camera is.
Frame pictureOf(int size = kSize, bool isParallel = true)
{
    Frame frame = frameOf(size, size, isParallel);
    frame.settings.styles.referenceHeight = 0.0f;
    frame.settings.markLight = kLightFrom;
    return frame;
}

FurEdits tufts(float length = 0.15f)
{
    FurEdits fur;
    fur.fur = SurfaceFur::kTufts;
    fur.length = length;
    return fur;
}

Placement placementOf(const FurEdits& fur, const std::vector<GfMatrix4d>& instances = {GfMatrix4d(1.0)})
{
    Placement placement;
    placement.instances = instances;
    placement.styles = {{}};
    placement.styles[0].fur = fur;
    placement.instanceStyles.assign(instances.size(), 0);
    placement.primId = 7;
    return placement;
}

void addSkin(Scene* scene, const MeshInput& input, const FurEdits& fur,
             const std::vector<GfMatrix4d>& instances = {GfMatrix4d(1.0)}, const std::string& path = "/Skin")
{
    const auto mesh = std::make_shared<Mesh>();
    mesh->build(input);
    scene->setMesh(SdfPath(path), mesh, placementOf(fur, instances));
}

struct Drawn
{
    Strokes strokes;
    TuftStats stats;
    bool isDone = false;

    // Where the tufts of which something is seen start, by their own numbers.
    std::map<uint32_t, GfVec2f> starts() const
    {
        std::map<uint32_t, GfVec2f> all;
        for (const Stroke& stroke : strokes.strokes)
            all.emplace(stroke.brush, strokes.points[stroke.begin].p);
        return all;
    }
    // The mean length and way of the strokes, in pixels.
    double length() const
    {
        double sum = 0.0;
        for (const Stroke& stroke : strokes.strokes)
            sum += double(strokes.points[stroke.end - 1].distance);
        return sum / double(std::max(strokes.strokes.size(), size_t(1)));
    }
    GfVec2f way() const
    {
        GfVec2f sum(0.0f);
        for (const Stroke& stroke : strokes.strokes)
            sum += strokes.points[stroke.end - 1].p - strokes.points[stroke.begin].p;
        return sum / float(std::max(strokes.strokes.size(), size_t(1)));
    }
};

Drawn draw(Scene* scene, const Frame& frame, const std::function<bool()>& cancelled = kGoOn)
{
    Drawn drawn;
    scene->applyEdits();
    if (!scene->commit(frame, kGoOn))
        return drawn;
    StyleTable styles(frame.settings.styles, [](const SdfPath&) { return nullptr; }, double(frame.height));
    drawn.isDone = addTufts(*scene, frame, cancelled, &styles, &drawn.strokes, &drawn.stats);
    return drawn;
}
Drawn draw(const MeshInput& input, const FurEdits& fur, const Frame& frame, const GfMatrix4d& place = GfMatrix4d(1.0))
{
    Scene scene;
    addSkin(&scene, input, fur, {place});
    return draw(&scene, frame);
}

// Which part of the tufts of one picture the other one has too.
double sameOf(const Drawn& one, const Drawn& other)
{
    const std::map<uint32_t, GfVec2f> a = one.starts(), b = other.starts();
    size_t both = 0;
    for (const auto& [key, at] : a)
        both += b.count(key);
    return double(both) / double(std::max(a.size(), size_t(1)));
}
// How far those are from each other that both have.
double farthest(const Drawn& one, const Drawn& other)
{
    const std::map<uint32_t, GfVec2f> a = one.starts(), b = other.starts();
    double most = 0.0;
    for (const auto& [key, at] : a)
        if (const auto found = b.find(key); found != b.end())
            most = std::max(most, double((found->second - at).GetLength()));
    return most;
}
bool isSame(const Drawn& one, const Drawn& other)
{
    bool same = one.strokes.points.size() == other.strokes.points.size() &&
                one.strokes.strokes.size() == other.strokes.strokes.size();
    for (size_t i = 0; same && i < one.strokes.points.size(); ++i)
        same = one.strokes.points[i].p == other.strokes.points[i].p &&
               one.strokes.points[i].width == other.strokes.points[i].width;
    return same;
}
std::string percent(double part) { return std::to_string(int(std::lround(100.0 * part))) + " %"; }
std::string counted(size_t count) { return std::to_string(count); }

// A tuft for where it is needed: at the rim and in the shadow, and hardly any in the light.
void testChosen()
{
    const Frame frame = pictureOf(800);
    const MeshInput skin = ball(96, 1.0);
    const Drawn drawn = draw(skin, tufts(0.02f), frame);
    check(drawn.isDone && drawn.stats.instances == 1 && drawn.stats.tufts > 800 && drawn.stats.strokes <= drawn.stats.tufts &&
              drawn.stats.strokes == drawn.strokes.strokes.size(),
          "there are tufts: " + counted(drawn.stats.tufts) + ", " + counted(drawn.stats.strokes) + " strokes");
    // For each 1000 pixels of the picture, by where they start on the ball, which is 200 pixels large.
    double some[3] = {}, all[3] = {};
    const auto whereOf = [](double x, double y) {
        const double across = x * x + y * y;
        if (across >= 1.0)
            return -1;
        const GfVec3d normal(x, y, std::sqrt(1.0 - across));
        const double lit = GfDot(normal, kLightFrom);
        return normal[2] < 0.3 ? 0 : normal[2] > 0.55 && lit < -0.1 ? 1 : normal[2] > 0.55 && lit > 0.8 ? 2 : -1;
    };
    for (int y = 0; y < 800; ++y)
        for (int x = 0; x < 800; ++x)
            if (const int where = whereOf((x + 0.5 - 400) / 200, (y + 0.5 - 400) / 200); where >= 0)
                all[where] += 0.001;
    for (const auto& [key, at] : drawn.starts())
        if (const int where = whereOf((double(at[0]) - 400) / 200, (double(at[1]) - 400) / 200); where >= 0)
            ++some[where];
    const double rim = some[0] / all[0], shadow = some[1] / all[1], light = some[2] / all[2];
    check(rim > 8.0 * light && shadow > 8.0 * light && light > 0.0,
          "more at the rim and in the shadow than in the light: " + text(rim) + ", " + text(shadow) + ", " + text(light));
    // 6 pixels from one to the next are 28 on that many pixels.
    check(rim > 20.0 && shadow > 12.0 && shadow < 28.0, "as many as the spacing says");
    check(isSame(drawn, draw(skin, tufts(0.02f), frame)), "the same picture twice");

    FurEdits rimOnly = tufts(0.02f);
    rimOnly.shadow = 0.0f;
    const Drawn around = draw(skin, rimOnly, frame);
    size_t inside = 0;
    for (const auto& [key, at] : around.starts())
        inside += (at - GfVec2f(400, 400)).GetLength() < 150.0f;
    check(around.stats.tufts < drawn.stats.tufts * 3 / 4 && inside == 0 && around.stats.tufts > 400,
          "without the shadow only those at the rim stay: " + counted(around.stats.tufts) + ", " + counted(inside) + " inside");

    FurEdits apart = tufts(0.02f);
    apart.spacing = 12.0f;
    const size_t few = draw(skin, apart, frame).stats.tufts;
    check(isNear(double(few), 0.25 * double(drawn.stats.tufts), 0.05 * double(drawn.stats.tufts)),
          "a quarter with twice the spacing: " + counted(few));

    FurEdits none = tufts();
    none.fur = SurfaceFur::kNone;
    check(draw(skin, none, frame).stats.instances == 0 && draw(skin, FurEdits(), frame).stats.instances == 0,
          "none where nothing asks for it");
    std::atomic<int> asked{0};
    Scene scene;
    addSkin(&scene, skin, tufts());
    check(!draw(&scene, frame, [&] { return ++asked > 0; }).isDone, "it stops when it is cancelled");

    // Something else throws a shadow on what is in the light.
    Scene shaded;
    addSkin(&shaded, sheet(1.0f), tufts(0.02f));
    const size_t lit = draw(&shaded, frame).stats.tufts;
    MeshInput cover = sheet(4.0f);
    for (GfVec3f& p : cover.points)
        p += GfVec3f(kLightFrom * 12.0);
    addMesh(&shaded, "/Cover", cover);
    const size_t dark = draw(&shaded, frame).stats.tufts;
    check(dark > 2 * lit, "more in the shadow of something else: " + counted(dark) + " for " + counted(lit));
}

// How many there are goes by the size in the picture, and not by the mesh.
void testCount()
{
    const Frame frame = pictureOf(600);
    const size_t coarse = draw(ball(40, 1.0), tufts(), frame).stats.tufts, fine = draw(ball(200, 1.0), tufts(), frame).stats.tufts;
    check(isNear(double(coarse), double(fine), 0.1 * double(fine)) && fine > 500,
          "as many on a coarse mesh: " + counted(coarse) + " and " + counted(fine));
    const size_t large = draw(ball(96, 1.0), tufts(), pictureOf(1200)).stats.tufts;
    check(isNear(double(large), 4.0 * double(fine), 0.4 * double(fine)), "four times as many at twice the size: " + counted(large));
    // The same ball in other units.
    const size_t tiny = draw(ball(96, 0.001), tufts(0.0001f), frame, GfMatrix4d().SetScale(1000.0)).stats.tufts;
    check(isNear(double(tiny), double(fine), 0.1 * double(fine)), "whatever the unit is: " + counted(tiny));
    const size_t flat = draw(ball(96, 1.0), tufts(), frame, GfMatrix4d().SetScale(GfVec3d(1, 0.25, 1))).stats.tufts;
    // It has 0.57 of the surface, and more of that is at the rim.
    check(flat > fine / 2 && flat < fine * 9 / 10, "fewer on one that is pressed flat: " + counted(flat));

    // A wide ground, from just above it to far away: the camera is on it, and no place is too close for that.
    Frame low = frameOf(600, 600, false);
    low.settings.styles.referenceHeight = 0.0f;
    low.settings.markLight = kLightFrom;
    low.view = GfMatrix4d().SetLookAt(GfVec3d(0, 0, 0.5), GfVec3d(0, 50, 0), GfVec3d(0, 0, 1));
    const auto start = std::chrono::steady_clock::now();
    const Drawn ground = draw(sheet(1000.0f), tufts(0.05f), low);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    check(ground.isDone && ground.stats.tufts > 100 && ground.stats.tufts < 60000 && seconds < 10.0,
          "a ground around the camera: " + counted(ground.stats.tufts) + " in " + text(seconds) + " s");
}

// Places stay where they are on the object.
void testStable()
{
    const Frame frame = pictureOf();
    const MeshInput skin = ball(96, 1.0);
    const Drawn first = draw(skin, tufts(), frame);
    const Drawn turned = draw(skin, tufts(), frame, GfMatrix4d().SetRotate(GfRotation(GfVec3d(0, 1, 0), 2.0)));
    check(sameOf(first, turned) > 0.85 && sameOf(first, turned) < 1.0, "2 degrees on: " + percent(sameOf(first, turned)));
    // 2 degrees are 3.5 pixels at most.
    check(farthest(first, turned) < 12.0, "and no place jumps: " + text(farthest(first, turned)) + " pixels");

    // Closer by a little more each time: all that were there stay, and others come in between.
    Drawn before = first;
    double least = 1.0;
    for (const int size : {440, 500, 620, 800, 1300})
    {
        const Drawn closer = draw(skin, tufts(), pictureOf(size));
        least = std::min(least, sameOf(before, closer));
        check(closer.stats.tufts > before.stats.tufts, counted(closer.stats.tufts) + " at " + std::to_string(size) + " pixels");
        before = closer;
    }
    check(least > 0.98, "what is there stays when the camera comes closer: " + percent(least));

    // Other triangles for the same ball, as a curved surface gets.
    const auto round = [&](float tolerance) {
        Scene scene;
        const auto mesh = std::make_shared<Mesh>();
        mesh->setSurface(std::make_shared<RoundShape>(RoundShape::Kind::kSphere, 2, 2.0, 1.0, 1.0));
        scene.setMesh(SdfPath("/Skin"), mesh, placementOf(tufts()));
        Frame other = frame;
        other.settings.curveTolerance = tolerance;
        const Drawn drawn = draw(&scene, other);
        return std::make_pair(drawn, mesh->triangles().size());
    };
    const auto [coarse, few] = round(0.5f);
    const auto [fine, many] = round(0.02f);
    check(many > 4 * few && sameOf(coarse, fine) > 0.9 && farthest(coarse, fine) < 2.0,
          counted(few) + " and " + counted(many) + " triangles: " + percent(sameOf(coarse, fine)) + " at the same place, " +
              text(farthest(coarse, fine)) + " pixels off at most");
}

// A mesh that changes its shape takes them with it.
void testBend()
{
    const Frame frame = pictureOf();
    const MeshInput straight = ball(64, 1.0);
    const GfMatrix4d turn = GfMatrix4d().SetRotate(GfRotation(GfVec3d(1, 2, 0.5), 70.0)) * GfMatrix4d().SetTranslate(GfVec3d(0.3, 0.1, 0));
    MeshInput posed = straight;
    posed.rest = posed.points;
    for (GfVec3f& p : posed.points)
        p = GfVec3f(turn.Transform(GfVec3d(p)));
    // Its points do what the matrix does, so the picture is the same.
    const Drawn byMatrix = draw(straight, tufts(), frame, turn), byPoints = draw(posed, tufts(), frame);
    check(sameOf(byMatrix, byPoints) > 0.99 && sameOf(byPoints, byMatrix) > 0.99 && farthest(byMatrix, byPoints) < 0.1,
          "turned by its points as by a matrix: " + percent(sameOf(byMatrix, byPoints)));
    check(isNear(byMatrix.way()[0], byPoints.way()[0], 0.1) && isNear(byMatrix.way()[1], byPoints.way()[1], 0.1),
          "and combed the same way");
    posed.rest = {};
    const double off = farthest(byMatrix, draw(posed, tufts(), frame));
    check(off > 20.0, "which it is not without its shape at rest: " + text(off) + " pixels off");
}

// What a tuft looks like.
void testShape()
{
    const Frame frame = pictureOf(800);  // a length of 1 is 200 pixels
    const MeshInput skin = sheet(1.0f);
    FurEdits fur = tufts(0.2f);
    fur.lift = 0.0f;
    fur.direction = GfVec3f(1, 0, 0);
    const Drawn flat = draw(skin, fur, frame);
    check(isNear(flat.length(), 40.0, 4.0) && flat.way()[0] > 35.0f && std::abs(flat.way()[1]) < 4.0f,
          "as long as the fur, the way it is combed: " + text(flat.length()) + " pixels");
    float root = 0.0f, tip = 0.0f;
    for (const Stroke& stroke : flat.strokes.strokes)
    {
        root = std::max(root, flat.strokes.points[stroke.begin].width);
        tip = std::max(tip, flat.strokes.points[stroke.end - 1].width);
    }
    check(root > 1.0f && tip < 0.5f * root, "thin at its end: " + text(root) + " to " + text(tip));
    fur.lift = 1.0f;
    fur.direction = GfVec3f(0, 0, 1);
    check(draw(skin, fur, frame).length() < 10.0, "one that stands up is short from above");
    fur.length = 0.0f;
    fur.lift = 0.0f;
    fur.direction = GfVec3f(0, -1, 0);
    const Drawn least = draw(skin, fur, frame);
    check(isNear(least.length(), 9.0, 1.5) && least.way()[1] < -7.0f, "no length is a short stroke: " + text(least.length()));

    // What the points say goes before that.
    MeshInput said = sheet(1.0f);
    said.fur.directions = {GfVec3f(0, 1, 0), GfVec3f(0, 1, 0), GfVec3f(0, 1, 0), GfVec3f(0, 1, 0)};
    said.fur.shapes = {GfVec3f(0.1f, 0, 0), GfVec3f(0.1f, 0, 0), GfVec3f(0.1f, 0, 0), GfVec3f(0.1f, 0, 0)};
    const Drawn ofFur = draw(said, fur, frame);
    check(ofFur.way()[1] > 7.0f && isNear(ofFur.length(), 9.0, 1.5), "the direction of the points: " + text(ofFur.way()[1]));
    said.fur.hasLength = true;
    check(isNear(draw(said, fur, frame).length(), 20.0, 2.0), "and their length, if they have one");
    fur.lift = 1.0f;
    const double up = draw(said, fur, frame).length();
    said.fur.hasLift = true;
    check(draw(said, fur, frame).length() > up + 1.0, "and their lift");
    // The left half is bare.
    for (const size_t i : {size_t(0), size_t(3)})
        said.fur.shapes[i] = GfVec3f(-0.1f, 0, 0);
    size_t left = 0, right = 0;
    for (const auto& [key, at] : draw(said, fur, frame).starts())
        ++(at[0] < 399.0f ? left : right);
    check(left == 0 && right > 10, "none where the length is 0: " + counted(left) + " and " + counted(right));
}

// A surface that is refined has what its cage says.
void testRefined()
{
    MeshInput cage;
    VtIntArray counts, indices;
    constexpr int kSide = 4;
    for (int y = 0; y <= kSide; ++y)
        for (int x = 0; x <= kSide; ++x)
        {
            const float u = float(x) / kSide * 2.0f - 1.0f, v = float(y) / kSide * 2.0f - 1.0f;
            cage.points.push_back(GfVec3f(u, v, 0.4f * (1.0f - u * u) * (1.0f - v * v)));
            cage.fur.directions.push_back(GfVec3f(1, 0, 0));
            cage.fur.shapes.push_back(GfVec3f(0.1f * u, 0.0f, 0.0f));
        }
    cage.fur.hasLength = cage.fur.hasLift = true;
    for (int y = 0; y < kSide; ++y)
        for (int x = 0; x < kSide; ++x)
        {
            const int a = y * (kSide + 1) + x;
            const int face = y * kSide + x;
            counts.push_back(4);
            for (const int i : {a, a + 1, a + kSide + 2, a + kSide + 1})
                indices.push_back(i);
            cage.triangles.push_back(GfVec3i(a, a + 1, a + kSide + 2));
            cage.triangles.push_back(GfVec3i(a, a + kSide + 2, a + kSide + 1));
            cage.triangleFaces.insert(cage.triangleFaces.end(), {face, face});
        }
    cage.smooth = true;
    const PxOsdMeshTopology topology(PxOsdOpenSubdivTokens->catmullClark, PxOsdOpenSubdivTokens->rightHanded, counts, indices);
    const auto at = [&](float tolerance, size_t* triangles) {
        Scene scene;
        const auto mesh = std::make_shared<Mesh>();
        mesh->setSurface(std::make_shared<Subdivision>(SubdivisionTopology::create(topology, cage), cage));
        FurEdits fur = tufts();
        fur.shadow = 4.0f;  // so that there are some in the light as well
        fur.spacing = 3.0f;
        scene.setMesh(SdfPath("/Skin"), mesh, placementOf(fur));
        Frame frame = pictureOf(800);
        frame.settings.curveTolerance = tolerance;
        const Drawn drawn = draw(&scene, frame);
        *triangles = mesh->triangles().size();
        return drawn;
    };
    size_t few = 0, many = 0;
    const Drawn coarse = at(1.0f, &few), fine = at(0.01f, &many);
    check(many > few && sameOf(coarse, fine) > 0.9 && coarse.stats.tufts > 50,
          counted(few) + " and " + counted(many) + " triangles, and " + percent(sameOf(coarse, fine)) + " of " +
              counted(coarse.stats.tufts) + " tufts the same");
    size_t left = 0;
    for (const auto& [key, place] : fine.starts())
        left += place[0] < 399.0f;
    check(left == 0 && fine.way()[0] > 8.0f && std::abs(fine.way()[1]) < 2.0f, "with the fur of its points in between");
}

// Surfaces hide them, and the skin has no lines of its own.
void testSkin()
{
    Scene scene;
    addSkin(&scene, ball(64, 1.0), tufts());
    const Frame frame = pictureOf();
    const size_t all = draw(&scene, frame).stats.strokes;
    addMesh(&scene, "/Before", quad({0, -3, 2}, {3, -3, 2}, {3, 3, 2}, {0, 3, 2}), {GfMatrix4d(1.0)}, false);
    const Drawn half = draw(&scene, frame);
    size_t right = 0;
    for (const StrokePoint& point : half.strokes.points)
        right += point.p[0] > 201.0f;
    check(right == 0 && half.stats.strokes > all / 4 && half.stats.strokes < all * 3 / 4,
          "what is before them hides them: " + counted(half.stats.strokes) + " of " + counted(all));
    scene.removeMesh(SdfPath("/Before"));

    const auto paths = [&](const FurEdits& fur) {
        addSkin(&scene, ball(64, 1.0), fur);
        scene.applyEdits();
        std::string svg;
        renderSvg(scene, frame, kGoOn, &svg);
        size_t count = 0;
        for (size_t at = svg.find("<path"); at != std::string::npos; at = svg.find("<path", at + 1))
            ++count;
        return count;
    };
    FurEdits kept = tufts();
    kept.hasSkin = true;
    const size_t bare = paths(FurEdits()), furred = paths(tufts()), both = paths(kept);
    check(bare > 0 && furred > 50 && both == furred + bare,
          "the lines of the skin are gone, unless it keeps them: " + counted(furred) + " and " + counted(both));
}

// Each instance has its own.
void testInstances()
{
    Scene scene;
    const GfMatrix4d small = GfMatrix4d().SetScale(0.5);
    addSkin(&scene, ball(64, 1.0), tufts(),
            {small * GfMatrix4d().SetTranslate(GfVec3d(-1, 0, 0)), small * GfMatrix4d().SetTranslate(GfVec3d(1, 0, 0))});
    const Drawn drawn = draw(&scene, pictureOf(800));
    std::set<int> prims;
    size_t each[2] = {0, 0};
    std::set<uint32_t> keys[2];
    for (const Stroke& stroke : drawn.strokes.strokes)
    {
        const StrokePoint& point = drawn.strokes.points[stroke.begin];
        prims.insert(point.primId);
        const int side = point.p[0] < 400.0f ? 0 : 1;
        if (point.instanceId == side)
            ++each[side];
        keys[side].insert(stroke.brush);
    }
    check(drawn.stats.instances == 2 && prims == std::set<int>{7} && each[0] + each[1] == drawn.strokes.strokes.size(),
          "each has strokes with its number");
    size_t both = 0;
    for (const uint32_t key : keys[0])
        both += keys[1].count(key);
    check(both * 10 < keys[0].size() && isNear(double(each[0]), double(each[1]), 0.15 * double(each[0])),
          "as many of them, and not the same: " + counted(each[0]) + " and " + counted(each[1]));
    // A mirrored one is combed as the mirror shows it, and has its fur outside.
    FurEdits fur = tufts(0.1f);
    fur.direction = GfVec3f(1, 0, 0);
    const Drawn one = draw(ball(64, 1.0), fur, pictureOf()),
                other = draw(ball(64, 1.0), fur, pictureOf(), GfMatrix4d().SetScale(GfVec3d(-1, 1, 1)));
    check(one.way()[0] > 3.0f && other.way()[0] < -3.0f && isNear(double(one.stats.tufts), double(other.stats.tufts), 0.3 * double(one.stats.tufts)),
          "a mirrored one: " + text(one.way()[0]) + " and " + text(other.way()[0]));
}

// One thread finds what many do.
void testThreads()
{
    const Frame frame = pictureOf(800, false);
    const Drawn many = draw(ball(200, 1.0), tufts(), frame);
    WorkSetConcurrencyLimit(1);
    check(isSame(many, draw(ball(200, 1.0), tufts(), frame)) && many.stats.tufts > 500, "the same picture from one thread");
}

// What is painted of a red ball, with the brush that `/Brush` is, if there is one.
struct Painted
{
    Drawn drawn;
    bool isArea = true;  // whether all of it is paint under the lines

    size_t whole() const { return drawn.stats.strokes; }
    // The widest place of a stroke, and the length of the longest, in pixels.
    double widest() const
    {
        float most = 0.0f;
        for (const StrokePoint& point : drawn.strokes.points)
            most = std::max(most, point.width);
        return double(most);
    }
    double longest() const
    {
        float most = 0.0f;
        for (const StrokePoint& point : drawn.strokes.points)
            most = std::max(most, point.distance);
        return double(most);
    }
};

const GfVec3f kCoat(0.6f, 0.1f, 0.05f);

// `skin` is in place of the ball, and `more` adds what else there is.
Painted paintOf(const FurEdits& fur, const Frame& frame, const StyleEdits* brush = nullptr,
                const GfMatrix4d& place = GfMatrix4d(1.0), const MeshInput* skin = nullptr,
                const std::function<void(Scene*)>& more = {})
{
    Scene scene;
    ColorMaterial coat;
    coat.color = kCoat;
    coat.key = "coat";
    scene.setColorMaterial(SdfPath("/Coat"), coat);
    const auto mesh = std::make_shared<Mesh>();
    mesh->build(skin ? *skin : ball(96, 1.0));
    Placement placement = placementOf(fur, {place});
    placement.mirror.material = SdfPath("/Coat");
    scene.setMesh(SdfPath("/Skin"), mesh, placement);
    scene.applyEdits();
    if (more)
        more(&scene);
    Painted painted;
    if (!scene.commit(frame, kGoOn))
        return painted;
    StyleTable styles(
        frame.settings.styles, [&](const SdfPath& path) { return path == SdfPath("/Brush") ? brush : nullptr; },
        double(frame.height));
    painted.drawn.isDone = addTufts(scene, frame, kGoOn, &styles, &painted.drawn.strokes, &painted.drawn.stats);
    for (const Stroke& stroke : painted.drawn.strokes.strokes)
        painted.isArea = painted.isArea && styles.isArea(stroke.style) && stroke.isFilling;
    return painted;
}

FurEdits paint(float length = 0.1f)
{
    FurEdits fur;
    fur.fur = SurfaceFur::kPaint;
    fur.length = length;
    return fur;
}

// Painted fur: strokes of a brush all over the skin, in its color and its light, the farthest first.
void testPaint()
{
    const Frame frame = pictureOf(800);
    const Painted usual = paintOf(paint(), frame);
    const Strokes& strokes = usual.drawn.strokes;
    check(usual.drawn.isDone && usual.drawn.stats.instances == 1 && usual.whole() > 500 && usual.isArea &&
              strokes.strokes.size() > 2 * usual.whole() && strokes.strokes.size() <= 3 * usual.whole(),
          "paint under the lines, in pieces: " + counted(usual.whole()) + " strokes, " + counted(strokes.strokes.size()) +
              " pieces");

    // For each 1000 pixels of the picture, by where they start on the ball, which is 200 pixels large: at its rim, in
    // its shadow and in its light.
    double some[3] = {}, all[3] = {}, tone[3] = {};
    const auto whereOf = [](double x, double y) {
        const double across = x * x + y * y;
        if (across >= 1.0)
            return -1;
        const GfVec3d normal(x, y, std::sqrt(1.0 - across));
        const double lit = GfDot(normal, kLightFrom);
        return normal[2] < 0.3 ? 0 : normal[2] > 0.55 && lit < -0.1 ? 1 : normal[2] > 0.55 && lit > 0.8 ? 2 : -1;
    };
    for (int y = 0; y < 800; ++y)
        for (int x = 0; x < 800; ++x)
            if (const int where = whereOf((x + 0.5 - 400) / 200, (y + 0.5 - 400) / 200); where >= 0)
                all[where] += 0.001;
    std::set<uint32_t> seen;
    bool isRed = true, isFarFirst = true;
    float before = 1e30f;
    for (const Stroke& stroke : strokes.strokes)
    {
        float depth = 0.0f;
        for (size_t i = stroke.begin; i < stroke.end; ++i)
            depth += strokes.points[i].depth / float(stroke.end - stroke.begin);
        isFarFirst = isFarFirst && depth <= before;
        before = depth;
        isRed = isRed && stroke.color && (*stroke.color)[0] > 2.0f * (*stroke.color)[1] && stroke.mixColor;
        const GfVec2f& at = strokes.points[stroke.begin].p;
        const int where = whereOf((double(at[0]) - 400) / 200, (double(at[1]) - 400) / 200);
        if (where < 0 || !stroke.color || stroke.ends[0] == kEndCut || !seen.insert(stroke.brush).second)
            continue;
        ++some[where];
        tone[where] += double((*stroke.color)[0]);
    }
    const double rim = some[0] / all[0], shadow = some[1] / all[1], light = some[2] / all[2];
    check(light > 0.5 * shadow && shadow > 0.5 * light && rim > 0.0 && light > 2.0,
          "as many in the light as in the shadow: " + text(rim) + ", " + text(shadow) + ", " + text(light));
    check(isRed, "in the color of the skin");
    check(tone[2] / some[2] > 2.0 * tone[1] / some[1],
          "and in its light: " + text(tone[1] / some[1]) + " in the shadow, " + text(tone[2] / some[2]) + " in the light");
    check(isFarFirst, "what is farther away is laid first");
    check(isSame(usual.drawn, paintOf(paint(), frame).drawn), "the same picture twice");
    const Painted turned = paintOf(paint(), frame, nullptr, GfMatrix4d().SetRotate(GfRotation(GfVec3d(0, 1, 0), 2.0)));
    check(sameOf(usual.drawn, turned.drawn) > 0.95, "2 degrees on: " + percent(sameOf(usual.drawn, turned.drawn)));

    // How many there are: so many that they cover the skin a few times, so wider ones are fewer.
    FurEdits more = paint(), wider = paint();
    more.cover = 2.0f * kUsualFurCover;
    wider.width = 2.0f * kUsualFurWidth;
    const double twice = double(paintOf(more, frame).whole()) / double(usual.whole());
    const double half = double(paintOf(wider, frame).whole()) / double(usual.whole());
    check(twice > 1.6 && twice < 2.4 && half > 0.4 && half < 0.65,
          "twice the cover is " + text(twice) + " times as many, and twice the width " + text(half));
    const double wide = usual.widest(), wideTwice = paintOf(wider, frame).widest();
    check(wide > 7.0 && wide < 11.0 && wideTwice > 1.8 * wide, "as wide as asked: " + text(wide) + " and " + text(wideTwice));

    // Long fur is leaves, unless something says how wide a stroke gets: 0.1 are 20 pixels here.
    FurEdits longFur = paint(0.5f), locks = longFur;
    locks.widest = 0.1f;
    const Painted leaves = paintOf(longFur, frame), narrow = paintOf(locks, frame);
    check(leaves.widest() > 35.0 && narrow.widest() > 15.0 && narrow.widest() <= 20.01 && narrow.whole() > 2 * leaves.whole(),
          "no wider than that: " + text(leaves.widest()) + " and " + text(narrow.widest()) + " pixels, " +
              counted(leaves.whole()) + " and " + counted(narrow.whole()) + " strokes");
    // However short it is, a stroke is long enough for a brush.
    const Painted bare = paintOf(paint(0.0f), frame);
    check(bare.whole() > usual.whole() && bare.longest() > 12.0 && bare.longest() < 21.0,
          "fur without a length is 16 pixels long: " + text(bare.longest()));

    // The brush of a style: its medium and its color, in place of that of the skin, but not its width.
    StyleEdits brush;
    brush.color = GfVec3f(0.05f, 0.1f, 0.6f);
    brush.width = 40.0f;
    brush.medium = Medium::kPastel;
    FurEdits own = paint();
    own.style = SdfPath("/Brush");
    const Painted blue = paintOf(own, frame, &brush);
    bool isBlue = !blue.drawn.strokes.strokes.empty();
    for (const Stroke& stroke : blue.drawn.strokes.strokes)
        isBlue = isBlue && stroke.color && (*stroke.color)[2] > 2.0f * (*stroke.color)[0];
    check(isBlue && blue.isArea && blue.whole() == usual.whole() && isNear(blue.widest(), wide, 1e-3),
          "the color of its style, and not its width");
    brush.show = false;
    check(paintOf(own, frame, &brush).drawn.stats.instances == 0, "none if its style shows nothing");
}

// What an artist says about painted fur: how much its strokes differ, the shadows on it, and what lies before it.
void testPaintLook()
{
    const Frame frame = pictureOf(800);
    const MeshInput flat = sheet(1.0f);
    const auto place = GfMatrix4d(1.0);
    // The red of the strokes on a sheet, all of which has the same light: the least, the most and the mean of it.
    struct Reds
    {
        double least = 1e30, most = 0.0, mean = 0.0;
        std::vector<double> each;
    };
    const auto redsOf = [&](const FurEdits& fur, const MeshInput* cover = nullptr) {
        const Painted painted = paintOf(fur, frame, nullptr, place, &flat, [&](Scene* scene) {
            if (cover)
                addMesh(scene, "/Cover", *cover);
        });
        Reds reds;
        for (const Stroke& stroke : painted.drawn.strokes.strokes)
            if (stroke.color)
                reds.each.push_back(double((*stroke.color)[0]));
        for (const double red : reds.each)
        {
            reds.least = std::min(reds.least, red);
            reds.most = std::max(reds.most, red);
            reds.mean += red / double(reds.each.size());
        }
        return reds;
    };
    const auto with = [](std::optional<float> FurEdits::* what, float value, FurEdits fur = paint()) {
        fur.*what = value;
        return fur;
    };

    // How much one differs from the next.
    const Reds same = redsOf(with(&FurEdits::variety, 0.0f)), usual = redsOf(paint()), varied = redsOf(with(&FurEdits::variety, 2.0f));
    const double none = same.most - same.least, some = usual.most - usual.least, much = varied.most - varied.least;
    check(same.each.size() > 500 && none < 1e-5 && some > 0.02 && much > 1.5 * some,
          "as much variety as asked: " + text(none) + ", " + text(some) + " and " + text(much));

    // Something that throws a shadow on all of the sheet, and how dark that is.
    const FurEdits plain = with(&FurEdits::variety, 0.0f);
    MeshInput cover = sheet(4.0f);
    for (GfVec3f& p : cover.points)
        p += GfVec3f(kLightFrom * 12.0);
    const double lit = same.mean, dark = redsOf(plain, &cover).mean, free = redsOf(with(&FurEdits::shade, 0.0f, plain), &cover).mean,
                 pale = redsOf(with(&FurEdits::shade, 0.5f, plain), &cover).mean;
    check(dark < 0.6 * lit && isNear(free, lit, 0.01 * lit) && pale > 1.1 * dark && pale < 0.95 * lit,
          "as dark as asked in the shadow of something: " + text(lit) + " in the light, then " + text(dark) + ", " + text(pale) +
              " and " + text(free));

    // The same over half of the sheet: the strokes at its border are between the two, and more of them if it is softer.
    MeshInput half = cover;
    for (GfVec3f& p : half.points)
        p += GfVec3f(4.0f, 0.0f, 0.0f);
    const auto between = [&](float soft) {
        const Reds reds = redsOf(with(&FurEdits::soft, soft, plain), &half);
        size_t count = 0;
        for (const double red : reds.each)
            count += red > dark + 0.1 * (lit - dark) && red < lit - 0.1 * (lit - dark);
        return count;
    };
    const size_t hard = between(0.0f), soft = between(1.0f), softer = between(4.0f);
    check(hard == 0 && soft > 10 && softer > 2 * soft,
          "a soft border of that shadow: " + counted(hard) + ", " + counted(soft) + " and " + counted(softer) + " strokes in between");

    // Something small before the ball: a stroke does not lie over it with more of its width than it may. The square is
    // 60 pixels large, in the middle of the picture.
    size_t whole = 0;
    const auto over = [&](std::optional<float> overlap, float width = kUsualFurWidth) {
        FurEdits fur = paint();
        fur.overlap = overlap;
        fur.width = width;
        const Painted painted =
            paintOf(fur, frame, nullptr, place, nullptr, [](Scene* scene) { addMesh(scene, "/Patch", sheet(0.15f, 1.5f)); });
        whole = painted.whole();
        const Strokes& strokes = painted.drawn.strokes;
        size_t inside = 0;
        for (const Stroke& stroke : strokes.strokes)
            for (size_t i = stroke.begin; i < stroke.end; ++i)
            {
                const GfVec2f along = strokes.points[std::min(i + 1, stroke.end - 1)].p - strokes.points[std::max(i, stroke.begin + 1) - 1].p;
                const float length = along.GetLength();
                if (!(length > 0.0f))
                    continue;
                const GfVec2f side = GfVec2f(-along[1], along[0]) * (0.5f * strokes.points[i].width / length);
                // Across all of its width, as a wide one has room for the square between its middle and its border.
                for (int part = -4; part <= 4; ++part)
                {
                    const GfVec2f border = strokes.points[i].p + side * (float(part) / 4.0f);
                    // Two pixels in, as a stroke is asked only every few pixels.
                    inside += part != 0 && std::abs(border[0] - 400.0f) < 28.0f && std::abs(border[1] - 400.0f) < 28.0f;
                }
            }
        return inside;
    };
    const size_t middle = over(1.0f), all = whole, stopped = over(0.0f), fewer = whole, byItself = over(std::nullopt);
    check(middle > 10 && stopped == 0 && byItself == 0 && fewer > all * 9 / 10,
          "none lies over something small before it: " + counted(middle) + " places of strokes on it if only the middle is asked, " +
              counted(stopped) + " if all of the width is, and " + counted(byItself) + " by itself");
    // Strokes that are wider than the square is.
    const size_t wideOver = over(1.0f, 2.0f), wideStopped = over(0.0f, 2.0f);
    check(wideOver > 10 && wideStopped == 0,
          "nor does a wide one: " + counted(wideOver) + " places on it, and " + counted(wideStopped) + " if none may be");
    // Its own skin is not in its way.
    check(isSame(paintOf(with(&FurEdits::overlap, 0.0f), frame).drawn, paintOf(with(&FurEdits::overlap, 1.0f), frame).drawn),
          "and a skin alone is painted as before");
}

// How long it takes on a ball in a picture 1000 high. Not a test: `tufts_test time 400`.
void tellTime(int around)
{
    Scene scene;
    const MeshInput skin = ball(around, 1.0);
    addSkin(&scene, skin, tufts());
    draw(&scene, pictureOf(1000, false));
    const auto start = std::chrono::steady_clock::now();
    const Drawn drawn = draw(&scene, pictureOf(1000, false));
    std::printf("%zu triangles: %zu tufts, %zu strokes, in %.3f s\n", skin.triangles.size(), drawn.stats.tufts,
                drawn.stats.strokes, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
}

}  // namespace

int main(int argc, char** argv)
{
    const std::string which = argc > 1 ? argv[1] : "";
    const std::map<std::string, void (*)()> cases = {
        {"chosen", testChosen}, {"count", testCount},         {"stable", testStable}, {"bend", testBend},      {"shape", testShape},
        {"refined", testRefined}, {"skin", testSkin}, {"instances", testInstances}, {"threads", testThreads}, {"paint", testPaint},
        {"paint_look", testPaintLook}};
    if (which == "time")
    {
        tellTime(argc > 2 ? std::atoi(argv[2]) : 400);
        return 0;
    }
    const auto found = cases.find(which);
    if (found == cases.end())
    {
        std::printf("no case '%s'\n", which.c_str());
        return 2;
    }
    found->second();
    return failures ? 1 : 0;
}
