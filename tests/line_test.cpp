// Renders small scenes with usdcc NPR through UsdImagingGL and checks the lines, the color, the
// depth, the ids, picking, instances and edits.
#include "viewport.h"

#include <pxr/base/gf/quath.h>
#include <pxr/usd/usdGeom/cube.h>
#include <pxr/usd/usdGeom/imageable.h>
#include <pxr/usd/usdGeom/pointInstancer.h>
#include <pxr/usd/usdGeom/sphere.h>

#include <filesystem>
#include <functional>
#include <map>
#include <set>

namespace {

void testCube(const std::string& scenes)
{
    std::printf("-- cube\n");
    UsdStageRefPtr stage = UsdStage::Open(scenes + "/cube.usda");
    Viewport viewport(stage, SdfPath("/World/Camera"));
    const Result solid = viewport.render();
    check(solid.segments == 9, "nine edges of a cube are visible: " + std::to_string(solid.segments));

    bool transparent = true, premultiplied = true, idsMatch = true, depthInRange = true;
    std::set<int> faces;
    for (size_t p = 0; p < solid.primId.size(); ++p)
    {
        const float* c = &solid.color[p * 4];
        const bool line = solid.primId[p] >= 0;
        if (!line && solid.depth[p] != 1.0f)
            idsMatch = false;
        if (line && (solid.instanceId[p] != 0 || solid.elementId[p] < 0 || c[3] <= 0.0f))
            idsMatch = false;
        if (line && !(solid.depth[p] > 0.0f && solid.depth[p] < 1.0f))
            depthInRange = false;
        if (line)
            faces.insert(solid.elementId[p]);
        if (c[0] != 0.0f || c[1] != 0.0f || c[2] != 0.0f)
            premultiplied = false;  // the line is black
    }
    transparent = solid.color[at(2, 2) * 4 + 3] == 0.0f && solid.color[at(kSize / 2, kSize / 2) * 4 + 3] == 0.0f;
    check(solid.linePixels() > 300, "draws lines");
    check(transparent, "transparent beside the cube and on its faces");
    check(premultiplied, "a black line has no color in it");
    check(idsMatch, "ids and depth are on line pixels only");
    check(depthInRange, "depth is between the clipping planes");
    check(faces.size() == 3, "lines are named after the three faces in view: " + std::to_string(faces.size()));

    const Result again = viewport.render();
    check(again.color == solid.color && again.primId == solid.primId, "the same picture twice");

    viewport.set("npr:hideOccluded", VtValue(false));
    check(viewport.render().segments == 12, "all twelve edges without hidden line removal");
    viewport.set("npr:hideOccluded", VtValue(true));
    viewport.set("npr:color", VtValue(GfVec3f(1.0f, 0.0f, 0.0f)));
    viewport.set("npr:width", VtValue(5.0f));
    const Result red = viewport.render();
    bool redPremultiplied = true;
    for (size_t p = 0; p < red.primId.size(); ++p)
        redPremultiplied &= std::abs(red.color[p * 4] - red.color[p * 4 + 3]) < 1e-3f;
    check(redPremultiplied && red.linePixels() > 2 * solid.linePixels(), "color and width take effect");
}

void testGeometry()
{
    std::printf("-- depth, position and coverage\n");
    UsdStageRefPtr stage = newStage();
    addPanel(stage, "/Panel", 2.0f, 0.0f);
    Viewport viewport(stage, SdfPath("/Camera"));
    const Result result = viewport.render();
    // The panel's left border is at x = 60 pixels, 10 of the 1 to 21 units away.
    const size_t border = at(60, 100);
    check(result.primId[border] >= 0, "a border is where it projects to");
    // A pixel is a 20th of a unit, and lines are lifted by four of them.
    check(std::abs(result.depth[border] - (0.45f - 0.2f / 20.0f)) < 1e-4f,
          "its depth is right: " + std::to_string(result.depth[border]));
    float coverage = 0.0f;
    for (int x = 50; x < 70; ++x)
        coverage += result.color[at(x, 100) * 4 + 3];
    check(std::abs(coverage - 1.5f) < 0.02f, "1.5 pixels of ink across the line: " + std::to_string(coverage));
    check(result.primId[at(100, 100)] < 0, "a flat edge is no line");
}

void testAuthoredEdges()
{
    std::printf("-- authored edges\n");
    UsdStageRefPtr stage = newStage();
    UsdGeomMesh panel = addPanel(stage, "/Panel", 2.0f, 0.0f);
    Viewport viewport(stage, SdfPath("/Camera"));
    const int plain = viewport.render().segments;
    setPairs(panel, "npr:forcedEdges", {4, 1});
    const Result forced = viewport.render();
    check(forced.segments == plain + 1 && forced.primId[at(100, 100)] >= 0, "a forced edge appears after an edit");
    setPairs(panel, "npr:suppressedEdges", {0, 3, 1, 4});
    const Result suppressed = viewport.render();
    check(suppressed.primId[at(100, 100)] < 0 && suppressed.primId[at(60, 100)] < 0,
          "a suppressed edge goes, a forced one too");
    setPairs(panel, "npr:suppressedEdges", {});
    setPairs(panel, "npr:forcedEdges", {0, 5, 7, 99});
    const Result diagonal = viewport.render();
    check(diagonal.segments == plain + 1, "a forced pair may cross a face, and one off the mesh is left out");

    // A right angle, seen from the front: a crease, unless it is conditional.
    UsdStageRefPtr folded = newStage();
    UsdGeomMesh mesh = addPanel(folded, "/Fold", 2.0f, 0.0f);
    mesh.GetPointsAttr().Set(VtVec3fArray{GfVec3f(-2, -2, -2), GfVec3f(0, -2, 0), GfVec3f(2, -2, -2),
                                          GfVec3f(-2, 2, -2), GfVec3f(0, 2, 0), GfVec3f(2, 2, -2)});
    Viewport front(folded, SdfPath("/Camera"));
    check(front.render().primId[at(100, 100)] >= 0, "a fold is a crease");
    setPairs(mesh, "npr:conditionalEdges", {1, 4});
    check(front.render().primId[at(100, 100)] < 0, "but not where it is conditional");
    front.set("npr:creaseAngle", VtValue(100.0f));
    setPairs(mesh, "npr:conditionalEdges", {});
    check(front.render().primId[at(100, 100)] < 0, "nor below the crease angle");
}

// A ball around a place, `radius` units large: 20 pixels each.
UsdGeomSphere addBall(const UsdStageRefPtr& stage, const char* path, double radius, const GfVec3d& place)
{
    UsdGeomSphere ball = UsdGeomSphere::Define(stage, SdfPath(path));
    ball.GetRadiusAttr().Set(radius);
    UsdGeomXformCommonAPI(ball).SetTranslate(place);
    return ball;
}

void testShortOutlines()
{
    std::printf("-- outlines that are too short\n");
    UsdStageRefPtr stage = newStage();
    addBall(stage, "/Large", 2.0, GfVec3d(0, 0, 0));
    addBall(stage, "/Small", 0.1, GfVec3d(-4, 0, 0));
    const auto inkOf = [](const Result& result, int left, int right) {
        float ink = 0.0f;
        for (int y = 0; y < kSize; ++y)
            for (int x = left; x < right; ++x)
                ink += result.color[at(x, y) * 4 + 3];
        return ink;
    };
    // The small one is 4 pixels wide and 12.6 around, left of x = 40. The large one starts at x = 60.
    Viewport viewport(stage, SdfPath("/Camera"));
    const Result all = viewport.render();
    check(inkOf(all, 0, 40) > 5.0f, "a small ball has an outline");
    viewport.set("npr:outline:minLength", VtValue(5.0f));
    check(viewport.render().color == all.color, "which stays if it is long enough");
    viewport.set("npr:outline:minLength", VtValue(20.0f));
    const Result some = viewport.render();
    check(inkOf(some, 0, 40) == 0.0f, "it is not drawn below the shortest length");
    check(inkOf(some, 40, kSize) == inkOf(all, 40, kSize), "and the large one is as before");

    // It counts at the reference height, as widths do.
    viewport.set("npr:referenceHeight", VtValue(2.0f * kSize));
    check(inkOf(viewport.render(), 0, 40) > 0.0f, "20 pixels are 10 in a picture of half the height");
    viewport.set("npr:referenceHeight", VtValue(0.0f));

    viewport.set("npr:hideOccluded", VtValue(false));
    check(inkOf(viewport.render(), 0, 40) == 0.0f, "nor is it drawn without hidden line removal");
    viewport.set("npr:hideOccluded", VtValue(true));

    // All of the large ball but 0.1 units at its left is behind a panel.
    UsdGeomMesh cover = addPanel(stage, "/Cover", 3.0f, 3.0f);
    UsdGeomXformCommonAPI(cover).SetTranslate(GfVec3d(1.1, 0, 0));
    setPairs(cover, "npr:suppressedEdges", {0, 1, 1, 2, 3, 4, 4, 5, 0, 3, 2, 5});
    const Result covered = viewport.render();
    const float left = inkOf(covered, 0, kSize);
    check(left > 5.0f && left < 40.0f, "a piece of it is seen beside something: " + std::to_string(left));
    viewport.set("npr:outline:minLength", VtValue(100.0f));
    check(viewport.render().color == covered.color, "and stays however short, as the rest is only hidden");
    viewport.set("npr:outline:minLength", VtValue(400.0f));
    check(inkOf(viewport.render(), 0, kSize) == 0.0f, "until all of the outline is too short");
}

void testOcclusion()
{
    std::printf("-- one object before another\n");
    UsdStageRefPtr stage = newStage();
    addPanel(stage, "/Back", 3.0f, -1.0f);
    UsdGeomMesh cover = addPanel(stage, "/Cover", 1.0f, 1.0f);
    UsdGeomXformCommonAPI(cover).SetTranslate(GfVec3d(-3, 0, 0));
    Viewport viewport(stage, SdfPath("/Camera"));
    const Result covered = viewport.render();
    // The back's left border is at x = 40, behind the cover for y from 80 to 120.
    check(covered.primId[at(40, 60)] >= 0 && covered.primId[at(40, 140)] >= 0, "visible beside the cover");
    check(covered.primId[at(40, 90)] < 0 && covered.primId[at(40, 110)] < 0, "hidden behind it");
    // Six borders each, one of them in two pieces.
    check(covered.segments == 13, "and cut in two: " + std::to_string(covered.segments));
    UsdGeomXformCommonAPI(cover).SetTranslate(GfVec3d(3, 0, 0));
    check(viewport.render().primId[at(40, 100)] >= 0, "back once the cover has moved");
    UsdGeomImageable(cover).MakeInvisible();
    check(viewport.render().segments == 6, "an invisible cover hides nothing and has no lines");
    stage->RemovePrim(SdfPath("/Back"));
    check(viewport.render().segments == 0, "nothing is left of a removed mesh");
}

void testNearPlane()
{
    std::printf("-- an object through the near plane\n");
    UsdStageRefPtr stage = newStage();
    addPanel(stage, "/Back", 4.0f, -1.0f);
    // A ramp from z = 5 at the bottom to z = 13 at the top. The near plane is at z = 9, halfway:
    // what is before it hides nothing. The back's left border is behind it.
    UsdGeomMesh ramp = addPanel(stage, "/Ramp", 2.0f, 0.0f);
    ramp.GetPointsAttr().Set(VtVec3fArray{GfVec3f(-6, -4, 5), GfVec3f(-4, -4, 5), GfVec3f(-2, -4, 5),
                                          GfVec3f(-6, 4, 13), GfVec3f(-4, 4, 13), GfVec3f(-2, 4, 13)});
    const Result parallel = Viewport(stage, SdfPath("/Camera")).render();
    check(parallel.primId[at(20, 60)] < 0 && parallel.primId[at(20, 95)] < 0, "hidden by the part behind it");
    check(parallel.primId[at(20, 105)] >= 0 && parallel.primId[at(20, 140)] >= 0, "not by the part before it");

    // A floor that goes on behind the camera, over a panel that lies half under it.
    UsdStageRefPtr walk = newStage();
    UsdGeomCamera camera = UsdGeomCamera::Get(walk, SdfPath("/Camera"));
    camera.GetProjectionAttr().Set(UsdGeomTokens->perspective);
    camera.CreateFocalLengthAttr().Set(100.0f);
    UsdGeomMesh floor = addPanel(walk, "/Floor", 2.0f, 0.0f);
    floor.GetPointsAttr().Set(VtVec3fArray{GfVec3f(-50, -1, 30), GfVec3f(0, -1, 30), GfVec3f(50, -1, 30),
                                           GfVec3f(-50, -1, -2), GfVec3f(0, -1, -2), GfVec3f(50, -1, -2)});
    addPanel(walk, "/Panel", 3.0f, -5.0f);
    const Result inside = Viewport(walk, SdfPath("/Camera")).render();
    // The panel's left border is at x = 100 - 200 * 3 / 15 = 60, and the floor ends at y = 83.
    check(inside.primId[at(60, 120)] >= 0 && inside.primId[at(60, 90)] >= 0, "visible above the floor");
    check(inside.primId[at(60, 78)] < 0 && inside.primId[at(60, 65)] < 0, "hidden below it");
}

void testInstances(const std::string& scenes)
{
    std::printf("-- instances\n");
    UsdStageRefPtr stage = UsdStage::Open(scenes + "/bricks.usda");
    Viewport viewport(stage, SdfPath("/World/Camera"));
    const Result result = viewport.render();
    const std::set<int> instances(result.instanceId.begin(), result.instanceId.end());
    check(instances == std::set<int>{-1, 0, 1, 2, 3, 4, 5, 6, 7}, "all eight studs have lines");
}

void testPicking(const std::string& scenes)
{
    std::printf("-- picking\n");
    if (!engineParameters().gpuEnabled)
    {
        // Hydra's own pick task, which a viewport picks with, reads the ids through the device.
        std::printf("skipped: picking needs a graphics device\n");
        std::exit(kSkipped);
    }
    UsdStageRefPtr stage = UsdStage::Open(scenes + "/bricks.usda");
    Viewport viewport(stage, SdfPath("/World/Camera"));
    const Result result = viewport.render();

    int hits = 0, tried = 0;
    bool consistent = true;
    std::map<int, SdfPath> pathOf;
    std::set<std::string> prims;
    for (int i = 0, seen = 0; i < kSize * kSize; ++i)
    {
        if (result.primId[size_t(i)] < 0 || seen++ % 20 != 0)
            continue;
        ++tried;
        int instance = -1;
        const SdfPath path = viewport.pick(i % kSize, i / kSize, &instance);
        if (path.IsEmpty())
            continue;
        ++hits;
        prims.insert(path.GetName());
        // Where the pixels around have the same line, the pick can only be this one.
        bool alone = true;
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx)
            {
                const size_t other = at(std::clamp(i % kSize + dx, 0, kSize - 1), std::clamp(i / kSize + dy, 0, kSize - 1));
                alone &= result.primId[other] < 0 || (result.primId[other] == result.primId[size_t(i)] &&
                                                      result.instanceId[other] == result.instanceId[size_t(i)]);
            }
        if (!alone)
            continue;
        consistent &= pathOf.emplace(result.primId[size_t(i)], path).first->second == path;
        consistent &= path.GetName() != "Stud" || instance == result.instanceId[size_t(i)];
    }
    std::string names;
    for (const std::string& name : prims)
        names += " " + name;
    check(tried > 5 && hits == tried, "picks at a line: " + std::to_string(hits) + " of " + std::to_string(tried));
    check(consistent && !pathOf.empty(), "the prim and the instance are those of the id buffers");
    check(prims.size() >= 3, "finds the prims:" + names);
    int instance = -1;
    check(viewport.pick(3, 3, &instance).IsEmpty(), "picks nothing beside the lines");
}

