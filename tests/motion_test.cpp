// What moves: lines behind it along its way, and its outline again where it was. Each case renders through
// Hydra, which has to say where a prim was at the times before the frame.

#include "viewport.h"

#include <pxr/base/gf/quatf.h>
#include <pxr/base/gf/rotation.h>
#include <pxr/base/gf/vec3h.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdRender/settings.h>
#include <pxr/usd/usdSkel/animation.h>
#include <pxr/usd/usdSkel/bindingAPI.h>
#include <pxr/usd/usdSkel/root.h>
#include <pxr/usd/usdSkel/skeleton.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace {

// Pixels a unit, and the pixel the origin is in the corner of.
constexpr double kUnit = 20.0, kMiddle = 100.0;

// A box around its own origin, `half` to each side.
UsdGeomMesh addBox(const UsdStageRefPtr& stage, const char* path, float half)
{
    UsdGeomMesh mesh = UsdGeomMesh::Define(stage, SdfPath(path));
    const float h = half;
    mesh.CreatePointsAttr().Set(VtVec3fArray{GfVec3f(-h, -h, -h), GfVec3f(h, -h, -h), GfVec3f(h, h, -h),
                                             GfVec3f(-h, h, -h), GfVec3f(-h, -h, h), GfVec3f(h, -h, h),
                                             GfVec3f(h, h, h), GfVec3f(-h, h, h)});
    mesh.CreateFaceVertexCountsAttr().Set(VtIntArray{4, 4, 4, 4, 4, 4});
    mesh.CreateFaceVertexIndicesAttr().Set(
        VtIntArray{0, 3, 2, 1, 4, 5, 6, 7, 0, 1, 5, 4, 1, 2, 6, 5, 2, 3, 7, 6, 3, 0, 4, 7});
    mesh.CreateSubdivisionSchemeAttr().Set(UsdGeomTokens->none);
    return mesh;
}

// A flat sheet that faces the camera.
UsdGeomMesh addSheet(const UsdStageRefPtr& stage, const char* path, float x0, float y0, float x1, float y1, float z)
{
    UsdGeomMesh mesh = UsdGeomMesh::Define(stage, SdfPath(path));
    mesh.CreatePointsAttr().Set(
        VtVec3fArray{GfVec3f(x0, y0, z), GfVec3f(x1, y0, z), GfVec3f(x1, y1, z), GfVec3f(x0, y1, z)});
    mesh.CreateFaceVertexCountsAttr().Set(VtIntArray{4});
    mesh.CreateFaceVertexIndicesAttr().Set(VtIntArray{0, 1, 2, 3});
    mesh.CreateSubdivisionSchemeAttr().Set(UsdGeomTokens->none);
    return mesh;
}

// From x = -3 at frame 1 to x = 3 at frame 11 and no further, at a height: 12 pixels a frame.
void slide(const UsdGeomXformable& prim, double y = 0.0)
{
    const UsdGeomXformOp translate = prim.AddTranslateOp();
    translate.Set(GfVec3d(-3, y, 0), UsdTimeCode(1));
    translate.Set(GfVec3d(3, y, 0), UsdTimeCode(11));
}

void setMotion(const UsdPrim& prim, const char* motion)
{
    prim.CreateAttribute(TfToken("line:motion"), SdfValueTypeNames->Token, false, SdfVariabilityVarying)
        .Set(TfToken(motion));
}

Result render(Viewport& viewport, double frame)
{
    viewport.setFrame(frame);
    return viewport.render();
}

float alpha(const Result& result, int x, int y) { return result.color[at(x, y) * 4 + 3]; }

// How much line there is around a column of a row.
float lineAt(const Result& result, int x, int y)
{
    float sum = 0.0f;
    for (int i = x - 2; i <= x + 1; ++i)
        sum += alpha(result, i, y);
    return sum;
}

// And around a row of a column, for a line that lies.
float lyingAt(const Result& result, int x, int y)
{
    float sum = 0.0f;
    for (int i = y - 2; i <= y + 1; ++i)
        sum += alpha(result, x, i);
    return sum;
}

bool isRed(const Result& result, int x, int y)
{
    const float* const color = &result.color[at(x, y) * 4];
    return color[3] > 0.2f && color[0] > 0.5f * color[3] && color[1] < 0.25f * color[0];
}

// The pixels that are not the same in two pictures, and whether all of them are within a box.
struct Change
{
    int count = 0, outside = 0;
};

