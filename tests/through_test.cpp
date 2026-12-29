// Lines behind clear surfaces: which parts of a line are seen through what, and how pale that makes them. First
// without Hydra, then in pictures.
#include "lines.h"

#include <pxr/usd/usdGeom/subset.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/shader.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>

namespace {

// -- without Hydra

const Object kThing = object("Thing", box(GfVec3d(-0.5, -0.3, -0.4), GfVec3d(1.3, 0.3, 0.4)),
                             turned(GfVec3d(0.2, 0.3, 1), 25, GfVec3d(0.5, 1.0, 1.0)));

// A box that is half behind a pane.
void testPane()
{
    for (const bool isParallel : {false, true})
    {
        std::printf("-- a pane%s\n", isParallel ? ", parallel" : "");
        usdcc_npr::Frame frame = front(isParallel);
        const Object pane = object("Pane", sheet(-1, 1, 0.2, 1.8, -1));
        const Box image = imageOf(frame, -1, 1, 0.2, 1.8, -1);
        const std::vector<usdcc_npr::Segment> alone = linesOf({kThing}, frame);
        const std::vector<usdcc_npr::Segment> opaque = linesOf({kThing, pane}, frame);
        const std::vector<usdcc_npr::Segment> half = linesOf({kThing, clear(pane, 0.5f)}, frame);
        const double tolerance = method == "clip" ? 0.02 : 0.1;

        checkLevels("it hides what is behind it", of(opaque, 0), within(image, kAny, 0));
        check(distanceTo(of(opaque, 0), (image.low + image.high) * 0.5) > 50.0, "and nothing is left there");
        checkLevels("a clear one shows it, half as strong", of(half, 0), within(image, 4, 0));
        checkSame("all of it is there", of(half, 0), alone, tolerance);
        checkSame("the pane has its own lines", of(half, 1), of(opaque, 1), 1e-9);
        checkLevels("which nothing is before", of(half, 1), [](const GfVec2d&) { return 0; });

        const std::vector<usdcc_npr::Segment> quarter = linesOf({kThing, clear(pane, 0.25f)}, frame);
        checkLevels("a darker one, a quarter", of(quarter, 0), within(image, 2, 0));
        const std::vector<usdcc_npr::Segment> open = linesOf({kThing, clear(pane, 1.0f)}, frame);
        checkLevels("one that holds back nothing still counts", of(open, 0), within(image, 8, 0));
        const std::vector<usdcc_npr::Segment> dark = linesOf({kThing, clear(pane, 0.05f)}, frame);
        checkSame("too little to see is hidden", dark, opaque, 1e-9);

        usdcc_npr::Frame hidden = frame;
        hidden.settings.styles.hidden.show = true;
        checkLevels("and hidden lines are drawn as such", of(linesOf({kThing, clear(pane, 0.05f)}, hidden), 0),
                    within(image, kHidden, kAny));

        usdcc_npr::Frame off = frame;
        off.settings.styles.through.show = false;
        const std::vector<usdcc_npr::Segment> unasked = linesOf({kThing, clear(pane, 0.5f)}, off);
        bool isSame = unasked.size() == opaque.size();
        for (size_t i = 0; i < unasked.size() && isSame; ++i)
            isSame = unasked[i].p[0] == opaque[i].p[0] && unasked[i].p[1] == opaque[i].p[1] &&
                     unasked[i].style == opaque[i].style;
        check(isSame, "without the setting it hides as before");

        // Something that is not clear, before the pane or behind it.
        const Object post = object("Post", box(GfVec3d(-0.1, -2.2, 0), GfVec3d(0.1, -2, 2)));
        const Object wall = object("Wall", box(GfVec3d(-0.1, -0.5, 0), GfVec3d(0.1, -0.3, 2)));
        const Box column = imageOf(frame, -0.1, 0.1, 0, 2, -2.2);
        for (const bool isBefore : {true, false})
        {
            const std::vector<usdcc_npr::Segment> lines =
                linesOf({kThing, clear(pane, 0.5f), isBefore ? post : wall}, frame);
            check(distanceTo(of(lines, 0), (column.low + column.high) * 0.5) > 5.0,
                  "what is not clear hides, " + std::string(isBefore ? "before" : "behind") + " the pane");
        }
    }
}

// Two panes, one before the other, that cover each other in part.
void testLevels()
{
    for (const bool isParallel : {false, true})
    {
        std::printf("-- two panes%s\n", isParallel ? ", parallel" : "");
        const usdcc_npr::Frame frame = front(isParallel);
        const Object bar = object("Bar", box(GfVec3d(-2.4, 1.0, 0.8), GfVec3d(2.4, 1.6, 1.2)),
                                  GfMatrix4d().SetRotate(GfRotation(GfVec3d(1, 0, 0), 20)));
        const Object farPane = clear(object("Far", sheet(-1.5, 0.5, 0.3, 1.9, -1)), 0.5f);
        const Object nearPane = clear(object("Near", sheet(-0.5, 1.5, 0.1, 1.7, -2)), 0.75f);
        const Box farImage = imageOf(frame, -1.5, 0.5, 0.3, 1.9, -1), nearImage = imageOf(frame, -0.5, 1.5, 0.1, 1.7, -2);
        const std::vector<usdcc_npr::Segment> lines = linesOf({bar, farPane, nearPane}, frame);
        const auto expected = [&](const GfVec2d& p) {
            const double inFar = farImage.depthOf(p), inNear = nearImage.depthOf(p);
            if (std::abs(inFar) < kBorder || std::abs(inNear) < kBorder)
                return kAny;
            // 0.5, 0.75, and both: 0.375.
            return inFar > 0.0 ? (inNear > 0.0 ? 3 : 4) : inNear > 0.0 ? 6 : 0;
        };
        checkLevels("behind one, the other, both or none", of(lines, 0), expected, 1000);
        checkSame("all of it is there", of(lines, 0), linesOf({bar}, frame), method == "clip" ? 0.02 : 0.1);
        checkLevels("a pane behind a pane", of(lines, 1), within(nearImage, 6, 0));
        checkLevels("and the one before it", of(lines, 2), [](const GfVec2d&) { return 0; });
    }
}

// A pane of many triangles, and lines right behind where they touch.
void testSeams()
{
    for (const bool isParallel : {false, true})
    {
        std::printf("-- seams%s\n", isParallel ? ", parallel" : "");
        const usdcc_npr::Frame frame = front(isParallel);
        const Object pane = clear(object("Pane", sheet(-1, 1, 0, 2, -1, 4)), 0.5f);
        const Box image = imageOf(frame, -1, 1, 0, 2, -1);
        // Its sides are behind the seams at x = 0 and z = 1 as a parallel camera sees them, and its diagonal is
        // behind theirs.
        usdcc_npr::MeshInput corner;
        addQuad(&corner, GfVec3d(0, 0.5, 1), GfVec3d(0.5, 0.5, 1), GfVec3d(0.5, 0.5, 1.5), GfVec3d(0, 0.5, 1.5));
        corner.forcedPairs = {0, 2};
        const std::vector<usdcc_npr::Segment> straight = linesOf({object("Corner", corner), pane}, frame);
        checkLevels("along them it is one pane", of(straight, 0), within(image, 4, 0));
        check(of(straight, 0).size() == 5, "and each line is in one piece: " + std::to_string(of(straight, 0).size()));

        const Object small = object("Small", box(GfVec3d(-0.5, -0.2, -0.3), GfVec3d(0.5, 0.2, 0.3)),
                                    turned(GfVec3d(0.2, 0.3, 1), 25, GfVec3d(0.1, 1.0, 1.0)));
        const std::vector<usdcc_npr::Segment> across = linesOf({small, pane}, frame);
        checkLevels("across them too", of(across, 0), within(image, 4, 0));
        check(of(across, 0).size() == 9, "nine lines of a box: " + std::to_string(of(across, 0).size()));
    }
}

// A box of glass, with something in it and something behind it.
void testSolid()
{
    std::printf("-- a box of glass\n");
    const usdcc_npr::Frame frame = frameFrom(GfVec3d(3, -6, 3.5), GfVec3d(0, 0, 1), false);
    const Object glass = clear(object("Glass", box(GfVec3d(-1, -1, 0.2), GfVec3d(1, 0, 1.8))), 0.5f);
    const std::vector<usdcc_npr::Segment> alone = linesOf({glass}, frame);
    check(alone.size() == 12 && levelsOf(alone) == "9 at 0, 3 at 4",
          "its far edges are seen through one side: " + levelsOf(alone));

    const Object inside = object("Inside", box(GfVec3d(-0.4, -0.7, 0.6), GfVec3d(0.4, -0.3, 1.2)));
    const std::vector<usdcc_npr::Segment> filled = linesOf({glass, inside}, frame);
    check(levelsOf(of(filled, 1)) == "9 at 4", "what is in it too: " + levelsOf(of(filled, 1)));

    const Object behind = object("Behind", box(GfVec3d(-0.9, 1.0, 0.4), GfVec3d(-0.3, 1.4, 0.8)));
    const std::vector<usdcc_npr::Segment> both = linesOf({glass, behind}, frame);
    check(levelsOf(of(both, 1)) == "9 at 2", "what is behind it, through two: " + levelsOf(of(both, 1)));
}

// A ball of glass. Its triangles lie before its own outline here and there, and must not make it pale.
void testBall()
{
    for (const bool isParallel : {false, true})
    {
        std::printf("-- a ball of glass%s\n", isParallel ? ", parallel" : "");
        usdcc_npr::Frame frame = front(isParallel);
        frame.settings.curveTolerance = 0.02f;
        const double radius = 0.8;
        const Object glass = clear(ball("Ball", radius, GfVec3d(0, 0, 1)), 0.5f);
        const Object bar = object("Bar", box(GfVec3d(-2.0, 2.0, 0.7), GfVec3d(2.0, 2.6, 1.3)),
                                  GfMatrix4d().SetRotate(GfRotation(GfVec3d(1, 0, 0), 12)));
        const std::vector<usdcc_npr::Segment> lines = linesOf({glass, bar}, frame);
        const std::vector<usdcc_npr::Segment> outline = of(lines, 0);
        check(!outline.empty() && levelsOf(outline) == std::to_string(outline.size()) + " at 0",
              "nothing is before its outline: " + levelsOf(outline));
        // The outline is a circle around the middle of the picture.
        const GfVec2d middle(0.5 * kPixels);
        double size = 0.0;
        walk(outline,
             [&](const GfVec2d& p, const usdcc_npr::Segment&) { size = std::max(size, (p - middle).GetLength()); });
        const double expected =
            isParallel ? radius / 6.0 * kPixels
                       : std::tan(std::asin(radius / 6.0)) / std::tan(GfDegreesToRadians(20.0)) * 0.5 * kPixels;
        check(std::abs(size - expected) < 0.5, "which is whole: " + text(size) + " pixels for " + text(expected));
        checkLevels("what is behind it is seen through two sides", of(lines, 1), [&](const GfVec2d& p) {
            const double depth = size - (p - middle).GetLength();
            return std::abs(depth) < 1.5 ? kAny : depth > 0.0 ? 2 : 0;
        });
        checkSame("and all of it is there", of(lines, 1), linesOf({bar}, frame), method == "clip" ? 0.02 : 0.1);
    }
}

usdcc_npr::StyleEdits shown(bool show)
{
    usdcc_npr::StyleEdits edits;
    edits.show = show;
    return edits;
}

// What an object asks for by itself.
void testBindings()
{
    std::printf("-- styles of objects\n");
    usdcc_npr::Frame frame = front(false);
    const Object pane = clear(object("Pane", sheet(-1, 1, 0.2, 1.8, -1)), 0.5f);
    const Box image = imageOf(frame, -1, 1, 0.2, 1.8, -1);
    const Styles looks = {{"/None", shown(false)}, {"/Some", shown(true)}};
    Object none = kThing, some = kThing;
    none.binding.through = SdfPath("/None");
    some.binding.through = SdfPath("/Some");

    const std::vector<usdcc_npr::Segment> without = linesOf({none, pane}, frame, looks);
    checkLevels("one that wants none there is hidden", of(without, 0), within(image, kAny, 0));
    check(distanceTo(of(without, 0), (image.low + image.high) * 0.5) > 50.0, "and nothing is left of it");
    frame.settings.styles.hidden.show = true;
    checkLevels("or drawn as hidden", of(linesOf({none, pane}, frame, looks), 0), within(image, kHidden, kAny));

    frame.settings.styles.hidden.show = false;
    frame.settings.styles.through.show = false;
    checkLevels("one that asks for it is seen without the setting", of(linesOf({some, pane}, frame, looks), 0),
                within(image, 4, 0));
    const Object other = object("Other", box(GfVec3d(-0.4, 1.2, 0.8), GfVec3d(0.4, 1.6, 1.2)));
    const std::vector<usdcc_npr::Segment> two = linesOf({some, pane, other}, frame, looks);
    check(of(two, 2).empty() && !linesOf({other}, frame).empty(),
          "and another one behind the pane is not: " + levelsOf(of(two, 2)));
}

// A mirror shows what is behind something clear as if that were not there.
void testMirror()
{
    std::printf("-- in a mirror\n");
    usdcc_npr::Frame frame = frameFrom(GfVec3d(0.5, -6, 3), GfVec3d(0, 0, 0.5), false);
    frame.settings.styles.reflection.show = true;
    usdcc_npr::MeshInput ground;
    addQuad(&ground, GfVec3d(-3, -3, 0), GfVec3d(3, -3, 0), GfVec3d(3, 3, 0), GfVec3d(-3, 3, 0));
    Object floor = object("Floor", ground);
    floor.isMirror = true;
    const Object pane = clear(object("Pane", sheet(-1, 1, 0.01, 1.8, -1)), 0.5f);
    const auto reflected = [&](const std::vector<usdcc_npr::Segment>& lines) {
        std::vector<usdcc_npr::Segment> result;
        for (const usdcc_npr::Segment& segment : of(lines, 1))
            if (usdcc_npr::StyleTable::isReflection(segment.style))
                result.push_back(segment);
        return result;
    };
    const std::vector<usdcc_npr::Segment> with = reflected(linesOf({floor, kThing, pane}, frame));
    const std::vector<usdcc_npr::Segment> without = reflected(linesOf({floor, kThing}, frame));
    checkSame("its lines are all there", with, without, method == "clip" ? 0.02 : 0.1);
}

// How the styles come out.
void testTable()
{
    std::printf("-- styles\n");
    usdcc_npr::StyleSettings settings;
    settings.line.opacity = 0.8f;
    settings.through.show = true;
    settings.through.width = 3.0f;
    const auto none = [](const SdfPath&) { return nullptr; };
    const int outline = usdcc_npr::StyleTable::index(usdcc_npr::kLineOutline, false);
    {
        usdcc_npr::StyleTable table(settings, none);
        table.add({});
        bool isRight = true, isInOrder = true;
        for (int level = 1; level <= usdcc_npr::kThroughLevels; ++level)
        {
            const int style = usdcc_npr::StyleTable::throughOf(outline, level);
            const usdcc_npr::LineStyle& look = table.styles()[size_t(style)];
            isRight = isRight && std::abs(look.opacity - 0.8f * float(level) / usdcc_npr::kThroughLevels) < 1e-6f &&
                      look.width == 3.0f && usdcc_npr::StyleTable::isThrough(style) &&
                      usdcc_npr::StyleTable::levelOf(style) == level &&
                      usdcc_npr::StyleTable::typeOf(style) == usdcc_npr::kLineOutline && table.draws(style);
            const int below = level == 1 ? usdcc_npr::StyleTable::reflectionOf(outline)
                                         : usdcc_npr::StyleTable::throughOf(outline, level - 1);
            isInOrder = isInOrder && usdcc_npr::StyleTable::drawOrder(below) < usdcc_npr::StyleTable::drawOrder(style);
        }
        check(isRight, "each level has its part of the opacity, and what the settings say");
        const int top = usdcc_npr::StyleTable::throughOf(outline, usdcc_npr::kThroughLevels);
        check(isInOrder &&
                  usdcc_npr::StyleTable::drawOrder(top) <
                      usdcc_npr::StyleTable::drawOrder(usdcc_npr::StyleTable::underOf(outline)) &&
                  usdcc_npr::StyleTable::drawOrder(usdcc_npr::StyleTable::index(usdcc_npr::kLineOutline, true)) <
                      usdcc_npr::StyleTable::drawOrder(usdcc_npr::StyleTable::reflectionOf(outline)),
              "the palest is drawn first, after hidden lines and before all visible ones");
        check(table.drawsThrough() && table.drawsThrough(outline) && !usdcc_npr::StyleTable::isThrough(outline) &&
                  usdcc_npr::StyleTable::levelOf(outline) == 0,
              "and a visible one is none of them");
    }
    settings.throughFade = 0.0f;
    {
        usdcc_npr::StyleTable table(settings, none);
        table.add({});
        check(table.styles()[size_t(usdcc_npr::StyleTable::throughOf(outline, 1))].opacity == 0.8f,
              "without fading all are as strong as the line");
    }
    settings.through.show = false;
    {
        usdcc_npr::StyleTable table(settings, none);
        table.add({});
        check(!table.drawsThrough() && !table.drawsThrough(outline), "and without the setting there are none");
    }
}

// -- in pictures

// Looks down -z at a card, the left half of which is under a pane. A unit is 20 pixels.
struct Stage
{
    UsdStageRefPtr stage = newStage();
    UsdGeomMesh pane, card;