// A pane over the left half of a card, as in the tests of clear surfaces. A unit is 20 pixels: the pane is 9 away
// from a camera that sees from 1 to 21, and the card 12.
void testSurfaces()
{
    std::printf("-- the surfaces between the lines\n");
    UsdStageRefPtr stage = newStage();
    const UsdGeomMesh pane = addPanel(stage, "/Pane", 2.0f, 1.0f);
    const UsdGeomMesh card = addPanel(stage, "/World/Card", 1.0f, -2.0f);
    UsdGeomXformCommonAPI(card).SetTranslate(GfVec3d(2, 0, 0));
    const UsdGeomMesh leaning = addPanel(stage, "/World/Leaning", 1.0f, 0.0f);
    UsdGeomXformCommonAPI(leaning).SetTranslate(GfVec3d(0, 3.5, 0));
    UsdGeomXformCommonAPI(leaning).SetRotate(GfVec3f(0, 45, 0));
    Viewport viewport(stage, SdfPath("/Camera"));
    const Result lines = viewport.render();
    const size_t onPane = at(80, 100), onBoth = at(130, 100), onCard = at(150, 100), beside = at(20, 20);
    check(lines.primId[onPane] < 0 && lines.primId[onCard] < 0 && lines.depth[onPane] == 1.0f,
          "without the setting only lines have an id and a depth");
    const int paneId = lines.primId[at(60, 100)], cardId = lines.primId[at(160, 100)];
    check(paneId >= 0 && cardId >= 0 && paneId != cardId, "the lines of two prims");

    viewport.set("npr:pickSurfaces", VtValue(true));
    const Result filled = viewport.render();
    const auto isAt = [](float depth, double distance) { return std::abs(double(depth) - (distance - 1.0) / 20.0) < 1e-4; };
    check(filled.primId[onPane] == paneId && filled.primId[onBoth] == paneId && filled.primId[onCard] == cardId,
          "with it a surface has the id of its prim, and hides what is behind it");
    check(filled.elementId[onPane] == 0 && filled.elementId[at(110, 100)] == 1 && filled.elementId[onCard] == 1 &&
              filled.instanceId[onPane] == 0,
          "its face and its instance");
    check(isAt(filled.depth[onPane], 9.0) && isAt(filled.depth[onCard], 12.0),
          "and its depth: " + std::to_string(filled.depth[onPane]) + " and " + std::to_string(filled.depth[onCard]));
    check(filled.primId[beside] < 0 && filled.depth[beside] == 1.0f, "nothing where nothing is");
    // Turned by 45 degrees around the middle of the picture's width, it is as much farther as it is to the right.
    bool isEven = true;
    for (int x = 90; x <= 110; ++x)
        for (int y = 155; y <= 185; ++y)
            isEven = isEven && filled.primId[at(x, y)] == filled.primId[at(100, 170)] &&
                     isAt(filled.depth[at(x, y)], 10.0 + (x + 0.5 - 100.0) / 20.0);
    check(isEven && filled.primId[at(100, 170)] >= 0 && filled.primId[at(100, 170)] != paneId,
          "a surface that leans has its depth at every pixel");
    bool isSame = filled.color == lines.color;
    for (size_t p = 0; p < lines.primId.size(); ++p)
        if (lines.primId[p] >= 0)
            isSame = isSame && filled.primId[p] == lines.primId[p] && filled.elementId[p] == lines.elementId[p] &&
                     filled.depth[p] == lines.depth[p];
    check(isSame, "the lines are what they were, in color, ids and depth");
    if (engineParameters().gpuEnabled)
    {
        int instance = -1;
        check(viewport.pick(80, 100, &instance) == SdfPath("/Pane") &&
                  viewport.pick(150, 100, &instance) == SdfPath("/World/Card") &&
                  viewport.pick(20, 20, &instance).IsEmpty(),
              "a click between the lines picks the prim");
    }

    // The pane lets half through: what is seen under it is the card.
    UsdGeomPrimvarsAPI(pane)
        .CreatePrimvar(TfToken("npr:transmission"), SdfValueTypeNames->Float, UsdGeomTokens->constant)
        .Set(0.5f);
    viewport.set("npr:through:show", VtValue(true));
    const Result clear = viewport.render();
    check(clear.primId[onBoth] == cardId && clear.elementId[onBoth] == 0 && isAt(clear.depth[onBoth], 12.0),
          "under a clear surface it is what shows through");
    check(clear.primId[onPane] == paneId && isAt(clear.depth[onPane], 9.0), "and the clear one where nothing does");
    viewport.set("npr:through:show", VtValue(false));
    check(viewport.render().primId[onBoth] == paneId, "which hides again when no lines show through");

    viewport.set("enableInteractive", VtValue(false));
    const Result forGood = viewport.render();
    check(forGood.primId[onPane] < 0 && forGood.depth[onPane] == 1.0f && forGood.primId[at(60, 100)] == paneId,
          "a picture that is rendered for good has the lines alone");
    viewport.set("enableInteractive", VtValue(true));
    viewport.set("npr:pickSurfaces", VtValue(false));
    check(viewport.render().primId[onPane] < 0, "and so has a viewport that turns it off");
}