Change changeOf(const Result& a, const Result& b, int x0, int y0, int x1, int y1)
{
    Change change;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
        {
            if (std::abs(alpha(a, x, y) - alpha(b, x, y)) < 0.05f)
                continue;
            ++change.count;
            change.outside += x < x0 || x > x1 || y < y0 || y > y1;
        }
    return change;
}

// Red and wide, and all as long as each other: to tell them from the rest, and to count on.
void motionRed(Viewport& viewport)
{
    viewport.set("line:motion:color", VtValue(std::string("1 0 0")));
    viewport.set("line:motion:width", VtValue(3.0f));
    viewport.set("line:motion:lengthDisarray", VtValue(0.0f));
}

// A box that slides to the right leaves lines on its left, and none where it stands still or is too slow.
void testLines()
{
    const UsdStageRefPtr stage = newStage();
    slide(addBox(stage, "/Box", 1.0f));
    Viewport viewport(stage, SdfPath("/Camera"));
    const Result still = render(viewport, 6);
    check(still.motionLines == 0 && still.multiples == 0, "nothing unless it is asked for");

    viewport.set("line:motion", VtValue(TfToken("lines")));
    // Close to each other, so that there are many: one more or less on another machine does not matter then.
    viewport.set("line:motion:spacing", VtValue(3.0f));
    viewport.set("line:motion:groupSpacing", VtValue(1.0f));
    const Result moving = render(viewport, 6);
    check(moving.motionLines > 3, "lines behind what moves: " + std::to_string(moving.motionLines));
    // The box is 80 to 120. A line starts 3 pixels behind it and is 2 frames long at most.
    const Change change = changeOf(still, moving, 52, 79, 78, 121);
    check(change.count > 40 && change.outside == 0,
          "all of them behind it: " + std::to_string(change.count) + ", " + std::to_string(change.outside) + " elsewhere");
    check(lineAt(moving, 80, 100) > 0.5f * lineAt(still, 80, 100), "the outline stays");

    viewport.set("line:motion:replace", VtValue(true));
    const Result replaced = render(viewport, 6);
    check(lineAt(replaced, 80, 100) < 0.1f && lineAt(replaced, 120, 100) > 0.5f * lineAt(still, 120, 100) &&
              replaced.motionLines > 3,
          "or the lines stand for the rear outline");
    viewport.set("line:motion:replace", VtValue(false));

    viewport.set("line:motion:length", VtValue(2.0f));
    const Result shorter = render(viewport, 6);
    const Change less = changeOf(still, shorter, 60, 79, 78, 121);
    check(less.count > 10 && less.count < change.count && less.outside == 0,
          "shorter with a shorter length: " + std::to_string(less.count) + ", " + std::to_string(less.outside) + " elsewhere");
    viewport.set("line:motion:length", VtValue(3.0f));

    viewport.set("line:motion:threshold", VtValue(20.0f));
    check(render(viewport, 6).motionLines == 0, "none of what is slower than the threshold");
    viewport.set("line:motion:threshold", VtValue(4.0f));

    check(render(viewport, 15).motionLines == 0, "none of what has stopped");
    check(render(viewport, 6).motionLines == moving.motionLines, "the same lines for the same frame");

    // Lengths are pixels of a picture as high as the reference: half as high as this one.
    viewport.set("line:referenceHeight", VtValue(float(kSize / 2)));
    // The same threshold as before, in the pixels of this picture.
    viewport.set("line:motion:threshold", VtValue(2.0f));
    const Result apart = render(viewport, 6);
    check(apart.motionLines > 1 && apart.motionLines < moving.motionLines * 3 / 4,
          "lines are further apart in a larger picture: " + std::to_string(apart.motionLines) + " of " +
              std::to_string(moving.motionLines));
    viewport.set("line:motion:threshold", VtValue(10.0f));
    check(render(viewport, 6).motionLines == 0, "and the threshold is higher");
    viewport.set("line:motion:threshold", VtValue(4.0f));
    viewport.set("line:referenceHeight", VtValue(0.0f));

    viewport.set("line:motion:subframes", VtValue(4));
    const Result fine = render(viewport, 6);
    check(fine.motionLines > 3 && changeOf(still, fine, 52, 79, 78, 121).outside == 0, "with times between the frames");
    viewport.set("line:motion:subframes", VtValue(1));

    viewport.set("line:motion", VtValue(TfToken("none")));
    const Result off = render(viewport, 6);
    check(off.motionLines == 0 && changeOf(still, off, 0, 0, -1, -1).count == 0, "and off again");
}

