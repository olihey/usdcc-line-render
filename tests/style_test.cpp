// Renders small scenes with line styles, from the renderer's settings and from LineStyle prims, and
// checks the pixels.
#include "viewport.h"

#include <pxr/usd/sdf/types.h>
#include <pxr/usd/sdf/changeBlock.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usd/relationship.h>
#include <pxr/usd/usdGeom/cube.h>
#include <pxr/usd/usdGeom/pointInstancer.h>
#include <pxr/usd/usdGeom/sphere.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdRender/settings.h>

#include <functional>
#include <limits>
#include <map>

namespace {

const SdfPath kCamera("/Camera");
const GfVec3f kRed(1, 0, 0), kGreen(0, 1, 0), kBlue(0, 0, 1);

float alpha(const Result& result, int x, int y) { return result.color[at(x, y) * 4 + 3]; }

GfVec3f color(const Result& result, int x, int y)
{
    const float* c = &result.color[at(x, y) * 4];
    return GfVec3f(c[0], c[1], c[2]);
}

// How wide the lines are that cross a row, in pixels: from `first` to `last`.
float across(const Result& result, int first, int last, int y)
{
    float sum = 0.0f;
    for (int x = first; x <= last; ++x)
        sum += alpha(result, x, y);
    return sum;
}

float down(const Result& result, int x, int first, int last)
{
    float sum = 0.0f;
    for (int y = first; y <= last; ++y)
        sum += alpha(result, x, y);
    return sum;
}

bool isNear(float a, float b, float tolerance = 0.02f) { return std::abs(a - b) <= tolerance; }

UsdPrim addStyle(const UsdStageRefPtr& stage, const char* path)
{
    return stage->DefinePrim(SdfPath(path), TfToken("LineStyle"));
}

void set(const UsdPrim& prim, const char* name, const SdfValueTypeName& type, const VtValue& value)
{
    prim.CreateAttribute(TfToken(name), type, true).Set(value);
}
void setWidth(const UsdPrim& prim, float width) { set(prim, "npr:width", SdfValueTypeNames->Float, VtValue(width)); }
void setColor(const UsdPrim& prim, const GfVec3f& c) { set(prim, "npr:color", SdfValueTypeNames->Color3f, VtValue(c)); }
void bind(const UsdPrim& prim, const char* name, const char* style)
{
    prim.CreateRelationship(TfToken(name), true).SetTargets({SdfPath(style)});
}

// One unit is 10 pixels wide here.
UsdStageRefPtr wideStage()
{
    UsdStageRefPtr stage = newStage();
    const UsdGeomCamera camera = UsdGeomCamera::Get(stage, kCamera);
    camera.GetHorizontalApertureAttr().Set(200.0f);
    camera.GetVerticalApertureAttr().Set(200.0f);
    return stage;
}

// A panel's border is 60 pixels wide in the middle of the picture, from 70 to 130. Its middle edge,
// at 100, is flat and so no line unless it is forced.
UsdStageRefPtr panelStage()
{
    UsdStageRefPtr stage = wideStage();
    setPairs(addPanel(stage, "/World/Panel", 3.0f, 0.0f), "npr:forcedEdges", {1, 4});
    return stage;
}

void testDefaults()
{
    std::printf("-- defaults\n");
    Viewport viewport(panelStage(), kCamera);
    const Result result = viewport.render();
    check(isNear(across(result, 60, 80, 100), 1.5f) && isNear(across(result, 90, 110, 100), 1.5f),
          "lines are 1.5 pixels wide");
    check(color(result, 100, 100) == GfVec3f(0) && isNear(alpha(result, 100, 100), 0.75f), "and black");
    check(result.strokes == 2,
          "the border is one stroke, the middle edge another: " + std::to_string(result.strokes));
}

void testTypes()
{
    std::printf("-- types\n");
    UsdStageRefPtr stage = panelStage();
    // Its sides are seen edge-on: the front is a square of contours, from 140 to 160.
    UsdGeomCube cube = UsdGeomCube::Define(stage, SdfPath("/Cube"));
    cube.CreateSizeAttr().Set(1.0);
    UsdGeomXformCommonAPI(cube).SetTranslate(GfVec3d(2.5 + 5.0, 0, 0));
    UsdGeomXformCommonAPI(cube).SetRotate(GfVec3f(0, 45, 0));
    Viewport viewport(stage, kCamera);
    viewport.set("npr:border:width", VtValue(4.0f));
    viewport.set("npr:border:color", VtValue(kRed));
    viewport.set("npr:authored:color", VtValue(kGreen));
    viewport.set("npr:crease:color", VtValue(kBlue));
    viewport.set("npr:crease:width", VtValue(2.0f));
    viewport.set("npr:outline:width", VtValue(6.0f));
    Result result = viewport.render();
    check(isNear(across(result, 60, 80, 90), 4.0f) && color(result, 70, 90) == kRed, "the border is red and 4 wide");
    check(isNear(across(result, 90, 110, 100), 1.5f) && color(result, 99, 100)[1] > 0.7f, "the forced edge is green");
    // The cube shows one edge towards the camera, between two contours.
    int blue = 0, black = 0;
    for (size_t p = 0; p < result.primId.size(); ++p)
    {
        const float* c = &result.color[p * 4];
        blue += c[2] > 0.99f;
        black += c[3] > 0.99f && c[0] + c[1] + c[2] < 0.01f;
    }
    check(blue > 4 && black > 50, "a crease and an outline: " + std::to_string(blue) + ", " + std::to_string(black));

    // Where a border ends at a forced edge, the forced one is on top.
    const GfVec3f crossing = color(result, 99, 70);
    check(crossing[1] > 0.7f && crossing[0] < 0.3f, "authored lines lie over borders");

    viewport.set("npr:border:show", VtValue(false));
    result = viewport.render();
    check(across(result, 60, 80, 90) == 0.0f && result.primId[at(70, 90)] == -1, "a type can be off");
    check(isNear(across(result, 90, 110, 100), 1.5f), "without the others");
    viewport.set("npr:border:show", VtValue(true));
    viewport.set("npr:border:width", VtValue(0.0f));
    check(isNear(across(viewport.render(), 60, 80, 90), 1.5f), "a width of 0 is the line's width");
}

// A panel with a smaller one behind it, whose border is from 90 to 110.
void testHidden()
{
    std::printf("-- hidden\n");
    UsdStageRefPtr stage = wideStage();
    addPanel(stage, "/Front", 3.0f, 1.0f);
    addPanel(stage, "/Back", 1.0f, -1.0f);
    Viewport viewport(stage, kCamera);
    check(across(viewport.render(), 80, 120, 105) == 0.0f, "hidden lines are off");

    viewport.set("npr:hidden:show", VtValue(true));
    viewport.set("npr:hidden:width", VtValue(2.0f));
    viewport.set("npr:hidden:dashes", VtValue(std::string("1 0")));
    viewport.set("npr:hidden:color", VtValue(kRed));
    Result result = viewport.render();
    check(isNear(across(result, 85, 95, 105), 2.0f) && color(result, 89, 105) == kRed,
          "they have a style of their own");
    check(isNear(across(result, 60, 80, 105), 1.5f) && color(result, 70, 105) == GfVec3f(0),
          "the visible ones keep theirs");
    check(result.depth[at(89, 105)] > result.depth[at(70, 105)] && result.depth[at(89, 105)] < 1.0f,
          "their depth is their own");
    check(result.strokes == 2, "two borders, two strokes: " + std::to_string(result.strokes));

    // By default they are dashed and half as wide.
    Viewport plain(stage, kCamera);
    plain.set("npr:width", VtValue(4.0f));
    plain.set("npr:hidden:show", VtValue(true));
    result = plain.render();
    const float drawn = down(result, 89, 92, 107);
    check(drawn > 4.0f && drawn < 13.0f, "dashed by default: " + std::to_string(drawn) + " of 16");

    // A line that is hidden in the middle: 60 of its 160 pixels, from 70 to 130.
    addPanel(stage, "/Long", 8.0f, -1.0f);
    stage->RemovePrim(SdfPath("/Back"));
    setPairs(UsdGeomMesh::Get(stage, SdfPath("/Long")), "npr:forcedEdges", {1, 4});
    result = viewport.render();

             check(color(result, 99, 60) == GfVec3f(0) && color(result, 99, 90) == kRed && color(result, 99, 140) == GfVec3f(0),
          "one line changes its style where it goes behind a surface");
    float gaps = 0.0f;
    for (int y = 25; y < 175; ++y)
        gaps = std::max(gaps, 0.74f - alpha(result, 99, y));
    check(gaps <= 0.02f, "and has no gap there");
}

void testDashes()
{
    std::printf("-- dashes\n");
    Viewport viewport(panelStage(), kCamera);
    viewport.set("npr:width", VtValue(2.0f));
    viewport.set("npr:authored:dashes", VtValue(VtFloatArray{5, 5}));
    Result result = viewport.render();
    // From y 70 to 130: on for 10, off for 10.
    check(isNear(down(result, 99, 75, 85), 5.0f) && isNear(down(result, 99, 72, 127), 28.0f, 3.0f),
          "dashes of 10 pixels");
    check(alpha(result, 99, 75) == 1.0f && alpha(result, 99, 85) == 0.0f && alpha(result, 99, 95) == 1.0f,
          "and gaps between them");
    check(isNear(alpha(result, 99, 79), 1.0f) && isNear(alpha(result, 99, 80), 0.0f), "with sharp ends");
    check(result.primId[at(99, 85)] == -1 && result.primId[at(99, 95)] >= 0, "a gap is no line");
    viewport.set("npr:width", VtValue(1.0f));
    check(alpha(viewport.render(), 99, 77) < 0.01f, "the pattern goes with the width");
    viewport.set("npr:authored:dashes", VtValue(std::string("5, 5")));
    viewport.set("npr:width", VtValue(2.0f));
    check(viewport.render().color == result.color, "a text says the same");
    viewport.set("npr:authored:dashes", VtValue(std::string("")));
    check(isNear(down(viewport.render(), 99, 75, 124), 50.0f), "an empty one is solid");
}

void testOpacity()
{
    std::printf("-- opacity\n");
    Viewport viewport(panelStage(), kCamera);
    viewport.set("npr:width", VtValue(4.0f));
    viewport.set("npr:color", VtValue(kRed));
    viewport.set("npr:opacity", VtValue(0.5f));
    Result result = viewport.render();
    check(isNear(alpha(result, 70, 90), 0.5f) && color(result, 70, 90) == kRed * 0.5f, "half opaque, premultiplied");
    float most = 0.0f;
    for (size_t p = 0; p < result.primId.size(); ++p)
        most = std::max(most, result.color[p * 4 + 3]);
    check(isNear(most, 0.5f), "also where lines meet");
    viewport.set("npr:color", VtValue(std::string("(1, 0, 0)")));
    check(viewport.render().color == result.color, "a color can be a text");
    viewport.set("npr:authored:color", VtValue(kGreen));
    result = viewport.render();
    check(isNear(alpha(result, 99, 70), 0.75f) && isNear(color(result, 99, 70)[0], 0.25f), "another color lies over it");
    viewport.set("npr:authored:opacity", VtValue(0.0f));
    check(viewport.render().primId[at(99, 100)] == -1, "nothing is no line");
}

// Attributes without a value say nothing, and not 0.
void testValues()
{
    std::printf("-- attributes without a value\n");
    const UsdStageRefPtr stage = panelStage();
    const UsdPrim style = addStyle(stage, "/Styles/One");
    setWidth(style, 5.0f);
    bind(stage->GetPrimAtPath(SdfPath("/World/Panel")), "npr:authored:style", "/Styles/One");
    Viewport viewport(stage, kCamera);
    check(isNear(across(viewport.render(), 80, 120, 100), 5.0f), "one with a value");
    style.GetAttribute(TfToken("npr:width")).Block();
    check(isNear(across(viewport.render(), 80, 120, 100), 1.5f), "one that is blocked");
    style.CreateAttribute(TfToken("npr:opacity"), SdfValueTypeNames->Float, true);
    check(isNear(across(viewport.render(), 80, 120, 100), 1.5f), "one that never had a value");
    setWidth(style, 4.0f);
    check(isNear(across(viewport.render(), 80, 120, 100), 4.0f), "one that has a value again");
}

// What a hand does to lines, from each place that can ask for it.
void testHand()
{
    std::printf("-- by hand\n");
    const UsdStageRefPtr stage = panelStage();
    const UsdPrim panel = stage->GetPrimAtPath(SdfPath("/World/Panel"));
    Viewport viewport(stage, kCamera);
    viewport.set("npr:width", VtValue(6.0f));
    // The middle edge, at a quarter of its length, and all there is.
    const auto width = [](const Result& result) { return across(result, 80, 120, 100); };
    const auto all = [](const Result& result) {
        float sum = 0.0f;
        for (size_t p = 3; p < result.color.size(); p += 4)
            sum += result.color[p];
        return sum;
    };
    const Result plain = viewport.render();
    check(isNear(width(plain), 6.0f), "a plain line");

    viewport.set("npr:nibContrast", VtValue(0.5f));
    viewport.set("npr:nibAngle", VtValue(90.0f));
    check(isNear(width(viewport.render()), 3.0f, 0.1f), "a setting reaches it");
    UsdPrim style = addStyle(stage, "/Styles/Nib");
    set(style, "npr:nibAngle", SdfValueTypeNames->Float, VtValue(0.0f));
    bind(panel, "npr:style", "/Styles/Nib");
    check(isNear(width(viewport.render()), 6.0f, 0.1f), "a style wins over it, and leaves the rest");
    set(style, "npr:nibContrast", SdfValueTypeNames->Float, VtValue(0.0f));
    check(viewport.render().color == plain.color, "without any of it the picture is the plain one");

    set(style, "npr:wobble", SdfValueTypeNames->Float, VtValue(1.0f));
    const Result wobbly = viewport.render();
    check(wobbly.color != plain.color, "wobble");
    check(viewport.render().color == wobbly.color, "is the same each time");
    set(style, "npr:seed", SdfValueTypeNames->Int, VtValue(3));
    check(viewport.render().color != wobbly.color, "but for another seed");
    style.RemoveProperty(TfToken("npr:seed"));
    check(viewport.render().color == wobbly.color, "and back");
    set(style, "npr:wobble", SdfValueTypeNames->Float, VtValue(0.0f));

    set(style, "npr:opacity", SdfValueTypeNames->Float, VtValue(0.5f));
    set(style, "npr:buildup", SdfValueTypeNames->Bool, VtValue(true));
    set(style, "npr:breakAngle", SdfValueTypeNames->Float, VtValue(45.0f));
    const Result built = viewport.render();
    float darkest = 0.0f;
    for (size_t p = 3; p < built.color.size(); p += 4)
        darkest = std::max(darkest, built.color[p]);
    check(isNear(width(built), 3.0f, 0.1f) && darkest > 0.7f, "strokes add up at the corners");

    std::printf("-- values that make no sense\n");
    const float nan = std::numeric_limits<float>::quiet_NaN(), infinite = std::numeric_limits<float>::infinity();
    for (const float value : {nan, infinite, -infinite, -1e30f, 1e30f})
    {
        for (const char* const name :
             {"npr:taper", "npr:tip", "npr:gap", "npr:extend", "npr:breakAngle", "npr:pressure", "npr:wobble",
              "npr:wobbleLength", "npr:nibAngle", "npr:nibContrast"})
            set(style, name, SdfValueTypeNames->Float, VtValue(value));
        for (const char* const name : {"npr:copies", "npr:seed", "npr:order"})
            set(style, name, SdfValueTypeNames->Int, VtValue(value > 0.0f ? 2147483647 : -2147483647));
        const float sum = all(viewport.render());
        check(std::isfinite(sum), "a picture all the same: " + std::to_string(value));
    }
}

// Which of two lines lies over the other where they cross.
void testOrder()
{
    std::printf("-- the order of lines\n");
    const UsdStageRefPtr stage = wideStage();
    // Edges alone, without a face: one from side to side and one from the top down. They cross in the middle.
    const auto addLine = [&](const char* path, const GfVec3f& a, const GfVec3f& b, float z) {
        const UsdGeomMesh mesh = UsdGeomMesh::Define(stage, SdfPath(path));
        mesh.CreatePointsAttr().Set(VtVec3fArray{a + GfVec3f(0, 0, z), b + GfVec3f(0, 0, z)});
        mesh.CreateFaceVertexCountsAttr().Set(VtIntArray());
        mesh.CreateFaceVertexIndicesAttr().Set(VtIntArray());
        setPairs(mesh, "npr:forcedEdges", {0, 1});
        return mesh.GetPrim();
    };
    const UsdPrim wide = addLine("/World/Wide", GfVec3f(-4, 0, 0), GfVec3f(4, 0, 0), 0.0f);
    const UsdPrim high = addLine("/World/High", GfVec3f(0, -4, 0), GfVec3f(0, 4, 0), 0.0f);
    UsdPrim red = addStyle(stage, "/Styles/Red"), blue = addStyle(stage, "/Styles/Blue");
    setColor(red, kRed);
    setColor(blue, kBlue);
    for (const UsdPrim& style : {red, blue})
        setWidth(style, 10.0f);
    bind(wide, "npr:style", "/Styles/Red");
    bind(high, "npr:style", "/Styles/Blue");
    const auto order = [](const UsdPrim& style, int value) {
        set(style, "npr:order", SdfValueTypeNames->Int, VtValue(value));
    };
    Viewport viewport(stage, kCamera);
    const auto middle = [&] { return color(viewport.render(), 100, 100); };
    const Result plain = viewport.render();
    check(color(plain, 100, 100) == kRed, "by color where nothing says otherwise");
    order(blue, 1);
    check(middle() == kBlue, "the higher one is on top");
    order(red, 2);
    check(middle() == kRed, "and the other one, once it is higher");
    order(red, -2);
    order(blue, -1);
    check(middle() == kBlue, "below 0 too");
    order(red, 7);
    order(blue, 7);
    check(viewport.render().color == plain.color, "two that are the same are as without any");

    for (const std::string& medium : {"oil", "pastel", "crayon"})
    {
        for (const UsdPrim& style : {red, blue})
        {
            set(style, "npr:medium", SdfValueTypeNames->Token, VtValue(TfToken(medium)));
            set(style, "npr:load", SdfValueTypeNames->Float, VtValue(4.0f));
            set(style, "npr:touch", SdfValueTypeNames->Float, VtValue(1.0f));
        }
        const auto isBlue = [&] {
            const GfVec3f c = middle();
            return c[2] > c[0];
        };
        order(red, 0);
        order(blue, 1);
        const bool isFirst = isBlue();
        order(red, 2);
        check(isFirst && !isBlue(), medium);
    }
    for (const UsdPrim& style : {red, blue})
        set(style, "npr:medium", SdfValueTypeNames->Token, VtValue(TfToken("ink")));

    std::printf("-- and of types\n");
    // The front of a cube without a perspective is a square of outlines, over which the edge goes.
    const UsdGeomSphere ball = UsdGeomSphere::Define(stage, SdfPath("/World/Ball"));
    ball.CreateRadiusAttr().Set(2.0);
    UsdGeomXformCommonAPI(ball).SetTranslate(GfVec3d(0, 0, -5));
    wide.SetActive(false);
    bind(ball.GetPrim(), "npr:style", "/Styles/Red");
    order(red, 0);
    order(blue, 0);
    check(color(viewport.render(), 100, 80) == kRed, "an outline lies over an edge");
    order(blue, 1);
    check(color(viewport.render(), 100, 80) == kBlue, "but not over a higher one");
    order(blue, 0);
    viewport.set("npr:authored:order", VtValue(1));
    blue.RemoveProperty(TfToken("npr:order"));
    check(color(viewport.render(), 100, 80) == kBlue, "a setting for the type says so too");
    order(blue, 0);
    check(color(viewport.render(), 100, 80) == kRed, "and a style wins over it");

    std::printf("-- hidden lines stay below\n");
    ball.GetPrim().SetActive(false);
    wide.SetActive(true);
    UsdGeomXformCommonAPI(UsdGeomMesh(wide)).SetTranslate(GfVec3d(0, 0, -3));
    const UsdGeomMesh pane = addPanel(stage, "/World/Pane", 6.0f, -1.0f);
    const UsdPrim none = addStyle(stage, "/Styles/None");
    set(none, "npr:show", SdfValueTypeNames->Bool, VtValue(false));
    bind(pane.GetPrim(), "npr:style", "/Styles/None");
    bind(wide, "npr:hidden:style", "/Styles/Red");
    set(red, "npr:dashes", SdfValueTypeNames->FloatArray, VtValue(VtFloatArray()));
    order(red, 100);
    const Result hidden = viewport.render();
    check(color(hidden, 75, 100) == kRed, "one shows");
    check(color(hidden, 100, 100) == kBlue, "but not over a visible one, however high it is");
}

// A pencil, from each place that can ask for one, and the paper.
void testPencil()
{
    std::printf("-- a pencil\n");
    const UsdStageRefPtr stage = panelStage();
    UsdPrim panel = stage->GetPrimAtPath(SdfPath("/World/Panel"));
    Viewport viewport(stage, kCamera);
    viewport.set("npr:width", VtValue(8.0f));
    const auto all = [](const Result& result) {
        float sum = 0.0f;
        for (size_t p = 3; p < result.color.size(); p += 4)
            sum += result.color[p];
        return sum;
    };
    const Result plain = viewport.render();
    viewport.set("npr:medium", VtValue(std::string("pencil")));
    const Result drawn = viewport.render();
    check(all(drawn) > 0.1f * all(plain) && all(drawn) < 0.7f * all(plain), "a setting asks for it");
    check(viewport.render().color == drawn.color, "the same each time");
    const UsdPrim style = addStyle(stage, "/Styles/Lead");
    bind(panel, "npr:style", "/Styles/Lead");
    set(style, "npr:medium", SdfValueTypeNames->Token, VtValue(TfToken("ink")));
    check(viewport.render().color == plain.color, "a style wins over it");
    set(style, "npr:medium", SdfValueTypeNames->Token, VtValue(TfToken("quill")));
    check(viewport.render().color == drawn.color, "one that does not exist asks for nothing");
    set(style, "npr:touch", SdfValueTypeNames->Float, VtValue(0.2f));
    const float light = all(viewport.render());
    check(light < 0.6f * all(drawn), "a light touch");
    set(style, "npr:touch", SdfValueTypeNames->Float, VtValue(0.6f));
    set(style, "npr:darkness", SdfValueTypeNames->Float, VtValue(0.44f));
    check(isNear(all(viewport.render()), 0.5f * all(drawn), 0.05f * all(drawn)), "a pale lead");
    set(style, "npr:darkness", SdfValueTypeNames->Float, VtValue(0.88f));

    std::printf("-- the paper\n");
    viewport.set("npr:grain:size", VtValue(5.0f));
    const Result coarse = viewport.render();
    check(coarse.color != drawn.color, "a coarse one");
    // The panel is small, so few of its bumps are under a line: one sheet says little.
    float mean = 0.0f;
    for (int seed = 1; seed <= 8; ++seed)
    {
        viewport.set("npr:grain:seed", VtValue(seed));
        mean += all(viewport.render()) / all(drawn) / 8.0f;
    }
    check(isNear(mean, 1.0f, 0.06f), "has the same tone: " + std::to_string(mean));
    viewport.set("npr:grain:seed", VtValue(4));
    check(viewport.render().color != coarse.color, "another sheet");
    viewport.set("npr:grain:seed", VtValue(0));
    check(viewport.render().color == coarse.color, "and back");
    viewport.set("npr:grain:anchor", VtValue(std::string("line")));
    const Result anchored = viewport.render();
    check(anchored.color != coarse.color && isNear(all(anchored), all(drawn), 0.2f * all(drawn)), "on the lines");
    viewport.set("npr:grain:anchor", VtValue(std::string("table")));
    check(viewport.render().color == coarse.color, "an unknown place is the paper");
    viewport.set("npr:grain:anchor", VtValue(std::string("paper")));
    const float nan = std::numeric_limits<float>::quiet_NaN(), infinite = std::numeric_limits<float>::infinity();
    for (const float value : {nan, infinite, -infinite, -5.0f, 0.0f, 1e30f})
    {
        for (const char* const name : {"npr:touch", "npr:darkness"})
            set(style, name, SdfValueTypeNames->Float, VtValue(value));
        viewport.set("npr:grain:size", VtValue(value));
        check(std::isfinite(all(viewport.render())), "a picture all the same: " + std::to_string(value));
    }
    viewport.set("npr:grain:size", VtValue(1.5f));

    std::printf("-- the styles that come with the renderer\n");
    panel.RemoveProperty(TfToken("npr:style"));
    viewport.set("npr:medium", VtValue(std::string("ink")));
    std::vector<float> sums;
    for (const char* const name : {"Pencil", "SoftPencil", "PencilSketch"})
    {
        panel.GetReferences().SetReferences(
            {SdfReference(USDCC_NPR_STYLES_DIR "/pencil.usda", SdfPath("/" + std::string(name)))});
        const Result result = viewport.render();
        sums.push_back(all(result));
        check(sums.back() > 0.0f && result.color != plain.color, name);
    }
    check(sums[1] > sums[0] && sums[1] > sums[2], "the soft one is the darkest");
    for (const char* const name : {"Charcoal", "Chalk", "ColoredPencil", "SmudgedCharcoal", "Pastel", "WaxCrayon"})
    {
        panel.GetReferences().SetReferences(
            {SdfReference(USDCC_NPR_STYLES_DIR "/drymedia.usda", SdfPath("/" + std::string(name)))});
        const Result result = viewport.render();
        check(all(result) > 0.0f && result.color != plain.color, name);
    }
}

// A medium that a setting or a style can ask for, and attributes of it that change the picture, each with a value
// that no default is. No number may make a picture that can't be shown.
void testMedium(const std::string& medium, const std::vector<std::pair<const char*, float>>& numbers)
{
    std::printf("-- %s\n", medium.c_str());
    const UsdStageRefPtr stage = panelStage();
    UsdPrim panel = stage->GetPrimAtPath(SdfPath("/World/Panel"));
    Viewport viewport(stage, kCamera);
    viewport.set("npr:width", VtValue(14.0f));
    viewport.set("npr:grain:size", VtValue(4.0f));
    const Result plain = viewport.render();
    viewport.set("npr:medium", VtValue(medium));
    const Result drawn = viewport.render();
    check(drawn.color != plain.color, "a setting asks for it");
    check(viewport.render().color == drawn.color, "the same each time");
    UsdPrim style = addStyle(stage, "/Styles/Own");
    bind(panel, "npr:style", "/Styles/Own");
    set(style, "npr:medium", SdfValueTypeNames->Token, VtValue(TfToken("ink")));
    check(viewport.render().color == plain.color, "a style wins over it");
    set(style, "npr:medium", SdfValueTypeNames->Token, VtValue(TfToken(medium)));
    check(viewport.render().color == drawn.color, "and asks for it too");
    for (const auto& [name, value] : numbers)
    {
        set(style, name, SdfValueTypeNames->Float, VtValue(value));
        check(viewport.render().color != drawn.color, name);
        style.RemoveProperty(TfToken(name));
    }
    const float nan = std::numeric_limits<float>::quiet_NaN(), infinite = std::numeric_limits<float>::infinity();
    for (const float value : {nan, infinite, -infinite, -5.0f, 0.0f, 1e30f})
    {
        for (const auto& [name, usual] : numbers)
            set(style, name, SdfValueTypeNames->Float, VtValue(value));
        const Result result = viewport.render();
        const bool isPicture =
            std::all_of(result.color.begin(), result.color.end(), [](float c) { return c >= 0.0f && c <= 1.0f; });
        check(isPicture, "a picture all the same: " + std::to_string(value));
    }
}

void testSticks()
{
    testMedium("pencil", {{"npr:touch", 0.9f}, {"npr:darkness", 0.5f}, {"npr:smudge", 0.5f}});
    testMedium("pastel", {{"npr:touch", 0.4f}, {"npr:darkness", 0.5f}, {"npr:smudge", 0.5f}});
    testMedium("crayon", {{"npr:touch", 0.9f}, {"npr:darkness", 0.5f}, {"npr:relief", 2.0f}, {"npr:gloss", 0.9f}});
}

void testSpray()
{
    testMedium("airbrush", {{"npr:load", 0.3f}, {"npr:softness", 0.1f}, {"npr:speckle", 0.9f}});
    std::printf("-- the styles that come with the renderer\n");
    const UsdStageRefPtr stage = panelStage();
    Viewport viewport(stage, kCamera);
    const Result plain = viewport.render();
    for (const char* const name : {"Airbrush", "SprayCan"})
    {
        stage->GetPrimAtPath(SdfPath("/World/Panel")).GetReferences().SetReferences(
            {SdfReference(USDCC_NPR_STYLES_DIR "/spray.usda", SdfPath("/" + std::string(name)))});
        check(viewport.render().color != plain.color, name);
    }
}

// Another line under each one, from each place that can ask for it.
void testUnder()
{
    std::printf("-- a line under a line\n");
    const UsdStageRefPtr stage = panelStage();
    UsdPrim panel = stage->GetPrimAtPath(SdfPath("/World/Panel"));
    Viewport viewport(stage, kCamera);
    viewport.set("npr:width", VtValue(2.0f));
    const Result plain = viewport.render();
    viewport.set("npr:under:width", VtValue(10.0f));
    viewport.set("npr:under:color", VtValue(kRed));
    check(viewport.render().color == plain.color, "nothing until it is to be seen");
    viewport.set("npr:under:show", VtValue(true));
    const Result under = viewport.render();
    check(isNear(across(under, 80, 120, 100), 10.0f), "as wide as it should be: " +
                                                           std::to_string(across(under, 80, 120, 100)));
    check(color(under, 99, 100) == GfVec3f(0) && color(under, 96, 100)[0] == 1.0f, "under the line, in its own color");
    check(under.strokes == plain.strokes, "and no more edges are found");

    UsdPrim top = addStyle(stage, "/Styles/Top"), below = addStyle(stage, "/Styles/Below");
    bind(stage->GetPrimAtPath(SdfPath("/World")), "npr:under:style", "/Styles/Below");
    set(below, "npr:color", SdfValueTypeNames->Color3f, VtValue(kGreen));
    check(color(viewport.render(), 96, 100)[1] == 1.0f, "a style wins over the setting, from a prim above");
    viewport.set("npr:under:show", VtValue(false));
    check(color(viewport.render(), 96, 100)[1] == 1.0f, "and shows it, whatever that says");
    panel.CreateRelationship(TfToken("npr:under:style"), true).SetTargets({});
    check(viewport.render().color == plain.color, "a relationship without a target asks for none");
    panel.RemoveProperty(TfToken("npr:under:style"));

    // What it leaves out comes from the line above it.
    bind(panel, "npr:style", "/Styles/Top");
    set(top, "npr:opacity", SdfValueTypeNames->Float, VtValue(0.5f));
    set(below, "npr:width", SdfValueTypeNames->Float, VtValue(10.0f));
    check(isNear(alpha(viewport.render(), 96, 100), 0.5f), "it is like the line but for what is said about it");
    set(top, "npr:show", SdfValueTypeNames->Bool, VtValue(false));
    const Result gone = viewport.render();
    check(std::all_of(gone.color.begin(), gone.color.end(), [](float c) { return c == 0.0f; }),
          "there is none without a line");
    top.RemoveProperty(TfToken("npr:show"));
    top.RemoveProperty(TfToken("npr:opacity"));
    viewport.set("npr:width", VtValue(2.0f));
    set(below, "npr:medium", SdfValueTypeNames->Token, VtValue(TfToken("watercolor")));
    const Result washed = viewport.render();
    check(alpha(washed, 96, 100) > 0.1f && color(washed, 99, 100) == GfVec3f(0), "watercolor under ink");
    // By hand the line stays where it was.
    set(below, "npr:wobble", SdfValueTypeNames->Float, VtValue(0.3f));
    check(color(viewport.render(), 99, 100) == GfVec3f(0), "a wash that wobbles leaves the line in its place");

    std::printf("-- the styles that come with the renderer\n");
    stage->GetPrimAtPath(SdfPath("/World")).RemoveProperty(TfToken("npr:under:style"));
    panel.RemoveProperty(TfToken("npr:style"));
    for (const char* const name : {"LineAndWash", "PencilAndWash"})
    {
        panel.GetReferences().SetReferences(
            {SdfReference(USDCC_NPR_STYLES_DIR "/linewash.usda", SdfPath("/" + std::string(name)))});
        const Result result = viewport.render();
        check(across(result, 75, 125, 100) > 5.0f && result.color != plain.color, name);
    }
}

// Ink that runs out of its lines, from each place that can ask for it.
void testBleed()
{
    std::printf("-- ink that bleeds\n");
    const UsdStageRefPtr stage = panelStage();
    UsdPrim panel = stage->GetPrimAtPath(SdfPath("/World/Panel"));
    Viewport viewport(stage, kCamera);
    viewport.set("npr:width", VtValue(4.0f));
    const Result plain = viewport.render();
    viewport.set("npr:bleed", VtValue(1.5f));
    const Result frayed = viewport.render();
    check(across(frayed, 80, 120, 100) > across(plain, 80, 120, 100), "a setting asks for it");
    check(frayed.primId == plain.primId, "and picking finds the line where it was");
    UsdPrim style = addStyle(stage, "/Styles/Own");
    bind(panel, "npr:style", "/Styles/Own");
    for (const float value : {0.0f, -3.0f})
    {
        set(style, "npr:bleed", SdfValueTypeNames->Float, VtValue(value));
        check(viewport.render().color == plain.color, "a style wins over it, with " + std::to_string(value));
    }
    for (const float value : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 1e30f})
    {
        set(style, "npr:bleed", SdfValueTypeNames->Float, VtValue(value));
        const Result result = viewport.render();
        check(std::all_of(result.color.begin(), result.color.end(), [](float c) { return c >= 0.0f && c <= 1.0f; }),
              "a picture with " + std::to_string(value));
    }
    panel.RemoveProperty(TfToken("npr:style"));
    viewport.set("npr:bleed", VtValue(0.0f));
    viewport.set("npr:width", VtValue(1.5f));
    std::printf("-- the style that comes with the renderer\n");
    panel.GetReferences().SetReferences({SdfReference(USDCC_NPR_STYLES_DIR "/ink.usda", SdfPath("/BleedingInk"))});
    check(across(viewport.render(), 80, 120, 100) > 5.0f, "BleedingInk");
}