    Stage()
    {
        pane = addPanel(stage, "/Pane", 2.0f, 1.0f);
        card = addPanel(stage, "/World/Card", 1.0f, -2.0f);
        UsdGeomXformCommonAPI(card).SetTranslate(GfVec3d(2, 0, 0));
    }

    static void setTransmission(const UsdPrim& prim, float transmission)
    {
        UsdGeomPrimvarsAPI(prim)
            .CreatePrimvar(TfToken("npr:transmission"), SdfValueTypeNames->Float, UsdGeomTokens->constant)
            .Set(transmission);
    }

    void bind(const UsdPrim& prim, const char* style, const char* relationship = "npr:through:style")
    {
        prim.CreateRelationship(TfToken(relationship), false).SetTargets({SdfPath(style)});
    }

    UsdPrim style(const char* path) { return stage->DefinePrim(SdfPath(path), TfToken("LineStyle")); }
};

const char* const kShow = "npr:through:show";

// The strongest pixel of the card's upper border, under the pane or beside it.
double strengthOf(const Result& result, bool isUnder)
{
    double most = 0.0;
    for (int x = isUnder ? 125 : 145; x < (isUnder ? 136 : 156); ++x)
        for (int y = 118; y < 122; ++y)
            most = std::max(most, double(result.color[4 * at(x, y) + 3]));
    return most;
}

void testPicture()
{
    Stage scene;
    Viewport viewport(scene.stage, SdfPath("/Camera"));
    // So wide that some pixels are all line.
    viewport.set("npr:width", VtValue(3.0f));
    viewport.set(kShow, VtValue(true));
    const Result opaque = viewport.render();
    check(strengthOf(opaque, true) == 0.0 && strengthOf(opaque, false) > 0.99, "a pane hides what is under it");
    Stage::setTransmission(scene.pane.GetPrim(), 0.5f);
    const Result half = viewport.render();
    check(std::abs(strengthOf(half, true) - 0.5) < 0.01 && strengthOf(half, false) > 0.99,
          "a clear one shows it, half as strong: " + text(strengthOf(half, true)));
    check(half.primId[at(130, 120)] >= 0 && half.primId[at(130, 120)] == half.primId[at(150, 120)] &&
              half.depth[at(130, 120)] == half.depth[at(150, 120)],
          "with its own id and depth");
    int instance = 0;
    check(!engineParameters().gpuEnabled || viewport.pick(130, 120, &instance) == SdfPath("/World/Card"),
          "a click there picks it");

    std::printf("-- settings\n");
    viewport.set(kShow, VtValue(false));
    check(viewport.render().color == opaque.color, "without the setting it hides as before");
    viewport.set(kShow, VtValue(true));
    viewport.set("npr:through:fade", VtValue(0.0f));
    check(strengthOf(viewport.render(), true) > 0.99, "no fading");
    viewport.set("npr:through:fade", VtValue(0.5f));
    check(std::abs(strengthOf(viewport.render(), true) - 0.75) < 0.01, "half of it");
    viewport.set("npr:through:fade", VtValue(1.0f));
    viewport.set("npr:through:opacity", VtValue(0.5f));
    check(std::abs(strengthOf(viewport.render(), true) - 0.25) < 0.01, "an opacity of its own");
    viewport.set("npr:through:opacity", VtValue());
    viewport.set("npr:through:color", VtValue(GfVec3f(1, 0, 0)));
    const Result red = viewport.render();
    check(std::abs(double(red.color[4 * at(130, 120)]) - 0.5) < 0.01 && red.color[4 * at(150, 120)] < 0.01f,
          "a color of its own");

    std::printf("-- a file\n");
    const std::filesystem::path file =
        std::filesystem::temp_directory_path() / ("usdcc_npr_through_" + method + ".svg");
    check(viewport.invoke("writeSvg", {{"file", VtValue(file.string())}}), "is written");
    std::ifstream stream(file);
    std::stringstream content;
    content << stream.rdbuf();
    stream.close();
    std::filesystem::remove(file);
    check(content.str().find("\"through-border\"") != std::string::npos &&
              content.str().find("opacity=\"0.5\"") != std::string::npos,
          "has the lines in a group of their own");
}

void testStyles()
{
    Stage scene;
    Stage::setTransmission(scene.pane.GetPrim(), 0.5f);
    Viewport viewport(scene.stage, SdfPath("/Camera"));
    viewport.set("npr:width", VtValue(3.0f));
    const UsdPrim thin = scene.style("/Thin"), none = scene.style("/None");
    thin.CreateAttribute(TfToken("npr:color"), SdfValueTypeNames->Color3f).Set(GfVec3f(0, 0, 1));
    none.CreateAttribute(TfToken("npr:show"), SdfValueTypeNames->Bool).Set(false);
    check(strengthOf(viewport.render(), true) == 0.0, "nothing by itself");
    scene.bind(scene.card.GetPrim(), "/Thin");
    const Result one = viewport.render();
    check(std::abs(strengthOf(one, true) - 0.5) < 0.01 && std::abs(double(one.color[4 * at(130, 120) + 2]) - 0.5) < 0.01,
          "an object asks for it, in its color");
    scene.bind(scene.card.GetPrim(), "/None");
    viewport.set(kShow, VtValue(true));
    check(strengthOf(viewport.render(), true) == 0.0, "or wants none");
    scene.card.GetPrim().RemoveProperty(TfToken("npr:through:style"));
    check(std::abs(strengthOf(viewport.render(), true) - 0.5) < 0.01, "or what the setting says");
    scene.bind(scene.stage->GetPrimAtPath(SdfPath("/World")), "/None");
    check(strengthOf(viewport.render(), true) == 0.0, "and so do the prims below one");
}

struct Look
{
    const char* what;
    const char* shader;
    std::map<std::string, VtValue> inputs;
    double through;  // how strong the line under it is
    const char* connected = nullptr;
};

UsdShadeMaterial addMaterial(const UsdStageRefPtr& stage, const std::string& path, const Look& look)
{
    UsdShadeMaterial material = UsdShadeMaterial::Define(stage, SdfPath(path));
    UsdShadeShader shader = UsdShadeShader::Define(stage, SdfPath(path + "/Surface"));
    shader.CreateIdAttr().Set(TfToken(look.shader));
    for (const auto& [name, value] : look.inputs)
        shader.CreateInput(TfToken(name), value.IsHolding<GfVec3f>() ? SdfValueTypeNames->Color3f : SdfValueTypeNames->Float)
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
    const VtValue zero(0.0f), half(0.5f), one(1.0f), grey(GfVec3f(0.5f));
    const std::vector<Look> looks = {
        {"a default one", kPreview, {}, 0.0},
        {"half there", kPreview, {{"opacity", half}}, 0.5},
        {"a quarter there", kPreview, {{"opacity", VtValue(0.25f)}}, 0.75},
        {"not there", kPreview, {{"opacity", zero}}, 1.0},
        {"cut out", kPreview, {{"opacity", VtValue(0.3f)}, {"opacityThreshold", half}}, 1.0},
        {"not cut out", kPreview, {{"opacity", VtValue(0.8f)}, {"opacityThreshold", half}}, 0.0},
        {"a textured opacity", kPreview, {}, 0.0, "opacity"},
        {"a default one", kStandard, {}, 0.0},
        {"glass", kStandard, {{"transmission", one}}, 1.0},
        {"half glass", kStandard, {{"transmission", half}}, 0.5},
        {"grey glass", kStandard, {{"transmission", one}, {"transmission_color", grey}}, 0.5},
        {"glass that is metal", kStandard, {{"transmission", one}, {"metalness", one}}, 0.0},
        {"half there", kStandard, {{"opacity", grey}}, 0.5},
        {"half there, and half glass", kStandard, {{"opacity", grey}, {"transmission", half}}, 0.75},
        {"textured glass", kStandard, {}, 0.0, "transmission"},
        {"a textured color does not matter without", kStandard, {}, 0.0, "transmission_color"},
        {"a default one", kOpen, {}, 0.0},
        {"glass", kOpen, {{"transmission_weight", one}}, 1.0},
        {"grey glass", kOpen, {{"transmission_weight", one}, {"transmission_color", grey}}, 0.5},
        {"half there", kOpen, {{"geometry_opacity", half}}, 0.5},
        {"glass that is metal", kOpen, {{"transmission_weight", one}, {"base_metalness", one}}, 0.0},
        {"an unknown one", "ND_something_surfaceshader", {{"transmission", one}}, 0.0},
    };
    Stage scene;
    Viewport viewport(scene.stage, SdfPath("/Camera"));
    viewport.set("npr:width", VtValue(3.0f));
    viewport.set(kShow, VtValue(true));
    const auto binding = UsdShadeMaterialBindingAPI::Apply(scene.pane.GetPrim());
    check(strengthOf(viewport.render(), true) == 0.0, "no material hides");
    for (size_t i = 0; i < looks.size(); ++i)
    {
        binding.Bind(addMaterial(scene.stage, "/Looks/M" + std::to_string(i), looks[i]));
        const double strength = strengthOf(viewport.render(), true);
        check(std::abs(strength - looks[i].through) < 0.01,
              std::string(looks[i].shader) + ", " + looks[i].what + ": " + text(strength));
    }

    std::printf("-- changes\n");
    UsdShadeMaterial material = addMaterial(scene.stage, "/Looks/Changing", {"", kStandard, {}, 0.0});
    binding.Bind(material);
    check(strengthOf(viewport.render(), true) == 0.0, "at first it hides");
    UsdShadeShader shader(scene.stage->GetPrimAtPath(SdfPath("/Looks/Changing/Surface")));
    // By way of the material's own inputs, as many tools have them.
    UsdShadeInput amount = material.CreateInput(TfToken("glass"), SdfValueTypeNames->Float);
    amount.Set(1.0f);
    shader.CreateInput(TfToken("transmission"), SdfValueTypeNames->Float).ConnectToSource(amount);
    check(strengthOf(viewport.render(), true) > 0.99, "then it is glass");
    amount.Set(0.5f);
    check(std::abs(strengthOf(viewport.render(), true) - 0.5) < 0.01, "and half of that");
    Stage::setTransmission(scene.pane.GetPrim(), 0.0f);
    check(strengthOf(viewport.render(), true) == 0.0, "a mesh can hide whatever its material is");
    Stage::setTransmission(scene.pane.GetPrim(), 0.25f);
    check(std::abs(strengthOf(viewport.render(), true) - 0.25) < 0.01, "or be clear");
    scene.pane.GetPrim().RemoveProperty(TfToken("primvars:npr:transmission"));
    check(std::abs(strengthOf(viewport.render(), true) - 0.5) < 0.01, "or be what its material says");

    std::printf("-- a part of a mesh\n");
    // The pane has two faces, which meet at x = 0: the card is under the right one.
    binding.UnbindAllBindings();
    UsdGeomSubset subset = UsdGeomSubset::CreateGeomSubset(scene.pane, TfToken("Right"), UsdGeomTokens->face,
                                                           VtIntArray{1}, UsdShadeTokens->materialBind);
    UsdShadeMaterialBindingAPI::Apply(subset.GetPrim()).Bind(material);
    check(std::abs(strengthOf(viewport.render(), true) - 0.5) < 0.01, "only that one is clear");
    binding.Bind(material);
    const UsdShadeMaterial dull(scene.stage->GetPrimAtPath(SdfPath("/Looks/M0")));
    UsdShadeMaterialBindingAPI(subset.GetPrim()).Bind(dull);
    check(strengthOf(viewport.render(), true) == 0.0, "or all the others");
}

// A material is read when a frame draws what it is for, and not before: a host puts together all of its network
// for that, which takes long in a scene with many.
void testUnread()
{
    const Look glass{"glass", kStandard, {{"transmission", VtValue(1.0f)}}, 1.0};
    const auto readOf = [](Viewport& viewport) { return viewport.stat("materialsRead"); };
    {
        Stage scene;
        Viewport viewport(scene.stage, SdfPath("/Camera"));
        viewport.set("npr:width", VtValue(3.0f));
        const auto binding = UsdShadeMaterialBindingAPI::Apply(scene.pane.GetPrim());
        binding.Bind(addMaterial(scene.stage, "/Looks/Glass", glass));
        for (int i = 0; i < 20; ++i)
            addMaterial(scene.stage, "/Looks/Other" + std::to_string(i), glass);
        check(strengthOf(viewport.render(), true) == 0.0, "without the setting the pane hides");
        check(readOf(viewport) == 0, "and no material is read: " + std::to_string(readOf(viewport)));
        viewport.set(kShow, VtValue(true));
        check(strengthOf(viewport.render(), true) > 0.99, "with it the pane is glass");
        check(readOf(viewport) == 21, "and each is read once: " + std::to_string(readOf(viewport)));
        binding.Bind(addMaterial(scene.stage, "/Looks/Half", {"", kStandard, {{"transmission", VtValue(0.5f)}}, 0.5}));
        check(std::abs(strengthOf(viewport.render(), true) - 0.5) < 0.01, "a new one is read");
        check(readOf(viewport) == 22, "and only that one: " + std::to_string(readOf(viewport)));

        std::printf("-- off and on again\n");
        viewport.set(kShow, VtValue(false));
        check(strengthOf(viewport.render(), true) == 0.0, "without the setting it hides again");
        UsdShadeShader(scene.stage->GetPrimAtPath(SdfPath("/Looks/Half/Surface")))
            .GetInput(TfToken("transmission"))
            .Set(0.25f);
        check(strengthOf(viewport.render(), true) == 0.0, "whatever the material is now");
        check(readOf(viewport) == 22, "and what changes is not read: " + std::to_string(readOf(viewport)));
        viewport.set(kShow, VtValue(true));
        check(std::abs(strengthOf(viewport.render(), true) - 0.25) < 0.01, "but is before the next frame that asks");
        check(readOf(viewport) == 23, "and only that one: " + std::to_string(readOf(viewport)));
    }

    std::printf("-- a style asks\n");
    Stage scene;
    Viewport viewport(scene.stage, SdfPath("/Camera"));
    viewport.set("npr:width", VtValue(3.0f));
    UsdShadeMaterialBindingAPI::Apply(scene.pane.GetPrim()).Bind(addMaterial(scene.stage, "/Looks/Glass", glass));
    check(strengthOf(viewport.render(), true) == 0.0 && readOf(viewport) == 0, "nothing is read by itself");
    scene.style("/Thin");
    scene.bind(scene.card.GetPrim(), "/Thin");
    check(strengthOf(viewport.render(), true) > 0.99, "an object asks for lines behind glass");
    check(readOf(viewport) == 1, "and the material is read: " + std::to_string(readOf(viewport)));
}

}  // namespace

int main(int argc, char** argv)
{
    const std::string name = argc > 1 ? argv[1] : "";
    if (argc > 2)
        method = argv[2];
    const std::map<std::string, std::function<void()>> cases = {
        {"pane", testPane},     {"levels", testLevels},     {"seams", testSeams},   {"solid", testSolid},
        {"ball", testBall},     {"bindings", testBindings}, {"mirror", testMirror}, {"table", testTable},
        {"picture", testPicture}, {"styles", testStyles},   {"materials", testMaterials},
        {"unread", testUnread},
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