// Lines follow the way of what moves, not the direction it has at the frame.
void testCurved()
{
    const UsdStageRefPtr stage = newStage();
    const UsdGeomMesh box = addBox(stage, "/Box", 0.5f);
    const UsdGeomXformOp translate = box.AddTranslateOp();
    const double turn = 0.35, radius = 3.0;  // a frame, and of the circle
    for (int frame = 1; frame <= 20; ++frame)
        translate.Set(GfVec3d(radius * std::cos(turn * frame), radius * std::sin(turn * frame), 0), UsdTimeCode(frame));
    Viewport viewport(stage, SdfPath("/Camera"));
    viewport.set("line:motion", VtValue(TfToken("lines")));
    viewport.set("line:motion:length", VtValue(4.0f));
    motionRed(viewport);
    const Result result = render(viewport, 12);
    int count = 0, off = 0, behind = 0, ahead = 0;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
        {
            if (!isRed(result, x, y))
                continue;
            ++count;
            const double dx = x + 0.5 - kMiddle, dy = y + 0.5 - kMiddle;
            // A straight line of this length would end 97 pixels from the middle.
            off += std::hypot(dx, dy) > 80.0 || std::hypot(dx, dy) < 44.0;
            const double angle = std::remainder(turn * 12 - std::atan2(dy, dx), 2.0 * M_PI);
            behind += angle > 0.7;
            ahead += angle < 0.0;
        }
    check(count > 40 && off == 0, "lines stay on the circle: " + std::to_string(count) + ", " + std::to_string(off) + " off");
    check(behind > 5 && ahead == 0, "and reach around it: " + std::to_string(behind));
}

// A stage says where motion is drawn: its settings, at each frame, and its prims.
void testStage()
{
    const UsdStageRefPtr stage = newStage();
    const UsdGeomXform group = UsdGeomXform::Define(stage, SdfPath("/Group"));
    slide(addBox(stage, "/Group/Upper", 0.5f), 2.0);
    slide(addBox(stage, "/Lower", 0.5f), -2.0);
    const UsdPrim settings = UsdRenderSettings::Define(stage, SdfPath("/Render")).GetPrim();
    const UsdAttribute motion =
        settings.CreateAttribute(TfToken("line:motion"), SdfValueTypeNames->Token, false, SdfVariabilityVarying);
    motion.Set(TfToken("lines"), UsdTimeCode(1));
    motion.Set(TfToken("none"), UsdTimeCode(8));
    settings.CreateAttribute(TfToken("line:motion:color"), SdfValueTypeNames->Color3f).Set(GfVec3f(1, 0, 0));
    // Wide, close to each other and all as long as each other: the boxes are small, and a line or two of them
    // would be a few pixels that another machine rounds away.
    settings.CreateAttribute(TfToken("line:motion:width"), SdfValueTypeNames->Float).Set(3.0f);
    settings.CreateAttribute(TfToken("line:motion:spacing"), SdfValueTypeNames->Float).Set(3.0f);
    settings.CreateAttribute(TfToken("line:motion:groupSpacing"), SdfValueTypeNames->Float).Set(1.0f);
    settings.CreateAttribute(TfToken("line:motion:lengthDisarray"), SdfValueTypeNames->Float).Set(0.0f);
    settings.CreateAttribute(TfToken("line:motion:widthDisarray"), SdfValueTypeNames->Float).Set(0.0f);

    const auto count = [](const Result& result, int y0, int y1) {
        int red = 0;
        for (int y = y0; y <= y1; ++y)
            for (int x = 0; x < kSize; ++x)
                red += isRed(result, x, y);
        return red;
    };
    {
        Viewport viewport(stage, SdfPath("/Camera"));
        viewport.activate("/Render");
        const Result on = render(viewport, 6);
        check(count(on, 125, 155) > 60 && count(on, 45, 75) > 60,
              "the settings of the stage turn it on: " + std::to_string(count(on, 125, 155)) + " and " +
                  std::to_string(count(on, 45, 75)) + " pixels, " + std::to_string(on.motionLines) + " lines");
        const Result off = render(viewport, 9);
        check(off.motionLines == 0 && count(off, 0, kSize - 1) == 0, "and off at another frame");
        check(render(viewport, 6).motionLines == on.motionLines, "and on again");
    }
    motion.Clear();
    motion.Set(TfToken("none"));
    setMotion(group.GetPrim(), "lines");
    {
        Viewport viewport(stage, SdfPath("/Camera"));
        viewport.activate("/Render");
        const Result result = render(viewport, 6);
        check(count(result, 125, 155) > 60 && count(result, 45, 75) == 0,
              "a prim asks for the prims below it: " + std::to_string(count(result, 125, 155)) + " and " +
                  std::to_string(count(result, 45, 75)) + " pixels, " + std::to_string(result.motionLines) + " lines");
        setMotion(stage->GetPrimAtPath(SdfPath("/Group/Upper")), "none");
        setMotion(stage->GetPrimAtPath(SdfPath("/Lower")), "lines");
        const Result other = render(viewport, 6);
        check(count(other, 125, 155) == 0 && count(other, 45, 75) > 60,
              "and a prim below says otherwise: " + std::to_string(count(other, 125, 155)) + " and " +
                  std::to_string(count(other, 45, 75)) + " pixels");

        // A style for the motion lines of a prim, as for any other kind of line.
        const UsdPrim style = stage->DefinePrim(SdfPath("/Styles/Blue"), TfToken("LineStyle"));
        style.CreateAttribute(TfToken("line:color"), SdfValueTypeNames->Color3f).Set(GfVec3f(0, 0, 1));
        style.CreateAttribute(TfToken("line:width"), SdfValueTypeNames->Float).Set(3.0f);
        stage->GetPrimAtPath(SdfPath("/Lower")).CreateRelationship(TfToken("line:motion:style")).SetTargets({style.GetPath()});
        const Result styled = render(viewport, 6);
        int blue = 0;
        for (int y = 45; y <= 75; ++y)
            for (int x = 0; x < kSize; ++x)
            {
                const float* const color = &styled.color[at(x, y) * 4];
                blue += color[3] > 0.2f && color[2] > 0.5f * color[3] && color[0] < 0.25f * color[2];
            }
        check(blue > 20 && count(styled, 0, kSize - 1) == 0 && styled.motionLines > 0, "in a style of their own");
        style.CreateAttribute(TfToken("line:show"), SdfValueTypeNames->Bool).Set(false);
        check(render(viewport, 6).motionLines == 0, "which may show none");
    }
}