// Paint, from each place that can ask for it, and the sheet under the picture.
void testPaint()
{
    std::printf("-- paint\n");
    const UsdStageRefPtr stage = panelStage();
    UsdPrim panel = stage->GetPrimAtPath(SdfPath("/World/Panel"));
    Viewport viewport(stage, kCamera);
    viewport.set("npr:width", VtValue(12.0f));
    const auto all = [](const Result& result) {
        float sum = 0.0f;
        for (size_t p = 3; p < result.color.size(); p += 4)
            sum += result.color[p];
        return sum;
    };
    const Result plain = viewport.render();
    viewport.set("npr:medium", VtValue(std::string("oil")));
    const Result painted = viewport.render();
    check(painted.color != plain.color && all(painted) > 0.5f * all(plain), "a setting asks for it");
    check(viewport.render().color == painted.color, "the same each time");
    UsdPrim style = addStyle(stage, "/Styles/Brush");
    bind(panel, "npr:style", "/Styles/Brush");
    set(style, "npr:medium", SdfValueTypeNames->Token, VtValue(TfToken("ink")));
    check(viewport.render().color == plain.color, "a style wins over it");
    set(style, "npr:medium", SdfValueTypeNames->Token, VtValue(TfToken("oil")));
    check(viewport.render().color == painted.color, "and asks for it too");
    set(style, "npr:load", SdfValueTypeNames->Float, VtValue(0.3f));
    const float dry = all(viewport.render());
    check(dry < 0.8f * all(painted), "a brush with little paint: " + std::to_string(dry / all(painted)));
    set(style, "npr:load", SdfValueTypeNames->Float, VtValue(1.0f));
    for (const char* const name : {"npr:runOut", "npr:bristles", "npr:relief", "npr:gloss"})
    {
        // No default is this.
        set(style, name, SdfValueTypeNames->Float, VtValue(0.9f));
        check(viewport.render().color != painted.color, name);
        style.RemoveProperty(TfToken(name));
    }
    set(style, "npr:mix", SdfValueTypeNames->Float, VtValue(1.0f));
    set(style, "npr:mixColor", SdfValueTypeNames->Color3f, VtValue(GfVec3f(1.0f, 0.0f, 0.0f)));
    const Result mixed = viewport.render();
    float red = 0.0f;
    for (size_t p = 0; p < mixed.color.size(); p += 4)
        red = std::max(red, mixed.color[p]);
    check(red > 0.5f, "a second color on the brush: " + std::to_string(red));
    const float nan = std::numeric_limits<float>::quiet_NaN(), infinite = std::numeric_limits<float>::infinity();
    for (const float value : {nan, infinite, -infinite, -5.0f, 0.0f, 1e30f})
    {
        for (const char* const name : {"npr:load", "npr:runOut", "npr:bristles", "npr:relief", "npr:gloss", "npr:mix"})
            set(style, name, SdfValueTypeNames->Float, VtValue(value));
        set(style, "npr:mixColor", SdfValueTypeNames->Color3f, VtValue(GfVec3f(value)));
        const Result result = viewport.render();
        const bool isFinite = std::all_of(result.color.begin(), result.color.end(), [](float c) { return std::isfinite(c); });
        check(isFinite, "a picture all the same: " + std::to_string(value));
    }
    for (const char* const name :
         {"npr:load", "npr:runOut", "npr:bristles", "npr:relief", "npr:gloss", "npr:mix", "npr:mixColor"})
        style.RemoveProperty(TfToken(name));

    std::printf("-- the sheet\n");
    viewport.set("npr:grain:size", VtValue(6.0f));
    const Result onPlain = viewport.render();
    viewport.set("npr:paper:kind", VtValue(std::string("canvas")));
    const Result onCanvas = viewport.render();
    check(onCanvas.color != onPlain.color, "another kind of paper");
    viewport.set("npr:paper:kind", VtValue(std::string("slate")));
    check(viewport.render().color == onPlain.color, "one that does not exist is the plain one");
    viewport.set("npr:paper:kind", VtValue(std::string("canvas")));
    check(onCanvas.color[4 * at(5, 5) + 3] == 0.0f, "a picture is clear around its lines");
    viewport.set("npr:paper:show", VtValue(true));
    const Result shown = viewport.render();
    const auto isOpaque = [](const Result& result) {
        for (size_t p = 3; p < result.color.size(); p += 4)
            if (result.color[p] != 1.0f)
                return false;
        return true;
    };
    const float* const corner = &shown.color[4 * at(5, 5)];
    check(isOpaque(shown), "unless the sheet is drawn too");
    check(isNear(corner[0], 0.93f, 0.15f) && corner[0] > corner[2], "in its own color");
    check(shown.primId[at(5, 5)] == -1 && shown.depth == onCanvas.depth, "which is nothing to pick");
    viewport.set("npr:paper:color", VtValue(std::string("0.2 0.5 0.9")));
    const Result blue = viewport.render();
    check(isNear(blue.color[4 * at(5, 5)], 0.2f, 0.05f) && isNear(blue.color[4 * at(5, 5) + 2], 0.9f, 0.1f),
          "or in another");
    for (const char* const text : {"red", "1 2", "nan nan nan", "-4 9 1e30"})
    {
        viewport.set("npr:paper:color", VtValue(std::string(text)));
        const Result result = viewport.render();
        const bool isColor =
            std::all_of(result.color.begin(), result.color.end(), [](float c) { return c >= 0.0f && c <= 1.0f; });
        check(isOpaque(result) && isColor, "a picture all the same: " + std::string(text));
    }
    viewport.set("npr:paper:color", VtValue(std::string()));
    viewport.set("npr:medium", VtValue(std::string("ink")));
    panel.RemoveProperty(TfToken("npr:style"));
    const Result inked = viewport.render();
    check(isOpaque(inked) && inked.color[4 * at(70, 100)] < 0.1f, "under lines of ink too");
    viewport.set("npr:paper:show", VtValue(false));
    viewport.set("npr:paper:kind", VtValue(std::string("plain")));
    viewport.set("npr:grain:size", VtValue(1.5f));
    check(viewport.render().color == plain.color, "and back");

    std::printf("-- the styles that come with the renderer\n");
    for (const char* const name : {"Oil", "OilDryBrush", "Impasto", "Gouache"})
    {
        panel.GetReferences().SetReferences(
            {SdfReference(USDCC_NPR_STYLES_DIR "/paint.usda", SdfPath("/" + std::string(name)))});
        const Result result = viewport.render();
        check(all(result) > 0.0f && result.color != plain.color, name);
    }
}