void testNestedInstances()
{
    std::printf("-- instancers in instancers, and mirrored\n");
    UsdStageRefPtr stage = newStage();
    UsdGeomPointInstancer outer = UsdGeomPointInstancer::Define(stage, SdfPath("/Outer"));
    UsdGeomPointInstancer inner = UsdGeomPointInstancer::Define(stage, SdfPath("/Outer/Inner"));
    UsdGeomCube cube = UsdGeomCube::Define(stage, SdfPath("/Outer/Inner/Cube"));
    cube.CreateSizeAttr().Set(0.5);
    inner.CreatePrototypesRel().SetTargets({cube.GetPath()});
    inner.CreateProtoIndicesAttr().Set(VtIntArray{0, 0});
    inner.CreatePositionsAttr().Set(VtVec3fArray{GfVec3f(-0.5f, 0, 0), GfVec3f(0.5f, 0, 0)});
    outer.CreatePrototypesRel().SetTargets({inner.GetPath()});
    outer.CreateProtoIndicesAttr().Set(VtIntArray{0, 0, 0});
    outer.CreatePositionsAttr().Set(VtVec3fArray{GfVec3f(0, -3, 0), GfVec3f(0, 0, 0), GfVec3f(0, 3, 0)});
    // Mirrored, turned by 90 degrees and twice as large.
    outer.CreateScalesAttr().Set(VtVec3fArray{GfVec3f(-1, 1, 1), GfVec3f(1), GfVec3f(2)});
    outer.CreateOrientationsAttr().Set(
        VtQuathArray{GfQuath(1), GfQuath(GfHalf(float(M_SQRT1_2)), 0, 0, GfHalf(float(M_SQRT1_2))), GfQuath(1)});
    Viewport viewport(stage, SdfPath("/Camera"));
    const Result result = viewport.render();
    std::set<int> instances(result.instanceId.begin(), result.instanceId.end());
    check(instances.size() == 7, "two times three instances: " + std::to_string(instances.size() - 1));
    // The left border of a cube 0.5 wide at (-0.5, -3), (0, -0.5) and (-1, 3), the last doubled.
    check(result.primId[at(85, 40)] >= 0, "the mirrored one is in place");
    check(result.primId[at(95, 90)] >= 0 && result.primId[at(85, 100)] < 0, "the turned one too");
    check(result.primId[at(70, 160)] >= 0 && result.primId[at(80, 160)] < 0, "and the large one");
}