// The outline of a box again where it was: fainter the longer ago, hiding nothing, under the box itself.
void testMultiples()
{
    const UsdStageRefPtr stage = newStage();
    slide(addBox(stage, "/Box", 1.0f));
    // Behind where the box was, a sheet with an edge at row 105. Before it, one over rows 108 to 116 of the
    // left side of the furthest copy.
    addSheet(stage, "/Behind", -4.5f, -3.0f, -0.5f, 0.25f, -3.0f);
    addSheet(stage, "/Before", -3.6f, 0.4f, -3.2f, 0.8f, 3.0f);
    Viewport viewport(stage, SdfPath("/Camera"));
    viewport.set("line:motion:count", VtValue(2));
    viewport.set("line:motion:length", VtValue(4.0f));
    const Result plain = render(viewport, 6);
    viewport.set("line:motion", VtValue(TfToken("multiples")));
    const Result result = render(viewport, 6);
    check(result.multiples == 2 && result.motionLines == 0, "as many as asked for: " + std::to_string(result.multiples));

    // Two and four frames back: 24 and 48 pixels to the left of 80 to 120.
    const float whole = lineAt(plain, 120, 100);
    const float newer = lineAt(result, 56, 100) / whole, older = lineAt(result, 32, 100) / whole;
    check(std::abs(newer - 2.0f / 3.0f) < 0.12f && std::abs(older - 1.0f / 3.0f) < 0.12f,
          "fainter the longer ago: " + std::to_string(newer) + ", " + std::to_string(older));
    check(lineAt(result, 72, 100) / whole > 0.2f, "one does not hide another");
    const float lying = lyingAt(result, 44, 80) / whole;
    check(std::abs(lying - 1.0f / 3.0f) < 0.12f, "its whole outline: " + std::to_string(lying));

    bool same = true;
    for (int y = 82; y <= 118; ++y)
        for (int x = 82; x <= 118; ++x)
            same = same && std::abs(alpha(result, x, y) - alpha(plain, x, y)) < 0.02f;
    check(same && std::abs(lineAt(result, 80, 100) - lineAt(plain, 80, 100)) < 0.05f, "the box lies over them");

    bool through = true;
    for (const int x : {40, 44, 48, 62, 66})
        through = through && std::abs(alpha(result, x, 105) - alpha(plain, x, 105)) < 0.02f && alpha(plain, x, 105) > 0.3f;
    check(through, "what is behind them shows through");
    check(lineAt(result, 32, 112) < 0.05f && lineAt(result, 32, 104) / whole > 0.2f, "what is before them hides them");

    check(render(viewport, 15).multiples == 0, "none of what has stopped");
    viewport.set("line:motion", VtValue(TfToken("none")));
    check(changeOf(plain, render(viewport, 6), 0, 0, -1, -1).count == 0, "and the scene is as it was");
}