// Watercolor, from each place that can ask for it.
void testWatercolor()
{
    std::printf("-- watercolor\n");
    const UsdStageRefPtr stage = panelStage();
    UsdPrim panel = stage->GetPrimAtPath(SdfPath("/World/Panel"));
    Viewport viewport(stage, kCamera);
    viewport.set("npr:width", VtValue(14.0f));
    viewport.set("npr:paper:kind", VtValue(std::string("coldPressed")));
    viewport.set("npr:grain:size", VtValue(6.0f));
    const auto all = [](const Result& result) {
        float sum = 0.0f;
        for (size_t p = 3; p < result.color.size(); p += 4)
            sum += result.color[p];
        return sum;
    };
    const auto isPicture = [](const Result& result) {
        for (size_t p = 0; p < result.color.size(); p += 4)
            for (int i = 0; i < 3; ++i)
                if (!(result.color[p + i] >= 0.0f && result.color[p + i] <= result.color[p + 3] &&
                      result.color[p + 3] <= 1.0f))
                    return false;
        return true;
    };
    const Result plain = viewport.render();
    viewport.set("npr:medium", VtValue(std::string("watercolor")));
    const Result washed = viewport.render();
    check(washed.color != plain.color && all(washed) > 0.3f * all(plain) && isPicture(washed), "a setting asks for it");
    check(viewport.render().color == washed.color, "the same each time");
    check(washed.primId == plain.primId, "with the same to pick");
    UsdPrim style = addStyle(stage, "/Styles/Wash");
    bind(panel, "npr:style", "/Styles/Wash");
    set(style, "npr:medium", SdfValueTypeNames->Token, VtValue(TfToken("ink")));
    check(viewport.render().color == plain.color, "a style wins over it");
    set(style, "npr:medium", SdfValueTypeNames->Token, VtValue(TfToken("watercolor")));
    check(viewport.render().color == washed.color, "and asks for it too");
    set(style, "npr:load", SdfValueTypeNames->Float, VtValue(0.5f));
    const float dry = all(viewport.render());
    check(dry < 0.8f * all(washed), "a brush with little water: " + std::to_string(dry / all(washed)));
    style.RemoveProperty(TfToken("npr:load"));
    for (const char* const name : {"npr:runOut", "npr:granulation", "npr:bristles"})
    {
        // No default is this.
        set(style, name, SdfValueTypeNames->Float, VtValue(0.95f));
        check(viewport.render().color != washed.color, name);
        style.RemoveProperty(TfToken(name));
    }
    set(style, "npr:opacity", SdfValueTypeNames->Float, VtValue(0.3f));
    const float pale = all(viewport.render());
    check(pale < 0.7f * all(washed), "less pigment in the water: " + std::to_string(pale / all(washed)));
    style.RemoveProperty(TfToken("npr:opacity"));

    // The border in another color: a coat of its own where it meets the edge in the middle, or wet with it.
    UsdPrim other = addStyle(stage, "/Styles/Other");
    bind(panel, "npr:border:style", "/Styles/Other");
    set(other, "npr:medium", SdfValueTypeNames->Token, VtValue(TfToken("watercolor")));
    set(other, "npr:color", SdfValueTypeNames->Color3f, VtValue(GfVec3f(0.8f, 0.1f, 0.1f)));
    const Result glazed = viewport.render();
    check(glazed.color != washed.color && isPicture(glazed), "two colors, one over the other");
    // Whichever of the two is laid first, the other joins it.
    set(other, "npr:wetInWet", SdfValueTypeNames->Bool, VtValue(true));
    set(style, "npr:wetInWet", SdfValueTypeNames->Bool, VtValue(true));
    const Result wet = viewport.render();
    check(wet.color != glazed.color && isPicture(wet), "npr:wetInWet");
    set(other, "npr:wetInWet", SdfValueTypeNames->Bool, VtValue(false));
    set(style, "npr:wetInWet", SdfValueTypeNames->Bool, VtValue(false));
    check(viewport.render().color == glazed.color, "and back");

    const float nan = std::numeric_limits<float>::quiet_NaN(), infinite = std::numeric_limits<float>::infinity();
    for (const float value : {nan, infinite, -infinite, -5.0f, 0.0f, 1e30f})
    {
        for (const char* const name : {"npr:load", "npr:runOut", "npr:granulation", "npr:bristles"})
            set(style, name, SdfValueTypeNames->Float, VtValue(value));
        set(style, "npr:color", SdfValueTypeNames->Color3f, VtValue(GfVec3f(value)));
        const Result result = viewport.render();
        const bool isFinite = std::all_of(result.color.begin(), result.color.end(), [](float c) { return std::isfinite(c); });
        check(isFinite && isPicture(result), "a picture all the same: " + std::to_string(value));
    }
    for (const char* const name : {"npr:load", "npr:runOut", "npr:granulation", "npr:bristles", "npr:color"})
        style.RemoveProperty(TfToken(name));
    panel.RemoveProperty(TfToken("npr:border:style"));

    std::printf("-- on the sheet\n");
    viewport.set("npr:paper:show", VtValue(true));
    const Result shown = viewport.render();
    bool isOpaque = true;
    float darkest = 1.0f;
    for (size_t p = 0; p < shown.color.size(); p += 4)
    {
        isOpaque = isOpaque && shown.color[p + 3] == 1.0f;
        darkest = std::min(darkest, shown.color[p]);
    }
    check(isOpaque && darkest < 0.5f && isNear(shown.color[4 * at(5, 5)], 0.93f, 0.15f),
          "a wash on paper that is drawn too: " + std::to_string(darkest));
    viewport.set("npr:paper:show", VtValue(false));
    check(viewport.render().color == washed.color, "and back");

    std::printf("-- the styles that come with the renderer\n");
    panel.RemoveProperty(TfToken("npr:style"));
    viewport.set("npr:medium", VtValue(std::string("ink")));
    for (const char* const name : {"Watercolor", "WatercolorWet", "WatercolorDryBrush", "InkWash", "SumiE"})
    {
        panel.GetReferences().SetReferences(
            {SdfReference(USDCC_NPR_STYLES_DIR "/watercolor.usda", SdfPath("/" + std::string(name)))});
        const Result result = viewport.render();
        check(all(result) > 0.0f && result.color != plain.color && isPicture(result), name);
    }
}