// How long a test goes on stepping while no new pictures come. A right renderer shows them, on a slow or busy
// machine later, so this is far more than they ever take. It ends the test of a wrong one before ctest does.
constexpr std::chrono::seconds kNoPicture(120);

// A wavy sheet of a quarter of a million faces, to keep the renderer busy.
UsdGeomMesh addSheet(const UsdStageRefPtr& stage)
{
    constexpr int kSide = 500;
    VtVec3fArray points;
    VtIntArray counts, indices;
    for (int y = 0; y <= kSide; ++y)
        for (int x = 0; x <= kSide; ++x)
        {
            const float u = 8.0f * float(x) / kSide - 4.0f, v = 8.0f * float(y) / kSide - 4.0f;
            points.push_back(GfVec3f(u, v, 0.4f * std::sin(6.0f * u) * std::cos(5.0f * v)));
            if (x < kSide && y < kSide)
            {
                const int p = y * (kSide + 1) + x;
                counts.push_back(4);
                for (int i : {p, p + 1, p + kSide + 2, p + kSide + 1})
                    indices.push_back(i);
            }
        }
    UsdGeomMesh sheet = UsdGeomMesh::Define(stage, SdfPath("/Sheet"));
    sheet.CreatePointsAttr().Set(points);
    sheet.CreateFaceVertexCountsAttr().Set(counts);
    sheet.CreateFaceVertexIndicesAttr().Set(indices);
    return sheet;
}