// An arm along y from -2 to 2 with a joint at its middle. The upper half swings to the left, 20 degrees a
// frame from frame 1 to 7.
UsdPrim addArm(const UsdStageRefPtr& stage)
{
    const UsdSkelRoot root = UsdSkelRoot::Define(stage, SdfPath("/Arm"));
    const SdfPath skeletonPath("/Arm/Skeleton"), animationPath("/Arm/Skeleton/Animation");
    const VtTokenArray joints = {TfToken("Lower"), TfToken("Lower/Upper")};
    const GfMatrix4d lower = GfMatrix4d(1).SetTranslate(GfVec3d(0, -2, 0));
    const GfMatrix4d upper = GfMatrix4d(1).SetTranslate(GfVec3d(0, 2, 0));  // from the lower one
    UsdSkelSkeleton skeleton = UsdSkelSkeleton::Define(stage, skeletonPath);
    skeleton.CreateJointsAttr().Set(joints);
    skeleton.CreateBindTransformsAttr().Set(VtMatrix4dArray{lower, upper * lower});
    skeleton.CreateRestTransformsAttr().Set(VtMatrix4dArray{lower, upper});

    UsdSkelAnimation animation = UsdSkelAnimation::Define(stage, animationPath);
    animation.CreateJointsAttr().Set(joints);
    animation.CreateTranslationsAttr().Set(VtVec3fArray{GfVec3f(0, -2, 0), GfVec3f(0, 2, 0)});
    animation.CreateScalesAttr().Set(VtVec3hArray{GfVec3h(1), GfVec3h(1)});
    const UsdAttribute rotations = animation.CreateRotationsAttr();
    const auto bend = [](double degrees) { return GfQuatf(GfRotation(GfVec3d(0, 0, 1), degrees).GetQuat()); };
    for (int frame = 1; frame <= 7; ++frame)
        rotations.Set(VtQuatfArray{bend(0), bend(20.0 * (frame - 1))}, UsdTimeCode(frame));
    UsdSkelBindingAPI::Apply(skeleton.GetPrim()).CreateAnimationSourceRel().SetTargets({animationPath});

    VtVec3fArray points;
    VtIntArray counts, indices, influences;
    VtFloatArray weights;
    const int rings = 9;
    const GfVec2f corners[4] = {{-0.5f, -0.3f}, {0.3f, -0.5f}, {0.5f, 0.3f}, {-0.3f, 0.5f}};
    for (int ring = 0; ring < rings; ++ring)
        for (const GfVec2f& corner : corners)
        {
            const float y = -2.0f + 0.5f * float(ring);
            points.push_back(GfVec3f(corner[0], y, corner[1]));
            const float above = std::clamp(0.5f + y, 0.0f, 1.0f);
            influences.push_back(0);
            influences.push_back(1);
            weights.push_back(1.0f - above);
            weights.push_back(above);
        }
    for (int ring = 0; ring + 1 < rings; ++ring)
        for (int i = 0; i < 4; ++i)
        {
            const int a = 4 * ring + i, b = 4 * ring + (i + 1) % 4;
            counts.push_back(4);
            for (const int index : {a, a + 4, b + 4, b})
                indices.push_back(index);
        }
    const int top = 4 * (rings - 1);
    for (const int index : {0, 1, 2, 3, top + 3, top + 2, top + 1, top})
        indices.push_back(index);
    counts.push_back(4);
    counts.push_back(4);

    UsdGeomMesh mesh = UsdGeomMesh::Define(stage, SdfPath("/Arm/Mesh"));
    mesh.CreatePointsAttr().Set(points);
    mesh.CreateFaceVertexCountsAttr().Set(counts);
    mesh.CreateFaceVertexIndicesAttr().Set(indices);
    mesh.CreateSubdivisionSchemeAttr().Set(UsdGeomTokens->none);
    const UsdSkelBindingAPI binding = UsdSkelBindingAPI::Apply(mesh.GetPrim());
    binding.CreateSkeletonRel().SetTargets({skeletonPath});
    binding.CreateJointIndicesPrimvar(false, 2).Set(influences);
    binding.CreateJointWeightsPrimvar(false, 2).Set(weights);
    binding.CreateGeomBindTransformAttr().Set(GfMatrix4d(1));
    return root.GetPrim();
}