// Another style by reference composes everything below again. Shapes that stay the same are not built
// again, but any change of one still is.
void testSwap()
{
    std::printf("-- another style by reference\n");
    const UsdStageRefPtr stage = panelStage();
    const UsdPrim world = stage->GetPrimAtPath(SdfPath("/World"));
    UsdGeomMesh panel(stage->GetPrimAtPath(SdfPath("/World/Panel")));
    const auto place = [](const auto& shape, double x, double y) {
        UsdGeomXformCommonAPI(shape).SetTranslate(GfVec3d(x, y, 0));
    };
    UsdGeomSphere sphere = UsdGeomSphere::Define(stage, SdfPath("/World/Ball"));
    sphere.CreateRadiusAttr().Set(1.5);
    place(sphere, -6, 6);
    // A cube's cage: a rounded one, but for a crease.
    UsdGeomMesh smooth = UsdGeomMesh::Define(stage, SdfPath("/World/Smooth"));
    VtVec3fArray corners;
    for (int i = 0; i < 8; ++i)
        corners.push_back(GfVec3f(i & 1 ? 2 : -2, i & 2 ? 2 : -2, i & 4 ? 2 : -2));
    smooth.CreatePointsAttr().Set(corners);
    smooth.CreateFaceVertexCountsAttr().Set(VtIntArray(6, 4));
    smooth.CreateFaceVertexIndicesAttr().Set(
        VtIntArray{0, 2, 3, 1, 4, 5, 7, 6, 0, 1, 5, 4, 2, 6, 7, 3, 0, 4, 6, 2, 1, 3, 7, 5});
    smooth.CreateSubdivisionSchemeAttr().Set(UsdGeomTokens->catmullClark);
    smooth.CreateCreaseIndicesAttr().Set(VtIntArray{4, 5});
    smooth.CreateCreaseLengthsAttr().Set(VtIntArray{2});
    smooth.CreateCreaseSharpnessesAttr().Set(VtFloatArray{10.0f});
    place(smooth, 6, 6);
    UsdGeomPointInstancer studs = UsdGeomPointInstancer::Define(stage, SdfPath("/World/Studs"));
    UsdGeomCube stud = UsdGeomCube::Define(stage, SdfPath("/World/Studs/Stud"));
    stud.CreateSizeAttr().Set(1.0);
    UsdGeomXformCommonAPI(stud).SetRotate(GfVec3f(30, 40, 0));
    studs.CreatePrototypesRel().SetTargets({stud.GetPath()});
    studs.CreateProtoIndicesAttr().Set(VtIntArray{0, 0});
    studs.CreatePositionsAttr().Set(VtVec3fArray{GfVec3f(-6, -6, 0), GfVec3f(6, -6, 0)});

    const auto look = [&](const char* file, const char* name) {
        world.GetReferences().SetReferences(
            {SdfReference(std::string(USDCC_NPR_STYLES_DIR) + file, SdfPath("/" + std::string(name)))});
    };
    Viewport viewport(stage, kCamera);
    const Result plain = viewport.render();
    check(plain.built == 4, "all shapes are built once: " + std::to_string(plain.built));
    look("/ink.usda", "BrushPen");
    const Result brush = viewport.render();
    check(brush.color != plain.color, "the look changes");
    check(brush.built == 0, "and no shape is built: " + std::to_string(brush.built));
    look("/pencil.usda", "Pencil");
    check(viewport.render().built == 0, "nor for the next one");
    look("/ink.usda", "BrushPen");
    check(viewport.render().color == brush.color, "the same picture again");

    std::printf("-- together with a shape\n");
    bool isBrush = true;
    // A new viewport knows nothing of what was there before.
    const auto changes = [&](const char* what, const std::function<void()>& change) {
        const std::vector<float> before = viewport.render().color;
        for (const bool alone : {true, false})
        {
            if (alone)
                change();
            else
            {
                look(isBrush ? "/ink.usda" : "/pencil.usda", isBrush ? "GPen" : "Pencil");
                isBrush = !isBrush;
            }
            const Result result = viewport.render();
            check(result.built == (alone ? 1 : 0) && result.color != before,
                  std::string(what) + (alone ? "" : ", then a style") + ": " + std::to_string(result.built));
            Viewport other(stage, kCamera);
            check(other.render().color == result.color, "  as in a new viewport");
        }
    };
    changes("a radius", [&] { sphere.GetRadiusAttr().Set(2.0); });
    changes("a point", [&] {
        VtVec3fArray points;
        panel.GetPointsAttr().Get(&points);
        points[5] = GfVec3f(4, 2, 0);
        panel.GetPointsAttr().Set(points);
    });
    changes("faces", [&] {
        panel.GetFaceVertexCountsAttr().Set(VtIntArray{4});
        panel.GetFaceVertexIndicesAttr().Set(VtIntArray{0, 1, 4, 3});
    });
    changes("a forced edge", [&] { setPairs(panel, "npr:forcedEdges", {0, 4}); });
    changes("no crease", [&] { smooth.GetCreaseSharpnessesAttr().Set(VtFloatArray{0.0f}); });
    changes("no subdivision", [&] { smooth.GetSubdivisionSchemeAttr().Set(UsdGeomTokens->none); });
    changes("a prototype", [&] { stud.GetSizeAttr().Set(2.0); });
    changes("a hole", [&] { smooth.CreateHoleIndicesAttr().Set(VtIntArray{1}); });

    // Both in one step.
    SdfLayerHandle layer = stage->GetRootLayer();
    {
        SdfChangeBlock block;
        layer->SetField(SdfPath("/World/Ball.radius"), SdfFieldKeys->Default, VtValue(1.0));
        look("/ink.usda", "TechnicalPen");
    }
    const Result both = viewport.render();
    check(both.built == 1, "a style and a radius at once: " + std::to_string(both.built));
    Viewport other(stage, kCamera);
    check(other.render().color == both.color, "  as in a new viewport");
}