void testEditsWhileRendering()
{
    std::printf("-- edits while rendering\n");
    UsdStageRefPtr stage = newStage();
    UsdGeomMesh sheet = addSheet(stage);
    UsdGeomMesh panel = addPanel(stage, "/Panel", 1.0f, 2.0f);

    const auto pose = [&](int i) {
        UsdGeomXformCommonAPI(sheet).SetRotate(GfVec3f(40.0f + float(i), 0, 0));
        UsdGeomXformCommonAPI(panel).SetTranslate(GfVec3d(0.02 * i, 0, 3));
    };
    pose(0);
    Viewport viewport(stage, SdfPath("/Camera"));
    for (int i = 0; i < 60; ++i)
    {
        pose(i);
        if (i % 7 == 0)
            setPairs(panel, "npr:forcedEdges", {1, 4, i % 6, 5});
        if (i % 11 == 0)
            stage->RemovePrim(SdfPath("/Extra"));
        else
            addPanel(stage, "/Extra", 0.5f, 4.0f + 0.01f * float(i));
        viewport.step();
        std::this_thread::sleep_for(std::chrono::milliseconds(i % 5 * 3));
    }
    const Result edited = viewport.render();
    Viewport fresh(stage, SdfPath("/Camera"));
    const Result expected = fresh.render();
    std::printf("     %.1f ms for the last frame\n", expected.seconds * 1000.0);
    check(edited.segments > 100, "the sheet has contours: " + std::to_string(edited.segments));
    check(edited.color == expected.color && edited.depth == expected.depth && edited.elementId == expected.elementId,
          "ends in the picture a new renderer makes");
}

