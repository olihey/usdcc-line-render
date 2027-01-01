// Meshes and curves that a skeleton or blend shapes pose. Each picture is compared with one of the same stage
// after OpenUSD has written the posed points into it, which needs no computation from the renderer.

#include "viewport.h"

#include <pxr/base/gf/interval.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/quatf.h>
#include <pxr/base/gf/rotation.h>
#include <pxr/base/gf/vec3h.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usdGeom/basisCurves.h>
#include <pxr/usd/usdGeom/primvarsAPI.h>
#include <pxr/usd/usdSkel/animation.h>
#include <pxr/usd/usdSkel/bakeSkinning.h>
#include <pxr/usd/usdSkel/bindingAPI.h>
#include <pxr/usd/usdSkel/blendShape.h>
#include <pxr/usd/usdSkel/root.h>
#include <pxr/usd/usdSkel/skeleton.h>

#include <cstring>

namespace {

constexpr double kFirst = 1, kLast = 20;
constexpr int kRings = 9;  // along the arm, half a unit apart

GfQuatf bend(double degrees)
{
    return GfQuatf(GfRotation(GfVec3d(0, 0, 1), degrees).GetQuat());
}

// A square arm along y from -2 to 2, turned a little so that no edge lies on another. It has a joint at
// its middle, and the upper half bends to the left by 80 degrees until the last frame.
UsdGeomMesh addArm(const UsdStageRefPtr& stage, const std::string& root, const TfToken& scheme)
{
    UsdSkelRoot::Define(stage, SdfPath(root));
    const SdfPath skeletonPath(root + "/Skeleton"), animationPath(root + "/Skeleton/Animation");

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
    // A key at each frame: baking writes points only where there are keys, and between two of those a
    // baked point would go straight where a joint turns.
    for (double frame = kFirst; frame <= kLast; ++frame)
        rotations.Set(VtQuatfArray{bend(0), bend(80 * (frame - kFirst) / (kLast - kFirst))}, UsdTimeCode(frame));
    UsdSkelBindingAPI::Apply(skeleton.GetPrim()).CreateAnimationSourceRel().SetTargets({animationPath});

    VtVec3fArray points;
    VtIntArray counts, indices, influences;
    VtFloatArray weights;
    const GfVec2f corners[4] = {{-0.5f, -0.3f}, {0.3f, -0.5f}, {0.5f, 0.3f}, {-0.3f, 0.5f}};
    for (int ring = 0; ring < kRings; ++ring)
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
    for (int ring = 0; ring + 1 < kRings; ++ring)
        for (int i = 0; i < 4; ++i)
        {
            const int a = 4 * ring + i, b = 4 * ring + (i + 1) % 4;
            counts.push_back(4);
            for (const int index : {a, a + 4, b + 4, b})
                indices.push_back(index);
        }
    const int top = 4 * (kRings - 1);
    for (const int index : {0, 1, 2, 3, top + 3, top + 2, top + 1, top})
        indices.push_back(index);
    counts.push_back(4);
    counts.push_back(4);

    UsdGeomMesh mesh = UsdGeomMesh::Define(stage, SdfPath(root + "/Mesh"));
    mesh.CreatePointsAttr().Set(points);
    mesh.CreateFaceVertexCountsAttr().Set(counts);
    mesh.CreateFaceVertexIndicesAttr().Set(indices);
    mesh.CreateSubdivisionSchemeAttr().Set(scheme);
    const UsdSkelBindingAPI binding = UsdSkelBindingAPI::Apply(mesh.GetPrim());
    binding.CreateSkeletonRel().SetTargets({skeletonPath});
    binding.CreateJointIndicesPrimvar(false, 2).Set(influences);
    binding.CreateJointWeightsPrimvar(false, 2).Set(weights);
    binding.CreateGeomBindTransformAttr().Set(GfMatrix4d(1));
    return mesh;
}

// Four wires along the edges of the arm in place of its mesh, in the same pose.
UsdGeomBasisCurves addWires(const UsdStageRefPtr& stage, const UsdGeomMesh& mesh)
{
    VtVec3fArray points, along;
    VtIntArray joints, influences;
    VtFloatArray weights, each;
    const UsdSkelBindingAPI arm(mesh.GetPrim());
    mesh.GetPointsAttr().Get(&points);
    arm.GetJointIndicesPrimvar().Get(&joints);
    arm.GetJointWeightsPrimvar().Get(&weights);
    for (int edge = 0; edge < 4; ++edge)
        for (int ring = 0; ring < kRings; ++ring)
        {
            const size_t i = size_t(4 * ring + edge);
            along.push_back(points[i]);
            for (const size_t k : {2 * i, 2 * i + 1})
            {
                influences.push_back(joints[k]);
                each.push_back(weights[k]);
            }
        }
    UsdGeomBasisCurves wires = UsdGeomBasisCurves::Define(stage, mesh.GetPath().GetParentPath().AppendChild(TfToken("Wires")));
    wires.CreateTypeAttr().Set(UsdGeomTokens->linear);
    wires.CreatePointsAttr().Set(along);
    wires.CreateCurveVertexCountsAttr().Set(VtIntArray(4, kRings));
    const UsdSkelBindingAPI binding = UsdSkelBindingAPI::Apply(wires.GetPrim());
    binding.CreateSkeletonRel().SetTargets({mesh.GetPath().GetParentPath().AppendChild(TfToken("Skeleton"))});
    binding.CreateJointIndicesPrimvar(false, 2).Set(influences);
    binding.CreateJointWeightsPrimvar(false, 2).Set(each);
    binding.CreateGeomBindTransformAttr().Set(GfMatrix4d(1));
    stage->RemovePrim(mesh.GetPath());
    return wires;
}

// Pulls the top of the arm out into a point, by a weight that grows until the last frame.
void addBlendShape(const UsdStageRefPtr& stage, const UsdGeomMesh& mesh)
{
    const SdfPath shapePath = mesh.GetPath().AppendChild(TfToken("Point"));
    const UsdSkelBlendShape shape = UsdSkelBlendShape::Define(stage, shapePath);
    const int top = 4 * (kRings - 1);
    shape.CreatePointIndicesAttr().Set(VtIntArray{top, top + 1});
    shape.CreateOffsetsAttr().Set(VtVec3fArray{GfVec3f(-1, 1, 0), GfVec3f(-1, 1, 0)});
    const UsdSkelBindingAPI binding(mesh.GetPrim());
    binding.CreateBlendShapesAttr().Set(VtTokenArray{TfToken("point")});
    binding.CreateBlendShapeTargetsRel().SetTargets({shapePath});

    const SdfPath animationPath = mesh.GetPath().GetParentPath().AppendPath(SdfPath("Skeleton/Animation"));
    const UsdSkelAnimation animation(stage->GetPrimAtPath(animationPath));
    animation.CreateBlendShapesAttr().Set(VtTokenArray{TfToken("point")});
    const UsdAttribute weights = animation.CreateBlendShapeWeightsAttr();
    weights.Set(VtFloatArray{0.0f}, UsdTimeCode(kFirst));
    weights.Set(VtFloatArray{1.0f}, UsdTimeCode(kLast));
}

UsdStageRefPtr copy(const UsdStageRefPtr& stage)
{
    const SdfLayerRefPtr layer = SdfLayer::CreateAnonymous(".usda");
    layer->TransferContent(stage->GetRootLayer());
    return UsdStage::Open(layer);
}

// The same stage with points for each frame in place of what poses them.
UsdStageRefPtr bake(const UsdStageRefPtr& stage)
{
    const UsdStageRefPtr baked = copy(stage);
    int roots = 0;
    for (const UsdPrim& prim : baked->Traverse())
        if (prim.IsA<UsdSkelRoot>())
        {
            check(UsdSkelBakeSkinning(UsdSkelRoot(prim), GfInterval(kFirst, kLast)), "bakes");
            ++roots;
        }
    check(roots > 0, "has something to bake");
    return baked;
}

// The largest difference between two pictures, in any channel of any pixel.
float difference(const Result& a, const Result& b)
{
    float largest = 0.0f;
    for (size_t i = 0; i < a.color.size(); ++i)
        largest = std::max(largest, std::abs(a.color[i] - b.color[i]));
    return largest;
}

// Goes through the frames in one viewport, forth and back, as an animation that plays does.
void compare(const UsdStageRefPtr& stage, const UsdStageRefPtr& baked)
{
    Viewport posed(stage, SdfPath("/Camera")), expected(baked, SdfPath("/Camera"));
    Result before;
    for (const double frame : {1.0, 10.0, 20.0, 4.0})
    {
        posed.setFrame(frame);
        expected.setFrame(frame);
        const Result picture = posed.render(), reference = expected.render();
        const std::string name = "frame " + std::to_string(int(frame));
        check(reference.linePixels() > 100, name + ": has lines to compare with");
        const float off = difference(picture, reference);
        std::printf("     %s: %d and %d pixels of line, %g apart\n", name.c_str(), picture.linePixels(),
                    reference.linePixels(), double(off));
        // Two ways to round a point: not a visible difference.
        check(off < 0.02f, name + ": is as the baked points are");
        if (!before.color.empty())
            check(difference(picture, before) > 0.5f, name + ": has moved");
        before = picture;
    }
}

void testSkeleton()
{
    const UsdStageRefPtr stage = newStage();
    addArm(stage, "/Arm", UsdGeomTokens->none);
    // The skeleton, its mesh and the root each have a place of their own.
    UsdGeomXformCommonAPI(stage->GetPrimAtPath(SdfPath("/Arm"))).SetTranslate(GfVec3d(0.7, -0.6, 0));
    UsdGeomXformCommonAPI(stage->GetPrimAtPath(SdfPath("/Arm/Skeleton"))).SetTranslate(GfVec3d(0.4, 0, 0));
    compare(stage, bake(stage));
}

// Curves follow a skeleton as meshes do.
void testCurves()
{
    const UsdStageRefPtr stage = newStage();
    addWires(stage, addArm(stage, "/Arm", UsdGeomTokens->none));
    UsdGeomXformCommonAPI(stage->GetPrimAtPath(SdfPath("/Arm"))).SetTranslate(GfVec3d(0.7, -0.6, 0));
    compare(stage, bake(stage));
}

void testBlendShapes()
{
    const UsdStageRefPtr stage = newStage();
    addBlendShape(stage, addArm(stage, "/Arm", UsdGeomTokens->none));
    compare(stage, bake(stage));
}

void testSmooth()
{
    const UsdStageRefPtr stage = newStage();
    addArm(stage, "/Arm", UsdGeomTokens->catmullClark);
    compare(stage, bake(stage));
}

// Two native instances of one arm. Points can only be written into prims of their own.
void testInstances()
{
    const UsdStageRefPtr stage = newStage();
    stage->CreateClassPrim(SdfPath("/Model"));
    addArm(stage, "/Model/Arm", UsdGeomTokens->none);
    const SdfPath instances[2] = {SdfPath("/Left"), SdfPath("/Right")};
    for (int i = 0; i < 2; ++i)
    {
        const UsdPrim prim = stage->DefinePrim(instances[i], TfToken("Xform"));
        prim.GetReferences().AddInternalReference(SdfPath("/Model"));
        prim.SetInstanceable(true);
        UsdGeomXformCommonAPI(prim).SetTranslate(GfVec3d(i ? 2.6 : -0.9, 0, 0));
    }
    const UsdStageRefPtr separate = copy(stage);
    for (const SdfPath& path : instances)
        separate->GetPrimAtPath(path).SetInstanceable(false);
    check(stage->GetPrimAtPath(instances[0]).IsInstance(), "is an instance");
    compare(stage, bake(separate));
}

// An edit of the pose, and of the points it starts from, at one frame.
void testEdits()
{
    const UsdStageRefPtr stage = newStage();
    const UsdGeomMesh mesh = addArm(stage, "/Arm", UsdGeomTokens->none);
    Viewport viewport(stage, SdfPath("/Camera"));
    viewport.setFrame(kLast);
    Result before = viewport.render();
    const auto compareEdit = [&](const std::string& what) {
        const Result after = viewport.render();
        Viewport expected(bake(stage), SdfPath("/Camera"));
        expected.setFrame(kLast);
        check(difference(after, before) > 0.5f, what + ": shows");
        check(difference(after, expected.render()) < 0.02f, what + ": is as the baked points are");
        before = after;
    };

    // Another line style by reference composes the mesh again, in the pose that it had.
    UsdReferences references = stage->GetPrimAtPath(SdfPath("/Arm")).GetReferences();
    references.SetReferences({SdfReference(USDCC_NPR_STYLES_DIR "/ink.usda", SdfPath("/BrushPen"))});
    const Result styled = viewport.render();
    check(difference(styled, before) > 0.5f, "another style: shows");
    check(styled.built == 0, "another style: builds nothing: " + std::to_string(styled.built));
    references.ClearReferences();
    check(difference(viewport.render(), before) == 0.0f, "another style: and back");

    const UsdSkelAnimation animation(stage->GetPrimAtPath(SdfPath("/Arm/Skeleton/Animation")));
    animation.GetRotationsAttr().Set(VtQuatfArray{bend(0), bend(-40)}, UsdTimeCode(kLast));
    compareEdit("another pose");

    VtVec3fArray points;
    mesh.GetPointsAttr().Get(&points);
    for (GfVec3f& point : points)
        point[0] *= 1.8f;
    mesh.GetPointsAttr().Set(points);
    compareEdit("other points");

    // A mesh that nothing poses any more has its own points again.
    for (const char* name : {"skel:skeleton", "primvars:skel:jointIndices", "primvars:skel:jointWeights"})
        mesh.GetPrim().RemoveProperty(TfToken(name));
    mesh.GetPrim().RemoveAPI<UsdSkelBindingAPI>();
    const Result alone = viewport.render();
    Viewport fresh(copy(stage), SdfPath("/Camera"));
    fresh.setFrame(kLast);
    check(difference(alone, before) > 0.5f, "no skeleton: shows");
    check(difference(alone, fresh.render()) == 0.0f, "no skeleton: is as in a new viewport");
}

// Marks go by the points that a skeleton or blend shapes start from, as if a primvar said where those are.
void testMarks()
{
    for (const char* const marks : {"engraving", "hatching", "dots"})
        for (const TfToken& scheme : {UsdGeomTokens->none, UsdGeomTokens->catmullClark})
            for (const int posed : {1, 2, 3})
            {
                const UsdStageRefPtr stage = newStage();
                const UsdGeomMesh mesh = addArm(stage, "/Arm", scheme);
                if (posed & 2)
                    addBlendShape(stage, mesh);
                if (!(posed & 1))
                    stage->GetPrimAtPath(SdfPath("/Arm/Skeleton/Animation")).RemoveProperty(TfToken("rotations"));
                if (!(posed & 1))
                    UsdSkelAnimation(stage->GetPrimAtPath(SdfPath("/Arm/Skeleton/Animation")))
                        .CreateRotationsAttr()
                        .Set(VtQuatfArray{bend(0), bend(0)});
                mesh.GetPrim().CreateAttribute(TfToken("npr:marks"), SdfValueTypeNames->Token, true).Set(TfToken(marks));
                mesh.GetPrim().CreateAttribute(TfToken("npr:marks:spacing"), SdfValueTypeNames->Float, true).Set(6.0f);
                VtVec3fArray points;
                mesh.GetPointsAttr().Get(&points);

                const UsdStageRefPtr baked = bake(stage);
                const UsdGeomPrimvarsAPI primvars(baked->GetPrimAtPath(mesh.GetPath()));
                Viewport viewport(stage, SdfPath("/Camera")), expected(baked, SdfPath("/Camera"));
                // All that faces the camera is dark, so its marks are wide.
                for (Viewport* const each : {&viewport, &expected})
                    each->set("npr:marks:light", VtValue(std::string("1 0 -1")));
                const std::string name = std::string(marks) + " on " + scheme.GetString() + ", " + std::to_string(posed);
                for (const double frame : {20.0, 7.0})
                {
                    // Points that are where they are now give other marks.
                    VtVec3fArray now;
                    UsdGeomMesh(primvars.GetPrim()).GetPointsAttr().Get(&now, UsdTimeCode(frame));
                    const UsdGeomPrimvar rest =
                        primvars.CreatePrimvar(TfToken("Pref"), SdfValueTypeNames->Point3fArray, UsdGeomTokens->vertex);
                    rest.Set(now);
                    viewport.setFrame(frame);
                    expected.setFrame(frame);
                    const Result swimming = expected.render();
                    rest.Set(points);
                    const Result due = expected.render(), found = viewport.render();
                    const auto changed = [&](const Result& other) {
                        size_t count = 0;
                        for (size_t i = 3; i < found.color.size(); i += 4)
                            count += std::abs(found.color[i] - other.color[i]) > 0.1f;
                        return count;
                    };
                    check(viewport.stat("surfaceMarks") > 4 && changed(due) < 3 && changed(swimming) > 25,
                          name + ": " + std::to_string(changed(due)) + " pixels differ from what is due, " +
                              std::to_string(changed(swimming)) + " from marks that swim");
                }
            }
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc != 3)
    {
        std::fprintf(stderr, "usage: skin_test case method\n");
        return 2;
    }
    const std::string name = argv[1];
    method = argv[2];
    if (name == "skeleton")
        testSkeleton();
    else if (name == "curves")
        testCurves();
    else if (name == "blend_shapes")
        testBlendShapes();
    else if (name == "smooth")
        testSmooth();
    else if (name == "instances")
        testInstances();
    else if (name == "edits")
        testEdits();
    else if (name == "marks")
        testMarks();
    else
        check(false, "knows the case " + name);
    return failures ? 1 : 0;
}