// A panel's settings from a RenderSettings prim, against the same ones from the host.
void testStageSettings()
{
    std::printf("-- settings from the stage\n");
    const UsdStageRefPtr stage = panelStage();
    // Something behind the panel, for hidden lines.
    addPanel(stage, "/World/Behind", 1.5f, -2.0f);
    UsdPrim first = UsdRenderSettings::Define(stage, SdfPath("/Render/First")).GetPrim();
    UsdPrim second = UsdRenderSettings::Define(stage, SdfPath("/Render/Second")).GetPrim();
    setWidth(first, 6.0f);
    setColor(first, kRed);
    set(first, "npr:authored:width", SdfValueTypeNames->Double, VtValue(3.0));
    set(first, "npr:authored:color", SdfValueTypeNames->Color3f, VtValue(kGreen));
    set(first, "npr:border:opacity", SdfValueTypeNames->Float, VtValue(0.5f));
    set(first, "npr:authored:dashes", SdfValueTypeNames->FloatArray, VtValue(VtFloatArray{5, 5}));
    set(first, "npr:hidden:show", SdfValueTypeNames->Bool, VtValue(true));
    set(first, "npr:hidden:dashes", SdfValueTypeNames->String, VtValue(std::string("3 2")));
    setWidth(second, 2.0f);

    Viewport viewport(stage, kCamera), host(stage, kCamera);
    const std::vector<float> plain = host.render().color;
    check(viewport.render().color == plain, "a prim that is not active changes nothing");
    viewport.activate("/Render/First");
    host.set("npr:width", VtValue(6.0f));
    host.set("npr:color", VtValue(kRed));
    host.set("npr:authored:width", VtValue(3.0f));
    host.set("npr:authored:color", VtValue(kGreen));
    host.set("npr:border:opacity", VtValue(0.5f));
    host.set("npr:authored:dashes", VtValue(std::string("5 5")));
    host.set("npr:hidden:show", VtValue(true));
    host.set("npr:hidden:dashes", VtValue(std::string("3 2")));
    const Result result = viewport.render();
    check(result.color == host.render().color, "the active one does what a host's settings do");
    check(result.color != plain && isNear(across(result, 80, 120, 76), 3.0f), "and it shows");

    std::printf("-- the host's settings\n");
    viewport.set("npr:authored:width", VtValue(8.0f));
    check(isNear(across(viewport.render(), 80, 120, 76), 8.0f), "win when they are changed");
    viewport.set("npr:authored:width", VtValue(0.0f));
    check(viewport.render().color == result.color, "and leave it to the prim at their default");

    std::printf("-- edits\n");
    first.GetAttribute(TfToken("npr:authored:width")).Set(5.0);
    check(isNear(across(viewport.render(), 80, 120, 76), 5.0f), "are seen");
    first.RemoveProperty(TfToken("npr:authored:width"));
    check(isNear(across(viewport.render(), 80, 120, 76), 6.0f), "also when a setting goes away");
    first.GetAttribute(TfToken("npr:width")).Block();
    check(isNear(across(viewport.render(), 80, 120, 76), 1.5f), "or is blocked");
    viewport.activate("/Render/Second");
    check(isNear(across(viewport.render(), 80, 120, 76), 2.0f), "and when another prim is active");

    std::printf("-- the other settings\n");
    const auto segments = [&] { return viewport.render().segments; };
    const int hidden = segments();
    set(second, "npr:hideOccluded", SdfValueTypeNames->Bool, VtValue(false));
    check(segments() > hidden, "hideOccluded");
    second.RemoveProperty(TfToken("npr:hideOccluded"));
    set(second, "npr:hideOccluded", SdfValueTypeNames->Token, VtValue(TfToken("maybe")));
    check(segments() == hidden, "one of the wrong type is ignored");
    set(second, "npr:authored:show", SdfValueTypeNames->Bool, VtValue(false));
    check(viewport.render().primId[at(99, 100)] == -1, "a type that is not shown");
}