// A camera that never rests. A frame may take longer than one of its steps or not: that is the machine's part.
// The renderer's part is that a picture it calls done shows the view that was set last.
void testTurning()
{
    std::printf("-- a camera that turns\n");
    UsdStageRefPtr stage = newStage();
    UsdGeomXformCommonAPI(addSheet(stage)).SetRotate(GfVec3f(40, 0, 0));
    const SdfPath path("/Camera");
    const UsdGeomXformCommonAPI camera(stage->GetPrimAtPath(path));
    const auto turn = [&](double angle) { camera.SetRotate(GfVec3f(0, 0, float(angle))); };
    // What a new renderer makes of the view as it is now.
    const auto fresh = [&] { return Viewport(stage, path).render().color; };
    Viewport viewport(stage, path);
    // Nothing is drawn after the renderer has said that it is done, so the picture is read after the answer.
    const auto isRight = [&](const std::vector<float>& expected) {
        return !viewport.isDone() || viewport.color() == expected;
    };
    // Waits, with no step, until the frame at work is done and shows another picture than `before`.
    const auto waitForPicture = [&](const std::vector<float>& before) {
        const auto start = std::chrono::steady_clock::now();
        while (viewport.color() == before && std::chrono::steady_clock::now() - start < std::chrono::seconds(30))
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return viewport.color() != before;
    };

    std::vector<float> last = viewport.render().color;
    int seen = 0, steps = 0, done = 0, wrong = 0;
    const auto start = std::chrono::steady_clock::now();
    while (seen < 5 && std::chrono::steady_clock::now() - start < kNoPicture)
    {
        turn(0.1 * ++steps);
        viewport.step();
        const bool isDone = viewport.isDone();
        const std::vector<float> color = viewport.color();
        // A frame for this view was done before the question, or it is a mistake.
        if (isDone)
        {
            ++done;
            wrong += color != fresh();
        }
        seen += color != last;
        last = color;
    }
    check(seen == 5,
          "the picture follows: " + std::to_string(seen) + " new ones in " + std::to_string(steps) + " steps");
    check(wrong == 0, "and where it is done, it shows the last view: " + std::to_string(done) + " times, " +
                          std::to_string(wrong) + " of them wrong");
    check(viewport.render().color == fresh(), "it ends with the last view");

    // Away and back. The camera goes back at once, or when the frame at work is done. How far the renderer is
    // at each step is the machine's part again.
    turn(50.0);
    const std::vector<float> at50 = fresh();
    turn(51.0);
    const std::vector<float> at51 = fresh();
    for (const bool waits : {false, true})
    {
        turn(0.0);
        const std::vector<float> rest = viewport.render().color;
        turn(50.0);
        viewport.step();
        turn(51.0);
        viewport.step();
        if (waits)
        {
            check(waitForPicture(rest), "the frame at work is shown");
            // A wrong answer may come a moment after the picture. A right renderer gives none here, however long
            // this waits.
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            const std::vector<float> shown = viewport.color();
            check(shown == at50 || shown == at51, "and is whole");
        }
        check(isRight(at51), "a frame for another view is not the last one");
        turn(50.0);
        viewport.step();
        check(isRight(at50), "nor is one that is still at work");
        check(viewport.render().color == at50, "back where it was, it is");
    }

    // The frame at work is stopped for an SVG file and starts again. The camera may be back before it has.
    const std::string file =
        (std::filesystem::temp_directory_path() / ("usdcc_npr_turning_" + method + ".svg")).string();
    turn(0.0);
    viewport.render();
    turn(50.0);
    viewport.step();
    turn(51.0);
    viewport.step();
    check(viewport.invoke("writeSvg", {{"file", VtValue(file)}}), "a file is written between two steps");
    turn(50.0);
    viewport.step();
    check(isRight(at50), "a frame that starts again is not done yet");
    check(viewport.render().color == at50, "but it is in the end");
    std::filesystem::remove(file);

    // The scene changes while a frame for an older view is at work.
    turn(20.0);
    viewport.step();
    turn(21.0);
    viewport.step();
    addPanel(stage, "/Panel", 1.0f, 3.0f);
    check(viewport.render().color == fresh(), "an edit is in the picture");
}