// A mesh that a skeleton bends: the half that swings leaves lines, and is drawn again by its joint.
void testSkeleton()
{
    const UsdStageRefPtr stage = newStage();
    const UsdPrim arm = addArm(stage);
    Viewport viewport(stage, SdfPath("/Camera"));
    motionRed(viewport);
    // Close to each other: the half is short, and slow near the joint.
    viewport.set("line:motion:spacing", VtValue(2.5f));
    viewport.set("line:motion:groupSpacing", VtValue(1.0f));
    const Result plain = render(viewport, 4);
    viewport.set("line:motion", VtValue(TfToken("lines")));
    const Result lines = render(viewport, 4);
    int above = 0, below = 0, left = 0;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x)
        {
            if (!isRed(lines, x, y))
                continue;
            (y >= 92 ? above : below) += 1;
            // It swings to the left, so what it leaves is on its right: the tip is at 65.
            left += x < 62;
        }
    check(lines.motionLines > 3 && above > 30, "lines behind the half that swings: " + std::to_string(above));
    check(below == 0 && left == 0, "none at the half that stands, and none ahead");

    viewport.set("line:motion", VtValue(TfToken("multiples")));
    viewport.set("line:motion:count", VtValue(2));
    const Result fast = render(viewport, 4);
    check(fast.multiples == 2, "what is fast of it is drawn again: " + std::to_string(fast.multiples));
    bool isStill = true;
    for (int y = 0; y < 85; ++y)
        for (int x = 0; x < kSize; ++x)
            isStill = isStill && std::abs(alpha(fast, x, y) - alpha(plain, x, y)) < 0.02f;
    check(isStill && changeOf(plain, fast, 0, 0, -1, -1).count > 40, "and nothing of the half that stands");

    viewport.set("line:motion", VtValue(TfToken("none")));
    setMotion(arm, "multiples");
    const UsdAttribute joints = arm.CreateAttribute(TfToken("line:motion:joints"), SdfValueTypeNames->TokenArray);
    joints.Set(VtTokenArray{TfToken("Upper")});
    const Result part = render(viewport, 4);
    check(part.multiples == 2 && changeOf(plain, part, 0, 0, -1, -1).count > 40,
          "or what follows a joint: " + std::to_string(part.multiples));
    joints.Set(VtTokenArray{TfToken("Elbow")});
    check(render(viewport, 4).multiples == 0, "nothing for a joint it does not follow");
    joints.Set(VtTokenArray{TfToken("Upper")});
    check(render(viewport, 4).multiples == 2, "and again");
}

// A file has the lines of what moves in a group of their own.
void testSvg(const std::string& folder)
{
    namespace fs = std::filesystem;
    fs::create_directories(folder);
    const std::string file = folder + "/motion.svg";
    const UsdStageRefPtr stage = newStage();
    slide(addBox(stage, "/Box", 1.0f));
    Viewport viewport(stage, SdfPath("/Camera"));
    const auto write = [&](const char* motion) {
        viewport.set("line:motion", VtValue(TfToken(motion)));
        render(viewport, 6);
        fs::remove(file);
        check(viewport.invoke("writeSvg", {{"file", VtValue(file)}}), "writes a file");
        std::ostringstream text;
        text << std::ifstream(file).rdbuf();
        return text.str();
    };
    const auto has = [](const std::string& text, const char* part) { return text.find(part) != std::string::npos; };
    check(!has(write("none"), "id=\"motion\""), "no group without motion");
    const std::string lines = write("lines");
    check(has(lines, "id=\"motion\"") && has(lines, "id=\"outline\""), "a group for motion lines");
    const std::string multiples = write("multiples");
    check(has(multiples, "id=\"motion\"") && has(multiples, "opacity=\"0.75\""), "and for multiples, each as faint as it is");
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::fprintf(stderr, "usage: motion_test case method [folder]\n");
        return 2;
    }
    const std::string name = argv[1];
    method = argv[2];
    if (name == "lines")
        testLines();
    else if (name == "curved")
        testCurved();
    else if (name == "stage")
        testStage();
    else if (name == "multiples")
        testMultiples();
    else if (name == "skeleton")
        testSkeleton();
    else if (name == "svg" && argc > 3)
        testSvg(argv[3]);
    else
        check(false, "knows the case " + name);
    return failures ? 1 : 0;
}