// Settings that change what the lines are, on a shape of its own.
void testStageGeometry()
{
    std::printf("-- crease angle and curve tolerance from the stage\n");
    const UsdStageRefPtr stage = wideStage();
    UsdGeomMesh mesh = UsdGeomMesh::Define(stage, SdfPath("/World/Roof"));
    // Two faces with an angle of about 53 degrees between their normals.
    mesh.CreatePointsAttr().Set(VtVec3fArray{GfVec3f(-2, -2, -1), GfVec3f(0, -2, 0), GfVec3f(2, -2, -1),
                                             GfVec3f(-2, 2, -1), GfVec3f(0, 2, 0), GfVec3f(2, 2, -1)});
    mesh.CreateFaceVertexCountsAttr().Set(VtIntArray{4, 4});
    mesh.CreateFaceVertexIndicesAttr().Set(VtIntArray{0, 1, 4, 3, 1, 2, 5, 4});
    mesh.CreateSubdivisionSchemeAttr().Set(UsdGeomTokens->none);
    const UsdPrim settings = UsdRenderSettings::Define(stage, SdfPath("/Render")).GetPrim();
    Viewport viewport(stage, kCamera);
    viewport.activate("/Render");
    check(viewport.render().primId[at(100, 100)] >= 0, "a crease");
    set(settings, "npr:creaseAngle", SdfValueTypeNames->Float, VtValue(60.0f));
    check(viewport.render().primId[at(100, 100)] == -1, "is none with a larger angle");
    mesh.GetPrim().SetActive(false);
    UsdGeomSphere::Define(stage, SdfPath("/World/Ball")).CreateRadiusAttr().Set(5.0);
    const int fine = viewport.render().segments;
    set(settings, "npr:curveTolerance", SdfValueTypeNames->Float, VtValue(2.0f));
    const int coarse = viewport.render().segments;
    check(coarse > 0 && coarse < fine, "fewer pieces: " + std::to_string(coarse) + " of " + std::to_string(fine));
}

void testWidths()
{
    std::printf("-- widths\n");
    for (const float width : {0.25f, 1.0f, 3.0f, 12.5f})
    {
        Viewport viewport(panelStage(), kCamera);
        viewport.set("npr:authored:width", VtValue(width));
        check(isNear(across(viewport.render(), 80, 120, 100), width), std::to_string(width) + " pixels");
    }
    Viewport viewport(panelStage(), kCamera);
    viewport.set("npr:width", VtValue(0.0f));
    check(viewport.render().linePixels() == 0, "a line width of 0 draws nothing");
}

void testPrims()
{
    std::printf("-- prims\n");
    UsdStageRefPtr stage = panelStage();
    const UsdPrim panel = stage->GetPrimAtPath(SdfPath("/World/Panel"));
    const UsdPrim thick = addStyle(stage, "/Styles/Thick");
    setWidth(thick, 5.0f);
    const UsdPrim red = addStyle(stage, "/Styles/Red");
    setColor(red, kRed);
    set(red, "npr:dashes", SdfValueTypeNames->FloatArray, VtValue(VtFloatArray{2, 2}));
    bind(panel, "npr:style", "/Styles/Thick");
    bind(panel, "npr:authored:style", "/Styles/Red");
    Viewport viewport(stage, kCamera);
    Result result = viewport.render();
    check(isNear(across(result, 60, 80, 90), 5.0f) && color(result, 70, 90) == GfVec3f(0), "a style for all lines");
    check(color(result, 99, 75) == kRed && alpha(result, 99, 85) == 0.0f, "one for the forced edges, on top of that");

    viewport.set("npr:width", VtValue(2.0f));
    viewport.set("npr:color", VtValue(kGreen));
    result = viewport.render();
    check(isNear(across(result, 60, 80, 90), 5.0f) && color(result, 70, 90) == kGreen,
          "what a style leaves open is up to the settings");

    // A style for hidden lines makes them visible.
    addPanel(stage, "/World/Back", 1.0f, -1.0f);
    const UsdPrim hidden = addStyle(stage, "/Styles/Hidden");
    setColor(hidden, kBlue);
    set(hidden, "npr:dashes", SdfValueTypeNames->FloatArray, VtValue(VtFloatArray()));
    bind(stage->GetPrimAtPath(SdfPath("/World/Back")), "npr:hidden:style", "/Styles/Hidden");
    result = viewport.render();
    check(isNear(across(result, 85, 95, 105), 1.0f) && color(result, 89, 105)[2] > 0.4f,
          "a style for hidden lines shows them");
}