// The focus moves, while a frame takes longer than one of its steps.
void testFocusing()
{
    std::printf("-- a focus that moves\n");
    UsdStageRefPtr stage = newStage();
    UsdGeomXformCommonAPI(addSheet(stage)).SetRotate(GfVec3f(40, 0, 0));
    const SdfPath path("/Camera");
    const UsdGeomCamera camera(stage->GetPrimAtPath(path));
    camera.GetProjectionAttr().Set(UsdGeomTokens->perspective);
    camera.GetHorizontalApertureAttr().Set(50.0f);
    camera.GetVerticalApertureAttr().Set(50.0f);
    camera.CreateFocalLengthAttr().Set(50.0f);
    camera.CreateFStopAttr().Set(5.0f);
    const auto focus = [&](float distance) { camera.CreateFocusDistanceAttr().Set(distance); };
    const auto fresh = [&] {
        Viewport viewport(stage, path);
        viewport.set("npr:depthOfField", VtValue(true));
        return viewport.render().color;
    };
    Viewport viewport(stage, path);
    viewport.set("npr:depthOfField", VtValue(true));
    focus(2.0f);
    const std::vector<float> first = viewport.render().color;
    for (const float distance : {3.0f, 5.0f, 9.0f})
    {
        focus(distance);
        viewport.step();
    }
    const std::vector<float> last = viewport.render().color;
    check(last != first, "the picture changes with the focus alone");
    check(last == fresh(), "it ends with the last one");
    focus(5.0f);
    viewport.step();
    focus(2.0f);
    viewport.step();
    check(viewport.render().color == first, "back where it was, it is");
}

// Points that change with the time, while a frame takes longer than one of its steps.
void testPlaying()
{
    std::printf("-- an animation that plays\n");
    UsdStageRefPtr stage = newStage();
    const UsdGeomMesh sheet = addSheet(stage);
    UsdGeomXformCommonAPI(sheet).SetRotate(GfVec3f(40, 0, 0));
    // The same as a curved surface with fewer points: what doesn't change of it serves all times.
    const UsdGeomMesh curved = UsdGeomMesh::Define(stage, SdfPath("/Curved"));
    constexpr int kSide = 40;
    VtIntArray counts, indices;
    for (int y = 0; y < kSide; ++y)
        for (int x = 0; x < kSide; ++x)
        {
            const int corner = y * (kSide + 1) + x;
            counts.push_back(4);
            for (const int i : {corner, corner + 1, corner + kSide + 2, corner + kSide + 1})
                indices.push_back(i);
        }
    curved.CreateFaceVertexCountsAttr().Set(counts);
    curved.CreateFaceVertexIndicesAttr().Set(indices);
    curved.CreateSubdivisionSchemeAttr().Set(UsdGeomTokens->catmullClark);
    UsdGeomXformCommonAPI(curved).SetRotate(GfVec3f(60, 0, 0));
    VtVec3fArray flat;
    sheet.GetPointsAttr().Get(&flat);
    constexpr int kTimes = 8;
    for (int t = 0; t < kTimes; ++t)
    {
        VtVec3fArray points = flat;
        for (GfVec3f& p : points)
            p[2] *= 1.0f + 0.1f * float(t);
        sheet.GetPointsAttr().Set(points, UsdTimeCode(t));
        VtVec3fArray cage;
        for (int y = 0; y <= kSide; ++y)
            for (int x = 0; x <= kSide; ++x)
                cage.push_back(GfVec3f(0.05f * float(x) - 1.0f, 0.05f * float(y) - 1.0f,
                                       2.0f + 0.1f * std::sin(0.5f * float(x + t)) * std::cos(0.4f * float(y))));
        curved.CreatePointsAttr().Set(cage, UsdTimeCode(t));
    }

    Viewport viewport(stage, SdfPath("/Camera"));
    viewport.setFrame(0);
    std::vector<float> last = viewport.render().color;
    int seen = 0, steps = 0;
    const auto start = std::chrono::steady_clock::now();
    while (seen < 5 && std::chrono::steady_clock::now() - start < kNoPicture)
    {
        viewport.setFrame(++steps % kTimes);
        viewport.step();
        const std::vector<float> color = viewport.color();
        seen += color != last;
        last = color;
    }
    check(seen == 5,
          "the picture follows: " + std::to_string(seen) + " new ones in " + std::to_string(steps) + " steps");

    // Every picture on the way is one of a single time.
    std::vector<std::vector<float>> whole;
    for (int t = 0; t < kTimes; ++t)
    {
        Viewport still(stage, SdfPath("/Camera"));
        still.setFrame(t);
        whole.push_back(still.render().color);
    }
    check(std::set<std::vector<float>>(whole.begin(), whole.end()).size() == size_t(kTimes), "all times differ");
    check(std::find(whole.begin(), whole.end(), last) != whole.end(), "with nothing of two times in one");
    viewport.setFrame(3);
    check(viewport.render().color == whole[3], "it ends with the last time");

    // Time moves on, and what the frame at work draws goes away.
    viewport.setFrame(4);
    viewport.step();
    stage->RemovePrim(SdfPath("/Sheet"));
    viewport.step();
    Viewport fresh(stage, SdfPath("/Camera"));
    fresh.setFrame(4);
    check(viewport.render().color == fresh.render().color, "what is removed is gone");
}

}  // namespace

int main(int argc, char** argv)
{
    // One case, so that they can run at the same time: <case> <scenes folder> <npr:visibility>.
    const std::string name = argc > 1 ? argv[1] : "";
    const std::string scenes = argc > 2 ? argv[2] : "tests/scenes";
    if (argc > 3)
        method = argv[3];
    const std::map<std::string, std::function<void()>> cases = {
        {"cube", [&] { testCube(scenes); }},
        {"geometry", testGeometry},
        {"authored_edges", testAuthoredEdges},
        {"short_outlines", testShortOutlines},
        {"occlusion", testOcclusion},
        {"near_plane", testNearPlane},
        {"instances", [&] { testInstances(scenes); }},
        {"picking", [&] { testPicking(scenes); }},
        {"surfaces", testSurfaces},
        {"nested_instances", testNestedInstances},
        {"edits_while_rendering", testEditsWhileRendering},
        {"turning", testTurning},
        {"playing", testPlaying},
        {"focusing", testFocusing},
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