void testInheritance()
{
    std::printf("-- inheritance\n");
    UsdStageRefPtr stage = wideStage();
    UsdGeomXform::Define(stage, SdfPath("/World"));
    UsdGeomXform::Define(stage, SdfPath("/World/Group"));
    addPanel(stage, "/World/Group/A", 3.0f, 0.0f);
    addPanel(stage, "/World/B", 5.0f, 0.0f);
    for (const auto& [name, width] : std::map<std::string, float>{{"Three", 3.0f}, {"Five", 5.0f}, {"Seven", 7.0f}})
        setWidth(addStyle(stage, ("/Styles/" + name).c_str()), width);
    bind(stage->GetPrimAtPath(SdfPath("/World")), "npr:style", "/Styles/Three");
    Viewport viewport(stage, kCamera);
    const auto a = [&](const Result& r) { return across(r, 60, 80, 90); };
    const auto b = [&](const Result& r) { return across(r, 40, 58, 90); };
    Result result = viewport.render();
    check(isNear(a(result), 3.0f) && isNear(b(result), 3.0f), "a style applies to all below");

    // Each of these is an edit of a stage that is shown already.
    bind(stage->GetPrimAtPath(SdfPath("/World/Group")), "npr:style", "/Styles/Five");
    result = viewport.render();
    check(isNear(a(result), 5.0f) && isNear(b(result), 3.0f), "a nearer one wins");
    bind(stage->GetPrimAtPath(SdfPath("/World/Group/A")), "npr:border:style", "/Styles/Seven");
    result = viewport.render();
    check(isNear(a(result), 7.0f) && isNear(b(result), 3.0f), "one for a type adds to it");
    bind(stage->GetPrimAtPath(SdfPath("/World")), "npr:border:style", "/Styles/Five");
    result = viewport.render();
    check(isNear(a(result), 7.0f) && isNear(b(result), 5.0f), "also from further up");
    stage->GetPrimAtPath(SdfPath("/World/Group/A")).RemoveProperty(TfToken("npr:border:style"));
    result = viewport.render();
    check(isNear(a(result), 5.0f), "taking it away brings the parent's back");
    stage->GetPrimAtPath(SdfPath("/World/Group")).CreateRelationship(TfToken("npr:border:style"), true).SetTargets({});
    stage->GetPrimAtPath(SdfPath("/World/Group")).GetRelationship(TfToken("npr:style")).SetTargets({});
    check(isNear(a(viewport.render()), 1.5f), "no targets is no style");
}

void testEdits()
{
    std::printf("-- edits\n");
    UsdStageRefPtr stage = panelStage();
    const UsdPrim panel = stage->GetPrimAtPath(SdfPath("/World/Panel"));
    Viewport viewport(stage, kCamera);
    const auto width = [&] { return across(viewport.render(), 60, 80, 90); };
    bind(panel, "npr:style", "/Styles/A");
    check(isNear(width(), 1.5f), "a style that is not there changes nothing");
    UsdPrim style = addStyle(stage, "/Styles/A");
    check(isNear(width(), 1.5f), "nor does an empty one");
    setWidth(style, 4.0f);
    check(isNear(width(), 4.0f), "its first attribute");
    setWidth(style, 6.0f);
    check(isNear(width(), 6.0f), "an edit of it");
    setColor(style, kRed);
    check(color(viewport.render(), 70, 90) == kRed, "another attribute");
    style.RemoveProperty(TfToken("npr:width"));
    check(isNear(width(), 1.5f), "taking one away");
    set(style, "npr:show", SdfValueTypeNames->Bool, VtValue(false));
    check(viewport.render().linePixels() == 0, "a style can turn lines off");
    stage->RemovePrim(SdfPath("/Styles/A"));
    check(isNear(width(), 1.5f), "taking the style away");
}

void testInstances()
{
    std::printf("-- instances\n");
    // A part that brings its styles along, placed twice by reference as instances.
    UsdStageRefPtr stage = wideStage();
    stage->CreateClassPrim(SdfPath("/Part"));
    addPanel(stage, "/Part/Panel", 1.0f, 0.0f);
    setWidth(addStyle(stage, "/Part/Styles/Thick"), 5.0f);
    bind(stage->GetPrimAtPath(SdfPath("/Part/Panel")), "npr:style", "/Part/Styles/Thick");
    for (const auto& [name, x] : std::map<std::string, double>{{"One", -5.0}, {"Two", 5.0}})
    {
        UsdGeomXform placed = UsdGeomXform::Define(stage, SdfPath("/World/" + name));
        placed.GetPrim().GetReferences().AddInternalReference(SdfPath("/Part"));
        placed.GetPrim().SetInstanceable(true);
        UsdGeomXformCommonAPI(placed).SetTranslate(GfVec3d(x, 0, 0));
    }
    Viewport viewport(stage, kCamera);
    Result result = viewport.render();
    check(stage->GetPrimAtPath(SdfPath("/World/One")).IsInstance(), "native instances");
    check(isNear(across(result, 30, 48, 95), 5.0f) && isNear(across(result, 130, 148, 95), 5.0f),
          "a style inside a part arrives: " + std::to_string(across(result, 30, 48, 95)));
    setWidth(stage->GetPrimAtPath(SdfPath("/Part/Styles/Thick")), 3.0f);
    result = viewport.render();
    check(isNear(across(result, 30, 48, 95), 3.0f) && isNear(across(result, 130, 148, 95), 3.0f),
          "and so does an edit of it");
    // On an instance, and above both.
    setWidth(addStyle(stage, "/Styles/Eight"), 8.0f);
    setColor(addStyle(stage, "/Styles/Red"), kRed);
    const auto one = [&](const Result& r) { return across(r, 25, 48, 95); };
    const auto two = [&](const Result& r) { return across(r, 125, 148, 95); };
    bind(stage->GetPrimAtPath(SdfPath("/World")), "npr:style", "/Styles/Red");
    result = viewport.render();
    check(isNear(one(result), 3.0f) && color(result, 40, 95) == GfVec3f(0), "the part's own style wins over one from outside");
    bind(stage->GetPrimAtPath(SdfPath("/World")), "npr:border:style", "/Styles/Red");
    result = viewport.render();
    check(isNear(one(result), 3.0f) && color(result, 40, 95) == kRed && color(result, 140, 95) == kRed,
          "one for a type adds to it, in both instances");
    bind(stage->GetPrimAtPath(SdfPath("/World/One")), "npr:border:style", "/Styles/Eight");
    result = viewport.render();
    check(isNear(one(result), 8.0f) && isNear(two(result), 3.0f) && color(result, 40, 95) == GfVec3f(0) &&
              color(result, 140, 95) == kRed,
          "one instance has another style than the other");
    stage->GetPrimAtPath(SdfPath("/World/One")).RemoveProperty(TfToken("npr:border:style"));
    result = viewport.render();
    check(isNear(one(result), 3.0f) && color(result, 40, 95) == kRed, "until that is taken away");

    // A point instancer.
    UsdStageRefPtr points = wideStage();
    UsdGeomPointInstancer instancer = UsdGeomPointInstancer::Define(points, SdfPath("/World/Many"));
    addPanel(points, "/World/Many/Protos/Panel", 1.0f, 0.0f);
    instancer.CreatePrototypesRel().SetTargets({SdfPath("/World/Many/Protos/Panel")});
    instancer.CreateProtoIndicesAttr().Set(VtIntArray{0, 0});
    instancer.CreatePositionsAttr().Set(VtVec3fArray{GfVec3f(-5, 0, 0), GfVec3f(5, 0, 0)});
    setWidth(addStyle(points, "/Styles/Wide"), 4.0f);
    bind(points->GetPrimAtPath(SdfPath("/World/Many/Protos/Panel")), "npr:style", "/Styles/Wide");
    Viewport other(points, kCamera);
    result = other.render();
    check(isNear(across(result, 30, 48, 95), 4.0f) && isNear(across(result, 130, 148, 95), 4.0f),
          "a point instancer's prototype has a style");
    points->GetPrimAtPath(SdfPath("/World/Many/Protos/Panel")).RemoveProperty(TfToken("npr:style"));
    bind(points->GetPrimAtPath(SdfPath("/World/Many")), "npr:style", "/Styles/Wide");
    result = other.render();
    check(isNear(across(result, 30, 48, 95), 4.0f), "also from the instancer");

    // A prototype that is somewhere else.
    addPanel(points, "/Elsewhere/Panel", 1.0f, 0.0f);
    instancer.GetPrototypesRel().SetTargets({SdfPath("/Elsewhere/Panel")});
    result = other.render();
    check(isNear(across(result, 30, 48, 95), 1.5f), "a prototype elsewhere has none from the instancer");
    setWidth(addStyle(points, "/Styles/Six"), 6.0f);
    bind(points->GetPrimAtPath(SdfPath("/Elsewhere")), "npr:style", "/Styles/Six");
    result = other.render();
    check(isNear(across(result, 30, 48, 95), 6.0f), "but the one from its own parent");
}

// Two models of two parts each, all of them native instances. The first model is on the left, and the
// first part of each below the second.
void testNested()
{
    std::printf("-- nested\n");
    UsdStageRefPtr stage = wideStage();
    stage->CreateClassPrim(SdfPath("/Part"));
    addPanel(stage, "/Part/Panel", 1.0f, 0.0f);
    stage->CreateClassPrim(SdfPath("/Model"));
    const auto place = [&](const char* path, const char* what, const GfVec3d& where) {
        UsdGeomXform placed = UsdGeomXform::Define(stage, SdfPath(path));
        placed.GetPrim().GetReferences().AddInternalReference(SdfPath(what));
        placed.GetPrim().SetInstanceable(true);
        UsdGeomXformCommonAPI(placed).SetTranslate(where);
    };
    place("/Model/A", "/Part", GfVec3d(0, 0, 0));
    place("/Model/B", "/Part", GfVec3d(0, 4, 0));
    setWidth(addStyle(stage, "/Model/Styles/Seven"), 7.0f);
    UsdGeomXform::Define(stage, SdfPath("/World"));
    place("/World/One", "/Model", GfVec3d(-5, 0, 0));
    place("/World/Two", "/Model", GfVec3d(5, 0, 0));
    for (const auto& [name, width] : std::map<std::string, float>{{"Three", 3.0f}, {"Five", 5.0f}})
        setWidth(addStyle(stage, ("/Styles/" + name).c_str()), width);

    Viewport viewport(stage, kCamera);
    const auto widths = [&](float oneA, float oneB, float twoA, float twoB, const std::string& what) {
        const Result r = viewport.render();
        const float found[] = {across(r, 25, 48, 95), across(r, 25, 48, 135), across(r, 125, 148, 95),
                               across(r, 125, 148, 135)};
        const bool ok = isNear(found[0], oneA) && isNear(found[1], oneB) && isNear(found[2], twoA) && isNear(found[3], twoB);
        check(ok, what);
        if (!ok)
            std::printf("     found %g %g %g %g\n", found[0], found[1], found[2], found[3]);
    };
    const auto prim = [&](const char* path) { return stage->GetPrimAtPath(SdfPath(path)); };
    widths(1.5f, 1.5f, 1.5f, 1.5f, "no styles");
    bind(prim("/World"), "npr:style", "/Styles/Three");
    widths(3, 3, 3, 3, "from above both models, two levels down");
    bind(prim("/World/One"), "npr:style", "/Styles/Five");
    widths(5, 5, 3, 3, "one model");
    bind(prim("/Model/B"), "npr:style", "/Model/Styles/Seven");
    widths(5, 7, 3, 7, "one part of both");
    prim("/Model/A").CreateRelationship(TfToken("npr:style"), true).SetTargets({});
    widths(1.5f, 7, 1.5f, 7, "no targets in a part keep the outer style away");
    prim("/Model/A").RemoveProperty(TfToken("npr:style"));
    prim("/Model/B").RemoveProperty(TfToken("npr:style"));
    prim("/World/One").RemoveProperty(TfToken("npr:style"));
    widths(3, 3, 3, 3, "back to the one above");
    setWidth(prim("/Styles/Three"), 4.0f);
    widths(4, 4, 4, 4, "an edit of the style itself");
    prim("/World/Two").SetActive(false);
    bind(prim("/World/One"), "npr:style", "/Styles/Five");
    widths(5, 5, 0, 0, "one model gone");
    prim("/World/Two").SetActive(true);
    widths(5, 5, 4, 4, "and back again");

    // A point instancer inside the part.
    UsdGeomPointInstancer many = UsdGeomPointInstancer::Define(stage, SdfPath("/Part/Many"));
    addPanel(stage, "/Part/Many/Protos/Panel", 1.0f, 0.0f);
    many.CreatePrototypesRel().SetTargets({SdfPath("/Part/Many/Protos/Panel")});
    many.CreateProtoIndicesAttr().Set(VtIntArray{0});
    many.CreatePositionsAttr().Set(VtVec3fArray{GfVec3f(0, -5, 0)});
    const Result below = viewport.render();
    check(isNear(across(below, 25, 48, 45), 5.0f) && isNear(across(below, 125, 148, 45), 4.0f),
          "a point instancer in a part has the styles of the part's places");

    // The same as a stage that is new to the renderer.
    Viewport fresh(stage, kCamera);
    check(fresh.render().color == viewport.render().color, "ends in the picture a new renderer makes");
}

}  // namespace

// Widths are pixels of a picture as high as the reference. These pictures are 200 pixels high.
void testReference()
{
    std::printf("-- the reference height\n");
    const auto middle = [](Viewport& viewport) { return across(viewport.render(), 80, 120, 100); };
    {
        Viewport viewport(panelStage(), kCamera);
        viewport.set("npr:width", VtValue(2.0f));
        check(isNear(middle(viewport), 2.0f), "with 0, a width is in pixels of any picture");
        viewport.set("npr:referenceHeight", VtValue(100.0f));
        check(isNear(middle(viewport), 4.0f), "a picture twice as high has lines twice as wide");
        viewport.set("npr:referenceHeight", VtValue(400.0f));
        check(isNear(middle(viewport), 1.0f), "and one half as high has them half as wide");
        viewport.set("npr:authored:width", VtValue(3.0f));
        check(isNear(middle(viewport), 1.5f), "the width of a type too");
        viewport.set("npr:referenceHeight", VtValue(1080.0f));
        check(isNear(middle(viewport), 3.0f * 200.0f / 1080.0f), "a host that says nothing has 1080");
    }

    std::printf("-- of a style\n");
    {
        const UsdStageRefPtr stage = panelStage();
        const UsdPrim pen = addStyle(stage, "/Styles/Pen");
        setWidth(pen, 2.0f);
        bind(stage->GetPrimAtPath(SdfPath("/World/Panel")), "npr:style", "/Styles/Pen");
        Viewport viewport(stage, kCamera);
        const auto setOwn = [&](float height) {
            set(pen, "npr:referenceHeight", SdfValueTypeNames->Float, VtValue(height));
        };
        viewport.set("npr:referenceHeight", VtValue(100.0f));
        check(isNear(middle(viewport), 4.0f), "one that has none goes by the settings");
        setOwn(200.0f);
        check(isNear(middle(viewport), 2.0f), "its own wins");
        setOwn(800.0f);
        check(isNear(middle(viewport), 0.5f), "whatever it is");
        setOwn(0.0f);
        check(isNear(middle(viewport), 2.0f), "0 is a width in pixels of any picture");
        setOwn(800.0f);
        viewport.set("npr:referenceHeight", VtValue(0.0f));
        check(isNear(middle(viewport), 2.0f), "and so is every width if the settings say 0");
    }

    std::printf("-- from the stage\n");
    {
        const UsdStageRefPtr stage = panelStage();
        const UsdPrim settings = UsdRenderSettings::Define(stage, SdfPath("/Render")).GetPrim();
        setWidth(settings, 2.0f);
        set(settings, "npr:referenceHeight", SdfValueTypeNames->Float, VtValue(50.0f));
        Viewport viewport(stage, kCamera);
        viewport.activate("/Render");
        check(isNear(middle(viewport), 2.0f), "a host that says 0 wins");
        // As a host is that says nothing.
        viewport.set("npr:referenceHeight", VtValue(1080.0f));
        check(isNear(middle(viewport), 8.0f), "the active RenderSettings prim says it");
        set(settings, "npr:authored:referenceHeight", SdfValueTypeNames->Float, VtValue(200.0f));
        check(isNear(middle(viewport), 8.0f), "no type has its own");
    }

    std::printf("-- the whole picture\n");
    {
        Viewport viewport(panelStage(), kCamera);
        viewport.set("npr:width", VtValue(2.0f));
        viewport.set("npr:referenceHeight", VtValue(200.0f));
        check(isNear(middle(viewport), 2.0f), "is the buffer for a host that says nothing");
        // A host shows what the camera sees in the middle, half as large, and more around it.
        viewport.setDisplayWindow(GfRange2f(GfVec2f(50.0f), GfVec2f(150.0f)));
        const Result result = viewport.render();
        check(isNear(across(result, 80, 90, 100), 1.0f) && isNear(across(result, 95, 105, 100), 1.0f),
              "is what the camera sees: lines are half as wide where all is half as large");
        viewport.set("npr:referenceHeight", VtValue(0.0f));
        check(isNear(across(viewport.render(), 95, 105, 100), 2.0f), "and stay as wide with 0");
    }
}

// How far a picture is from one twice as large: the sum of what their pixels differ by, as a part of all there is
// in the large one, and in `tone` the same for all there is in each. `small` has its picture in the lower left
// corner, half as large.
double difference(const Result& small, const Result& large, double* tone)
{
    double differs = 0.0, all = 0.0, allSmall = 0.0;
    for (int y = 0; y < kSize / 2; ++y)
        for (int x = 0; x < kSize / 2; ++x)
            for (int c = 0; c < 4; ++c)
            {
                double mean = 0.0;
                for (int j = 0; j < 2; ++j)
                    for (int i = 0; i < 2; ++i)
                        mean += 0.25 * double(large.color[at(2 * x + i, 2 * y + j) * 4 + size_t(c)]);
                const double own = double(small.color[at(x, y) * 4 + size_t(c)]);
                differs += std::abs(mean - own);
                all += mean;
                allSmall += own;
            }
    *tone = std::abs(all - allSmall) / std::max(all, 1e-9);
    return differs / std::max(all, 1e-9);
}

// A picture looks the same at any size: here whole, and half as large as a host shows it in a part of its window.
void testSizes()
{
    std::printf("-- the same picture at two sizes\n");
    // What feels the paper differs more from pixel to pixel: a bump is not the mean of the four in its place.
    const std::pair<const char*, double> media[] = {{"ink", 0.01},   {"pencil", 0.3}, {"pastel", 0.3},
                                                    {"crayon", 0.3}, {"oil", 0.08},   {"airbrush", 0.08},
                                                    {"watercolor", 0.08}};
    for (const auto& [medium, most] : media)
    {
        double differs[2], tones[2];
        for (const bool isRelative : {true, false})
        {
            Viewport large(panelStage(), kCamera), small(panelStage(), kCamera);
            for (Viewport* const viewport : {&large, &small})
            {
                viewport->set("npr:medium", VtValue(std::string(medium)));
                viewport->set("npr:width", VtValue(12.0f));
                viewport->set("npr:grain:size", VtValue(8.0f));
                viewport->set("npr:referenceHeight", VtValue(isRelative ? float(kSize) : 0.0f));
            }
            // Rows count from the top here. The paper begins in the corner of the buffer.
            small.setDisplayWindow(GfRange2f(GfVec2f(0.0f, kSize / 2), GfVec2f(kSize / 2, kSize)));
            differs[isRelative ? 0 : 1] = difference(small.render(), large.render(), &tones[isRelative ? 0 : 1]);
        }
        std::printf("   %s: %.3f, and %.3f in pixels; tone %.3f, and %.3f\n", medium, differs[0], differs[1], tones[0],
                    tones[1]);
        check(differs[0] < most && differs[1] > 2.0 * differs[0], std::string(medium) + " is the same");
        check(tones[0] < 0.05 && tones[1] > 0.5, "  and there is as much of it");
    }
}

int main(int argc, char** argv)
{
    const std::string name = argc > 1 ? argv[1] : "";
    if (argc > 2)
        method = argv[2];
    const std::map<std::string, std::function<void()>> cases = {
        {"defaults", testDefaults}, {"types", testTypes},       {"hidden", testHidden},
        {"dashes", testDashes},     {"opacity", testOpacity},   {"widths", testWidths},
        {"prims", testPrims},       {"inheritance", testInheritance},
        {"edits", testEdits},       {"instances", testInstances},
        {"nested", testNested},     {"stage_settings", testStageSettings},
        {"stage_geometry", testStageGeometry},
        {"values", testValues},     {"hand", testHand}, {"pencil", testPencil},
        {"sticks", testSticks},
        {"spray", testSpray},
        {"under", testUnder},
        {"bleed", testBleed},
        {"paint", testPaint},
        {"watercolor", testWatercolor},
        {"swap", testSwap},
        {"reference", testReference},
        {"sizes", testSizes},
        {"order", testOrder},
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
