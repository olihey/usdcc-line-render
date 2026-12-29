// Smear frames: the points that the filter usdccSmear hands to every renderer, when it says that they are new, and
// what usdcc Line draws of them.

#include "viewport.h"

#include <pxr/base/gf/quatf.h>
#include <pxr/base/gf/range3d.h>
#include <pxr/base/gf/vec3h.h>
#include <pxr/base/work/loops.h>
#include <pxr/imaging/hd/extentSchema.h>
#include <pxr/imaging/hd/primvarsSchema.h>
#include <pxr/imaging/hd/sceneIndex.h>
#include <pxr/imaging/hd/sceneIndexObserver.h>
#include <pxr/imaging/hd/sceneIndexPluginRegistry.h>
#include <pxr/imaging/hd/xformSchema.h>
#include <pxr/usd/usd/inherits.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdSkel/animation.h>
#include <pxr/usd/usdSkel/bindingAPI.h>
#include <pxr/usd/usdSkel/root.h>
#include <pxr/usd/usdSkel/skeleton.h>
#include <pxr/usdImaging/usdImaging/sceneIndices.h>
#include <pxr/usdImaging/usdImaging/stageSceneIndex.h>

#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>

namespace {

// How much the normal at a corner of a box looks along one of its axes.
const double kCorner = 1.0 / std::sqrt(3.0);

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

// From x = -3 at frame 1 to x = 3 at frame 11 and no further: 0.6 units a frame.
UsdGeomXformOp slide(const UsdGeomXformable& prim, double y = 0.0)
{
    const UsdGeomXformOp translate = prim.AddTranslateOp();
    translate.Set(GfVec3d(-3, y, 0), UsdTimeCode(1));
    translate.Set(GfVec3d(3, y, 0), UsdTimeCode(11));
    return translate;
}

UsdAttribute setMotion(const UsdPrim& prim, const char* motion)
{
    const UsdAttribute attribute =
        prim.CreateAttribute(TfToken("line:motion"), SdfValueTypeNames->Token, false, SdfVariabilityVarying);
    attribute.Set(TfToken(motion));
    return attribute;
}

UsdAttribute setNumber(const UsdPrim& prim, const char* name, float value)
{
    const UsdAttribute attribute = prim.CreateAttribute(TfToken(name), SdfValueTypeNames->Float);
    attribute.Set(value);
    return attribute;
}

// A stage as a renderer sees it through the filters that are there for every renderer. It keeps what it has read
// of a mesh until it is told that this is new, as a render delegate does, and keeps the prims' containers for as
// long as the prims are there, as filters do.
class Scene final : public HdSceneIndexObserver
{
public:
    explicit Scene(const UsdStageRefPtr& stage, double frame = 1.0)
    {
        UsdImagingCreateSceneIndicesInfo info;
        info.stage = stage;
        const UsdImagingSceneIndices indices = UsdImagingCreateSceneIndices(info);
        _stage = indices.stageSceneIndex;
        _stage->SetTime(UsdTimeCode(frame));
        _scene = HdSceneIndexPluginRegistry::GetInstance().AppendSceneIndicesForRenderer(
            "No renderer of this name", indices.finalSceneIndex, "smear_test", std::string());
        _self = TfCreateWeakPtr(this);
        _scene->AddObserver(_self);
    }
    ~Scene() override { _scene->RemoveObserver(_self); }

    void setFrame(double frame)
    {
        _stage->ApplyPendingUpdates();
        _stage->SetTime(UsdTimeCode(frame));
    }
    void update() { _stage->ApplyPendingUpdates(); }

    VtVec3fArray points(const char* path)
    {
        const SdfPath id(path);
        const auto known = _points.find(id);
        if (known != _points.end())
            return known->second;
        const HdSampledDataSourceHandle source = pointsSource(path);
        return _points[id] = source ? source->GetValue(0.0f).GetWithDefault<VtVec3fArray>() : VtVec3fArray();
    }
    HdSampledDataSourceHandle pointsSource(const char* path)
    {
        return HdPrimvarsSchema::GetFromParent(_prim(SdfPath(path))).GetPrimvar(HdTokens->points).GetPrimvarValue();
    }
    bool has(const char* path, const TfToken& primvar)
    {
        const auto known = _primvars.find(SdfPath(path));
        TfTokenVector& names = known != _primvars.end() ? known->second : (_primvars[SdfPath(path)] =
            HdPrimvarsSchema::GetFromParent(_prim(SdfPath(path))).GetPrimvarNames());
        // Storm makes no shader for a mesh that has a name twice.
        check(std::set<TfToken>(names.begin(), names.end()).size() == names.size(), std::string(path) + " has each name once");
        // A name goes with a value.
        const bool isThere = std::find(names.begin(), names.end(), primvar) != names.end();
        check(isThere == bool(HdPrimvarsSchema::GetFromParent(_prim(SdfPath(path))).GetPrimvar(primvar)),
              std::string(path) + " says the same of its " + primvar.GetString());
        return isThere;
    }
    GfRange3d extent(const char* path)
    {
        const auto known = _extents.find(SdfPath(path));
        if (known != _extents.end())
            return known->second;
        const HdExtentSchema extent = HdExtentSchema::GetFromParent(_prim(SdfPath(path)));
        return _extents[SdfPath(path)] = extent && extent.GetMin() && extent.GetMax()
                                             ? GfRange3d(extent.GetMin()->GetTypedValue(0.0f), extent.GetMax()->GetTypedValue(0.0f))
                                             : GfRange3d();
    }
    // How many times the points of a mesh were called new.
    int news(const char* path) { return _news[SdfPath(path)]; }

    void PrimsAdded(const HdSceneIndexBase&, const AddedPrimEntries& entries) override
    {
        for (const AddedPrimEntry& entry : entries)
            _forget(entry.primPath);
    }
    void PrimsRemoved(const HdSceneIndexBase&, const RemovedPrimEntries& entries) override
    {
        for (const RemovedPrimEntry& entry : entries)
        {
            std::vector<SdfPath> gone;
            for (const auto& prim : _prims)
                if (prim.first.HasPrefix(entry.primPath))
                    gone.push_back(prim.first);
            for (const SdfPath& path : gone)
                _forget(path);
        }
    }
    void PrimsDirtied(const HdSceneIndexBase&, const DirtiedPrimEntries& entries) override
    {
        for (const DirtiedPrimEntry& entry : entries)
        {
            if (entry.dirtyLocators.Intersects(HdPrimvarsSchema::GetPointsLocator()))
            {
                _points.erase(entry.primPath);
                ++_news[entry.primPath];
            }
            if (entry.dirtyLocators.Intersects(HdPrimvarsSchema::GetNormalsLocator()))
                _primvars.erase(entry.primPath);
            if (entry.dirtyLocators.Intersects(HdExtentSchema::GetDefaultLocator()))
                _extents.erase(entry.primPath);
        }
    }
    void PrimsRenamed(const HdSceneIndexBase& sender, const RenamedPrimEntries& entries) override
    {
        ConvertPrimsRenamedToRemovedAndAdded(sender, entries, this);
    }

private:
    HdContainerDataSourceHandle _prim(const SdfPath& path)
    {
        HdContainerDataSourceHandle& prim = _prims[path];
        if (!prim)
            prim = _scene->GetPrim(path).dataSource;
        return prim;
    }
    void _forget(const SdfPath& path)
    {
        _prims.erase(path);
        _points.erase(path);
        _primvars.erase(path);
        _extents.erase(path);
        ++_news[path];
    }

    UsdImagingStageSceneIndexRefPtr _stage;
    HdSceneIndexBaseRefPtr _scene;
    TfWeakPtr<Scene> _self;
    std::map<SdfPath, HdContainerDataSourceHandle> _prims;
    std::map<SdfPath, VtVec3fArray> _points;
    std::map<SdfPath, TfTokenVector> _primvars;
    std::map<SdfPath, GfRange3d> _extents;
    std::map<SdfPath, int> _news;
};

bool isNear(const VtVec3fArray& a, const VtVec3fArray& b, float most = 1e-4f)
{
    if (a.size() != b.size() || a.empty())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
        if ((a[i] - b[i]).GetLength() > most)
            return false;
    return true;
}

VtVec3fArray pointsOf(const UsdStageRefPtr& stage, const char* path)
{
    VtVec3fArray points;
    UsdGeomMesh(stage->GetPrimAtPath(SdfPath(path))).GetPointsAttr().Get(&points);
    return points;
}

// The points of a file with the rear of the mesh, which is at its lower x, moved by one length and its front by
// another.
VtVec3fArray moved(VtVec3fArray points, double rear, double front)
{
    for (GfVec3f& point : points)
        point[0] += float(point[0] < 0.0f ? rear : front);
    return points;
}

// The rear of what moves evenly is `length` frames back, and its front `lead` frames ahead.
void testPoints()
{
    const UsdStageRefPtr stage = newStage();
    const UsdGeomXform figure = UsdGeomXform::Define(stage, SdfPath("/Figure"));
    slide(figure);
    addBox(stage, "/Figure/Box", 1.0f);
    // Points that look straight back and straight ahead, which a box does not have.
    UsdGeomMesh gem = UsdGeomMesh::Define(stage, SdfPath("/Figure/Gem"));
    gem.CreatePointsAttr().Set(VtVec3fArray{GfVec3f(-1, 0, 0), GfVec3f(1, 0, 0), GfVec3f(0, -1, 0), GfVec3f(0, 1, 0),
                                            GfVec3f(0, 0, -1), GfVec3f(0, 0, 1)});
    gem.CreateFaceVertexCountsAttr().Set(VtIntArray{3, 3, 3, 3, 3, 3, 3, 3});
    gem.CreateFaceVertexIndicesAttr().Set(
        VtIntArray{1, 3, 5, 3, 0, 5, 0, 2, 5, 2, 1, 5, 3, 1, 4, 0, 3, 4, 2, 0, 4, 1, 2, 4});
    addBox(stage, "/Figure/Still", 1.0f);
    setMotion(stage->GetPrimAtPath(SdfPath("/Figure/Still")), "none");
    slide(addBox(stage, "/Beside", 1.0f));
    const UsdPrim prim = figure.GetPrim();
    setMotion(prim, "smear");
    const VtVec3fArray box = pointsOf(stage, "/Figure/Box"), diamond = pointsOf(stage, "/Figure/Gem");

    // 0.6 units a frame. Three frames back and half a frame ahead, if nobody says so.
    const auto sticks = [&](double rear, double front) {
        VtVec3fArray points = diamond;
        points[0][0] -= float(rear);
        points[1][0] += float(front);
        return points;
    };
    Scene scene(stage, 6);
    check(isNear(scene.points("/Figure/Gem"), sticks(1.8, 0.3)), "the rear is three frames back, the front half a one ahead");
    check(isNear(scene.points("/Figure/Box"), moved(box, -1.8 * kCorner, 0.3 * kCorner)), "a corner by where it looks");
    check(isNear(scene.points("/Figure/Still"), box, 0.0f), "not what says none below it");
    check(isNear(scene.points("/Beside"), box, 0.0f), "nor what says nothing");

    setNumber(prim, "line:motion:length", 2.0f);
    setNumber(prim, "line:motion:lead", 1.0f);
    // Not the one that says smear.
    setNumber(gem.GetPrim(), "line:motion:length", 9.0f);
    scene.update();
    check(isNear(scene.points("/Figure/Gem"), sticks(1.2, 0.6)), "other lengths, of the prim that says smear");
    const UsdAttribute threshold = setNumber(prim, "line:motion:smearThreshold", 0.3f);
    scene.update();
    check(isNear(scene.points("/Figure/Gem"), sticks(0.6, 0.3)), "half as long at twice the threshold");
    threshold.Set(0.7f);
    scene.update();
    check(isNear(scene.points("/Figure/Gem"), diamond, 0.0f), "and not below it");
    threshold.Set(0.0f);

    // Any time in the shutter, though only the transform changes.
    scene.update();
    std::vector<HdSampledDataSource::Time> times;
    const HdSampledDataSourceHandle source = scene.pointsSource("/Figure/Gem");
    check(source && source->GetContributingSampleTimesForInterval(-0.5f, 0.5f, &times) && times.size() > 1,
          "the points have times of their own");
    check(isNear(source->GetValue(-0.5f).Get<VtVec3fArray>(), sticks(1.2, 0.6)), "and are smeared at each");

    // Where it is turned, grown and mirrored the way is still along the world's x.
    UsdGeomXformable(gem).AddScaleOp().Set(GfVec3f(-2, 1, 1));
    scene.update();
    VtVec3fArray wide = diamond;
    wide[0][0] -= 0.3f;  // what was the rear is the front now
    wide[1][0] += 0.6f;
    check(isNear(scene.points("/Figure/Gem"), wide), "also in a space of its own");
}

// Where nothing moves, or nothing asks for it, the points are the file's.
void testStill()
{
    const UsdStageRefPtr stage = newStage();
    const UsdGeomMesh mesh = addBox(stage, "/Box", 1.0f);
    slide(mesh);
    const VtVec3fArray box = pointsOf(stage, "/Box");
    const auto isPlainAt = [&](double frame) { return isNear(Scene(stage, frame).points("/Box"), box, 0.0f); };
    check(isPlainAt(6), "nothing without a word");
    const UsdAttribute motion = setMotion(mesh.GetPrim(), "smear");
    check(!isPlainAt(6), "a smear");
    check(isPlainAt(1) && isPlainAt(20), "none before it starts and long after it stops");
    motion.Set(TfToken("none"), UsdTimeCode(5));
    motion.Set(TfToken("smear"), UsdTimeCode(8));
    check(isPlainAt(6) && !isPlainAt(9), "it may change with the frame");
    motion.Clear();
    for (const char* const other : {"lines", "multiples", "none"})
    {
        motion.Set(TfToken(other));
        check(isPlainAt(6), std::string("nothing for ") + other);
    }
    motion.Set(TfToken("smear"));
    setNumber(mesh.GetPrim(), "line:motion:length", 0.0f);
    setNumber(mesh.GetPrim(), "line:motion:lead", 0.0f);
    check(isPlainAt(6), "nor for no frames");

    // A mesh that is drawn many times is shared, and stays as it is.
    const UsdStageRefPtr many = newStage();
    addBox(many, "/Class/Box", 1.0f);
    many->GetPrimAtPath(SdfPath("/Class")).SetSpecifier(SdfSpecifierClass);
    for (const char* const path : {"/A", "/B"})
    {
        const UsdGeomXform copy = UsdGeomXform::Define(many, SdfPath(path));
        copy.GetPrim().GetInherits().AddInherit(SdfPath("/Class"));
        copy.GetPrim().SetInstanceable(true);
        slide(copy);
    }
    setMotion(many->GetPrimAtPath(SdfPath("/Class/Box")), "smear");
    Viewport viewport(many, SdfPath("/Camera"));
    viewport.setFrame(6);
    const Result smeared = viewport.render();
    setMotion(many->GetPrimAtPath(SdfPath("/Class/Box")), "none");
    check(smeared.linePixels() > 0 && smeared.color == viewport.render().color, "instances are not smeared");
}

// A box that one joint of a skeleton carries, evenly along x.
void addPosed(const UsdStageRefPtr& stage)
{
    UsdSkelRoot::Define(stage, SdfPath("/Posed"));
    const SdfPath skeletonPath("/Posed/Skeleton"), animationPath("/Posed/Skeleton/Animation");
    const VtTokenArray joints = {TfToken("Root")};
    const UsdSkelSkeleton skeleton = UsdSkelSkeleton::Define(stage, skeletonPath);
    skeleton.CreateJointsAttr().Set(joints);
    skeleton.CreateBindTransformsAttr().Set(VtMatrix4dArray{GfMatrix4d(1)});
    skeleton.CreateRestTransformsAttr().Set(VtMatrix4dArray{GfMatrix4d(1)});
    const UsdSkelAnimation animation = UsdSkelAnimation::Define(stage, animationPath);
    animation.CreateJointsAttr().Set(joints);
    animation.CreateScalesAttr().Set(VtVec3hArray{GfVec3h(1)});
    animation.CreateRotationsAttr().Set(VtQuatfArray{GfQuatf(1)});
    const UsdAttribute translations = animation.CreateTranslationsAttr();
    translations.Set(VtVec3fArray{GfVec3f(-3, 0, 0)}, UsdTimeCode(1));
    translations.Set(VtVec3fArray{GfVec3f(3, 0, 0)}, UsdTimeCode(11));
    UsdSkelBindingAPI::Apply(skeleton.GetPrim()).CreateAnimationSourceRel().SetTargets({animationPath});
    const UsdGeomMesh mesh = addBox(stage, "/Posed/Box", 1.0f);
    const UsdSkelBindingAPI binding = UsdSkelBindingAPI::Apply(mesh.GetPrim());
    binding.CreateSkeletonRel().SetTargets({skeletonPath});
    binding.CreateJointIndicesPrimvar(true, 1).Set(VtIntArray{0});
    binding.CreateJointWeightsPrimvar(true, 1).Set(VtFloatArray{1.0f});
    binding.CreateGeomBindTransformAttr().Set(GfMatrix4d(1));
}

// What a skeleton moves is smeared like what a transform moves.
void testSkeleton()
{
    const UsdStageRefPtr stage = newStage();
    addPosed(stage);
    const VtVec3fArray box = pointsOf(stage, "/Posed/Box");
    const UsdPrim root = stage->GetPrimAtPath(SdfPath("/Posed"));
    const UsdAttribute motion = setMotion(root, "none");
    Scene scene(stage, 6);
    // What computes them does so in the renderer then.
    const VtVec3fArray before = scene.points("/Posed/Box");
    motion.Set(TfToken("smear"));
    scene.update();
    check(isNear(scene.points("/Posed/Box"), moved(box, -1.8 * kCorner, 0.3 * kCorner), 1e-3f), "long");
    scene.setFrame(20);
    VtVec3fArray there = box;
    for (GfVec3f& point : there)
        point[0] += 3.0f;
    check(isNear(scene.points("/Posed/Box"), there, 1e-3f), "and where the skeleton has it when it stands");
    motion.Set(TfToken("none"));
    scene.setFrame(6);
    check(scene.points("/Posed/Box") == before, "and the renderer's again without a smear");

    motion.Set(TfToken("smear"));
    scene.update();
    check(scene.has("/Posed/Box", HdTokens->points), "with points while it is smeared");
    motion.Set(TfToken("none"));

    // Through a renderer, which has to follow the mesh from a computation to points and back.
    Viewport viewport(stage, SdfPath("/Camera"));
    viewport.setFrame(6);
    const Result plain = viewport.render();
    motion.Set(TfToken("smear"));
    const Result smeared = viewport.render();
    motion.Set(TfToken("none"));
    check(plain.linePixels() > 0 && smeared.color != plain.color, "a picture has it");
    check(viewport.render().color == plain.color, "and is as before without it");
}

// Whoever keeps the points until they are called new has those of a new start at any time, and they are not called
// new for nothing.
void testChanges()
{
    const UsdStageRefPtr stage = newStage();
    const UsdGeomXform figure = UsdGeomXform::Define(stage, SdfPath("/Figure"));
    const UsdGeomXformOp way = slide(figure);
    const UsdGeomMesh box = addBox(stage, "/Figure/Box", 1.0f);
    // There from the start: a new primvar makes all of them new, before the filter.
    box.CreateDisplayColorAttr().Set(VtVec3fArray{GfVec3f(0, 1, 0)});
    const UsdGeomMesh beside = addBox(stage, "/Beside", 1.0f);
    const UsdGeomXformOp waysBeside = slide(beside, 2.0);
    addPosed(stage);
    setMotion(stage->GetPrimAtPath(SdfPath("/Posed")), "smear");
    UsdPrim prim = figure.GetPrim();
    const UsdAttribute motion = setMotion(prim, "smear");
    const char* const paths[] = {"/Figure/Box", "/Beside", "/Posed/Box"};

    double frame = 6;
    Scene scene(stage, frame);
    const auto follows = [&](const std::string& what) {
        scene.setFrame(frame);
        Scene fresh(stage, frame);
        for (const char* const path : paths)
            if (!(scene.points(path) == fresh.points(path)))
                return check(false, what + ": " + path);
        check(true, what);
    };
    follows("a start");
    const VtVec3fArray first = scene.points("/Figure/Box"), firstPosed = scene.points("/Posed/Box");
    for (const double next : {7.0, 20.0, 3.0, 6.0})
    {
        frame = next;
        follows("frame " + std::to_string(int(next)));
    }
    check(scene.points("/Figure/Box") == first && scene.points("/Posed/Box") == firstPosed, "there and back");

    // Of an edit that goes for a mesh, or does not.
    const auto edit = [&](const std::string& what, bool goes, const std::function<void()>& change) {
        const VtVec3fArray before = scene.points("/Figure/Box");
        const int news = scene.news("/Figure/Box");
        change();
        follows(what);
        check((scene.points("/Figure/Box") != before) == goes, goes ? "  and the points are others" : "  and they stay");
        if (!goes)
            check(scene.news("/Figure/Box") == news, "  without being called new");
    };
    edit("a key at another frame", true, [&] { way.Set(GfVec3d(-9, 0, 0), UsdTimeCode(1)); });
    edit("a key of another mesh", false, [&] { waysBeside.Set(GfVec3d(-9, 0, 0), UsdTimeCode(1)); });
    edit("a color", false, [&] { box.GetDisplayColorAttr().Set(VtVec3fArray{GfVec3f(1, 0, 0)}); });
    edit("points", true, [&] {
        VtVec3fArray points = pointsOf(stage, "/Figure/Box");
        points[0] *= 1.5f;
        box.GetPointsAttr().Set(points);
    });
    edit("the side of the faces", true, [&] { box.CreateOrientationAttr().Set(UsdGeomTokens->leftHanded); });
    edit("a length", true, [&] { setNumber(prim, "line:motion:length", 1.0f); });
    edit("a lead", true, [&] { setNumber(prim, "line:motion:lead", 1.0f); });
    edit("a threshold", true, [&] { setNumber(prim, "line:motion:smearThreshold", 0.1f); });
    edit("a length that changes with the frame", true, [&] {
        const UsdAttribute length = prim.GetAttribute(TfToken("line:motion:length"));
        length.Set(1.0f, UsdTimeCode(1));
        length.Set(4.0f, UsdTimeCode(11));
    });
    frame = 8;
    follows("and at another frame");
    edit("no smear", true, [&] { motion.Set(TfToken("none")); });
    edit("lines in place of none", false, [&] { motion.Set(TfToken("lines")); });
    edit("a smear of the mesh itself", true, [&] { setMotion(box.GetPrim(), "smear"); });
    edit("one of the figure, which the mesh does not hear", false, [&] { motion.Set(TfToken("smear")); });
    edit("nothing from the mesh", true, [&] { box.GetPrim().RemoveProperty(TfToken("line:motion")); });
    edit("nothing from anyone", true, [&] { prim.RemoveProperty(TfToken("line:motion")); });
    edit("a word again", true, [&] { setMotion(prim, "smear"); });
    const VtVec3fArray before = scene.points("/Figure/Box");
    box.GetPrim().SetActive(false);
    follows("the mesh gone");
    box.GetPrim().SetActive(true);
    follows("and back");
    check(scene.points("/Figure/Box") == before, "  with the points it had");
}

// A mesh of the hand below, in the pose it is bound in: a box from one corner to another.
UsdGeomMesh addBlock(const UsdStageRefPtr& stage, const char* path, const GfVec3f& low, const GfVec3f& high)
{
    const UsdGeomMesh mesh = addBox(stage, path, 1.0f);
    VtVec3fArray points = pointsOf(stage, path);
    for (GfVec3f& point : points)
        for (size_t axis = 0; axis < 3; ++axis)
            point[axis] = point[axis] < 0.0f ? low[axis] : high[axis];
    mesh.GetPointsAttr().Set(points);
    return mesh;
}

// Binds a mesh to joints, with one weight of each for a point or one of each for all.
void bind(const UsdGeomMesh& mesh, const VtIntArray& joints, const VtFloatArray& weights, bool isRigid, int each)
{
    const UsdSkelBindingAPI binding = UsdSkelBindingAPI::Apply(mesh.GetPrim());
    binding.CreateSkeletonRel().SetTargets({SdfPath("/Figure/Skeleton")});
    binding.CreateJointIndicesPrimvar(isRigid, each).Set(joints);
    binding.CreateJointWeightsPrimvar(isRigid, each).Set(weights);
    binding.CreateGeomBindTransformAttr().Set(GfMatrix4d(1));
}

// A hand that goes 0.6 units a frame along x from frame 1 to 11, while the body it is on stands still: a glove,
// the fingers in front of it, a sleeve that follows the hand less the further back, and the body.
UsdStageRefPtr newHand()
{
    const UsdStageRefPtr stage = newStage();
    UsdSkelRoot::Define(stage, SdfPath("/Figure"));
    const SdfPath animationPath("/Figure/Skeleton/Animation");
    const VtTokenArray joints = {TfToken("Body"), TfToken("Body/Hand"), TfToken("Body/Hand/Finger")};
    const UsdSkelSkeleton skeleton = UsdSkelSkeleton::Define(stage, SdfPath("/Figure/Skeleton"));
    skeleton.CreateJointsAttr().Set(joints);
    skeleton.CreateBindTransformsAttr().Set(VtMatrix4dArray(3, GfMatrix4d(1)));
    skeleton.CreateRestTransformsAttr().Set(VtMatrix4dArray(3, GfMatrix4d(1)));
    const UsdSkelAnimation animation = UsdSkelAnimation::Define(stage, animationPath);
    animation.CreateJointsAttr().Set(joints);
    animation.CreateScalesAttr().Set(VtVec3hArray(3, GfVec3h(1)));
    animation.CreateRotationsAttr().Set(VtQuatfArray(3, GfQuatf(1)));
    const UsdAttribute translations = animation.CreateTranslationsAttr();
    translations.Set(VtVec3fArray{GfVec3f(0), GfVec3f(0), GfVec3f(0)}, UsdTimeCode(1));
    translations.Set(VtVec3fArray{GfVec3f(0), GfVec3f(6, 0, 0), GfVec3f(0)}, UsdTimeCode(11));
    UsdSkelBindingAPI::Apply(skeleton.GetPrim()).CreateAnimationSourceRel().SetTargets({animationPath});

    bind(addBlock(stage, "/Figure/Glove", GfVec3f(-1), GfVec3f(1)), {1}, {1.0f}, true, 1);
    const UsdGeomMesh fingers = addBlock(stage, "/Figure/Fingers", GfVec3f(1, -1, -1), GfVec3f(2, 1, 1));
    bind(fingers, VtIntArray(8, 0), VtFloatArray(8, 1.0f), false, 1);
    // It has an order of its own.
    UsdSkelBindingAPI(fingers.GetPrim()).CreateJointsAttr().Set(VtTokenArray{joints[2], joints[0]});
    VtIntArray both;
    VtFloatArray weights;
    for (const GfVec3f& point : pointsOf(stage, "/Figure/Glove"))
    {
        both.push_back(0);
        both.push_back(1);
        weights.push_back(point[0] < 0.0f ? 0.75f : 0.0f);
        weights.push_back(point[0] < 0.0f ? 0.25f : 1.0f);
    }
    bind(addBlock(stage, "/Figure/Sleeve", GfVec3f(-3, -1, -1), GfVec3f(-1, 1, 1)), both, weights, false, 2);
    bind(addBlock(stage, "/Figure/Body", GfVec3f(-4, -1, -1), GfVec3f(-3, 1, 1)), {0}, {1.0f}, true, 1);
    addBox(stage, "/Figure/Badge", 0.5f);

    const UsdPrim figure = stage->GetPrimAtPath(SdfPath("/Figure"));
    setMotion(figure, "smear");
    figure.CreateAttribute(TfToken("line:motion:joints"), SdfValueTypeNames->TokenArray).Set(VtTokenArray{TfToken("Hand")});
    return stage;
}

const char* const kHand[] = {"/Figure/Glove", "/Figure/Fingers", "/Figure/Sleeve", "/Figure/Body", "/Figure/Badge"};

// What follows a joint goes as one piece, whichever meshes it is in.
void testPieces()
{
    const UsdStageRefPtr stage = newHand();
    // At frame 6 the hand has come 3 units, and is from 2 to 5.
    const auto expected = [&](const char* path, const std::function<float(float)>& xOf) {
        VtVec3fArray points = pointsOf(stage, path);
        for (GfVec3f& point : points)
            point[0] = xOf(point[0]);
        return points;
    };
    // Three frames back at the rear, half a frame ahead at the front, and in between by where a point lies.
    const auto smeared = [](float x) {
        const float rear = (2.0f - x) / 3.0f;
        return x + 3.0f - 0.6f * (3.0f * rear - 0.5f * (1.0f - rear));
    };
    const auto hasPieces = [&](Scene& scene, const std::string& what) {
        check(isNear(scene.points("/Figure/Glove"), expected("/Figure/Glove", smeared), 1e-3f), "the glove " + what);
        check(isNear(scene.points("/Figure/Fingers"), expected("/Figure/Fingers", smeared), 1e-3f),
              "the fingers as part of the same hand " + what);
        // The rear of the sleeve comes 0.15 units a frame, and lags by a quarter as many frames.
        check(isNear(scene.points("/Figure/Sleeve"),
                     expected("/Figure/Sleeve", [&](float x) { return x < -2.0f ? x + 0.75f - 0.15f * 0.75f : smeared(x); }),
                     1e-3f),
              "the sleeve less towards the body " + what);
        const auto same = [](float x) { return x; };
        check(isNear(scene.points("/Figure/Body"), expected("/Figure/Body", same), 1e-4f) &&
                  isNear(scene.points("/Figure/Badge"), expected("/Figure/Badge", same), 0.0f),
              "nothing else of the figure " + what);
    };
    Scene scene(stage, 6);
    hasPieces(scene, "");
    // In any order, and however many ask.
    for (int run = 0; run < 20; ++run)
    {
        Scene many(stage, 6);
        const HdSampledDataSource::Time times[] = {0.0f, -0.5f, 0.25f, -1.0f};
        std::vector<HdSampledDataSourceHandle> sources;
        for (const char* const path : kHand)
            sources.push_back(many.pointsSource(path));
        std::vector<VtVec3fArray> found(sources.size() * 4), again = found;
        WorkParallelForN(found.size(), [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                found[i] = sources[i / 4]->GetValue(times[i % 4]).GetWithDefault<VtVec3fArray>();
        }, 1);
        for (size_t i = 0; i < again.size(); ++i)
            again[i] = scene.pointsSource(kHand[i / 4])->GetValue(times[i % 4]).GetWithDefault<VtVec3fArray>();
        if (found != again)
        {
            check(false, "the same from many threads");
            break;
        }
    }

    const UsdPrim figure = stage->GetPrimAtPath(SdfPath("/Figure"));
    const UsdAttribute joints = figure.GetAttribute(TfToken("line:motion:joints"));
    joints.Set(VtTokenArray{TfToken("Finger"), TfToken("Hand"), TfToken("Hand")});
    scene.update();
    const VtVec3fArray both = scene.points("/Figure/Fingers");
    // The front of the hand and the front of the finger, each half a frame ahead: not a whole one.
    float front = 0.0f;
    for (const GfVec3f& point : both)
        front = std::max(front, point[0]);
    check(std::abs(front - 5.3f) < 1e-3f, "a joint below another one that is named does not go twice as far");
    joints.Set(VtTokenArray{TfToken("Han")});
    scene.update();
    check(isNear(scene.points("/Figure/Glove"), expected("/Figure/Glove", [](float x) { return x + 3.0f; }), 1e-3f),
          "nothing for a joint that is not there");
    joints.Set(VtTokenArray{TfToken("Hand")});
    scene.update();
    hasPieces(scene, "again");
    const UsdAttribute threshold = setNumber(figure, "line:motion:smearThreshold", 0.61f);
    scene.update();
    check(isNear(scene.points("/Figure/Glove"), expected("/Figure/Glove", [](float x) { return x + 3.0f; }), 1e-3f),
          "nor for one that is too slow");
    threshold.Set(0.0f);

    // A part that goes by itself is no part of the piece: the front is at the glove's own then.
    setMotion(stage->GetPrimAtPath(SdfPath("/Figure/Fingers")), "none");
    scene.update();
    front = 0.0f;
    for (const GfVec3f& point : scene.points("/Figure/Glove"))
        front = std::max(front, point[0]);
    check(std::abs(front - 4.3f) < 1e-3f, "a part that says otherwise is not in the piece");
}

// A piece is of several meshes. What changes one of them makes all of them new, and nothing else does.
void testPieceChanges()
{
    const UsdStageRefPtr stage = newHand();
    const UsdPrim figure = stage->GetPrimAtPath(SdfPath("/Figure"));
    const UsdGeomMesh glove(stage->GetPrimAtPath(SdfPath("/Figure/Glove")));
    const UsdGeomMesh fingers(stage->GetPrimAtPath(SdfPath("/Figure/Fingers")));
    double frame = 6;
    Scene scene(stage, frame);
    const auto follows = [&](const std::string& what) {
        scene.setFrame(frame);
        Scene fresh(stage, frame);
        bool isSame = true;
        for (const char* const path : kHand)
            isSame = isSame && scene.points(path) == fresh.points(path) && scene.extent(path) == fresh.extent(path);
        check(isSame, what);
    };
    // An edit on one mesh, and whether another one has other points then.
    const auto edit = [&](const std::string& what, const char* other, bool goes, const std::function<void()>& change) {
        const VtVec3fArray before = scene.points(other);
        const int news = scene.news(other);
        change();
        follows(what);
        check((scene.points(other) != before) == goes && (goes || scene.news(other) == news),
              std::string(goes ? "  goes for " : "  does not go for ") + other);
    };
    follows("a start");
    const VtVec3fArray first = scene.points("/Figure/Glove");
    for (const double next : {9.0, 20.0, 6.0})
    {
        frame = next;
        follows("frame " + std::to_string(int(next)));
    }
    check(scene.points("/Figure/Glove") == first, "there and back");

    const auto stretch = [](const UsdGeomMesh& mesh, float by) {
        VtVec3fArray points;
        mesh.GetPointsAttr().Get(&points);
        for (GfVec3f& point : points)
            point[0] *= by;
        mesh.GetPointsAttr().Set(points);
    };
    edit("longer fingers", "/Figure/Glove", true, [&] { stretch(fingers, 1.5f); });
    // Twice before anyone asks, and only one of them asks in between.
    stretch(fingers, 1.1f);
    scene.update();
    scene.points("/Figure/Fingers");
    edit("and longer again", "/Figure/Glove", true, [&] { stretch(fingers, 1.1f); });
    edit("a longer body", "/Figure/Glove", false,
         [&] { stretch(UsdGeomMesh(stage->GetPrimAtPath(SdfPath("/Figure/Body"))), 1.5f); });
    edit("a wider sleeve, which follows less than the glove", "/Figure/Body", false,
         [&] { stretch(UsdGeomMesh(stage->GetPrimAtPath(SdfPath("/Figure/Sleeve"))), 1.2f); });
    edit("fingers bound to the body", "/Figure/Glove", true, [&] {
        UsdSkelBindingAPI(fingers.GetPrim()).GetJointIndicesPrimvar().Set(VtIntArray(8, 1));
    });
    edit("and to the hand", "/Figure/Glove", true, [&] {
        UsdSkelBindingAPI(fingers.GetPrim()).GetJointIndicesPrimvar().Set(VtIntArray(8, 0));
    });
    edit("no fingers", "/Figure/Glove", true, [&] { fingers.GetPrim().SetActive(false); });
    edit("fingers", "/Figure/Glove", true, [&] { fingers.GetPrim().SetActive(true); });
    edit("a ring that sticks out", "/Figure/Glove", true, [&] {
        bind(addBlock(stage, "/Figure/Ring", GfVec3f(4, -1, -1), GfVec3f(5, 1, 1)), {2}, {1.0f}, true, 1);
    });
    edit("a word of the fingers", "/Figure/Glove", true, [&] {
        stage->GetPrimAtPath(SdfPath("/Figure/Ring")).SetActive(false);
        setMotion(fingers.GetPrim(), "none");
    });
    edit("and none", "/Figure/Glove", true, [&] { fingers.GetPrim().RemoveProperty(TfToken("line:motion")); });
    edit("a name of the skeleton's", "/Figure/Glove", true, [&] {
        UsdSkelSkeleton(stage->GetPrimAtPath(SdfPath("/Figure/Skeleton")))
            .GetJointsAttr()
            .Set(VtTokenArray{TfToken("Body"), TfToken("Body/Paw"), TfToken("Body/Hand/Finger")});
    });
    // It may change with the frame when there is a smear, and by which joint.
    figure.GetAttribute(TfToken("line:motion")).Set(TfToken("smear"), UsdTimeCode(1));
    figure.GetAttribute(TfToken("line:motion")).Set(TfToken("none"), UsdTimeCode(8));
    follows("a frame with a smear");
    frame = 9;
    follows("one without");
    frame = 7;
    follows("and back");
    stretch(glove, 1.3f);
    follows("an edit after that");
}

// What else a mesh has says where the long shape is, or is left out.
void testShape()
{
    const UsdStageRefPtr stage = newStage();
    UsdGeomMesh box = addBox(stage, "/Box", 1.0f);
    slide(box);
    setMotion(box.GetPrim(), "smear");
    box.CreateNormalsAttr().Set(VtVec3fArray(8, GfVec3f(0, 0, 1)));
    box.SetNormalsInterpolation(UsdGeomTokens->vertex);
    box.CreateVelocitiesAttr().Set(VtVec3fArray(8, GfVec3f(1, 0, 0)));
    box.CreateAccelerationsAttr().Set(VtVec3fArray(8, GfVec3f(0)));
    box.CreateExtentAttr().Set(VtVec3fArray{GfVec3f(-1, -1.5f, -1), GfVec3f(1)});
    const auto hasShort = [](Scene& scene, bool is) {
        for (const TfToken& name : {HdTokens->normals, HdTokens->velocities, HdTokens->accelerations})
            if (scene.has("/Box", name) != is)
                return false;
        return true;
    };
    const GfRange3d authored(GfVec3d(-1, -1.5, -1), GfVec3d(1));
    Scene scene(stage, 20);
    check(hasShort(scene, true) && scene.extent("/Box") == authored, "a mesh that stands has what the file says");
    scene.setFrame(6);
    const GfRange3d grown = scene.extent("/Box");
    check(std::abs(grown.GetMin()[0] + 1.0 + 1.8 * kCorner) < 1e-4 && std::abs(grown.GetMax()[0] - 1.0 - 0.3 * kCorner) < 1e-4,
          "one that is smeared is in a longer box");
    check(grown.GetMin()[1] == -1.5 && grown.GetMax()[1] == 1.0, "with the room that the file leaves");
    check(hasShort(scene, false), "and has no normals and no speeds of the short shape");
    check(scene.has("/Box", HdTokens->points), "but points");
    scene.setFrame(20);
    check(hasShort(scene, true) && scene.extent("/Box") == authored, "and has them again when it stands");
    scene.setFrame(6);
    scene.extent("/Box");
    hasShort(scene, false);
    box.GetPrim().GetAttribute(TfToken("line:motion")).Set(TfToken("none"));
    scene.update();
    check(hasShort(scene, true) && scene.extent("/Box") == authored, "or when nothing asks for a smear");
}

// What a renderer has of a mesh may live longer than the filter: Hydra throws such things away on a thread of its
// own. They must not be what keeps the scenes before the filter alive, or those go down on that thread, while the
// stage or the whole program does on another.
void testOutlived()
{
    const UsdStageRefPtr stage = newStage();
    slide(addBox(stage, "/Box", 1.0f));
    setMotion(stage->GetPrimAtPath(SdfPath("/Box")), "smear");
    addPosed(stage);
    setMotion(stage->GetPrimAtPath(SdfPath("/Posed")), "smear");
    for (const char* const path : {"/Box", "/Posed/Box"})
    {
        HdSceneIndexBasePtr before, filter;
        std::vector<HdDataSourceBaseHandle> kept;
        {
            UsdImagingCreateSceneIndicesInfo info;
            info.stage = stage;
            const UsdImagingSceneIndices indices = UsdImagingCreateSceneIndices(info);
            indices.stageSceneIndex->SetTime(UsdTimeCode(6));
            const HdSceneIndexBaseRefPtr scene = HdSceneIndexPluginRegistry::GetInstance().AppendSceneIndicesForRenderer(
                "No renderer of this name", indices.finalSceneIndex, "smear_test", std::string());
            before = indices.finalSceneIndex;
            filter = scene;
            const HdContainerDataSourceHandle prim = scene->GetPrim(SdfPath(path)).dataSource;
            const HdPrimvarsSchema primvars = HdPrimvarsSchema::GetFromParent(prim);
            const HdPrimvarSchema points = primvars.GetPrimvar(HdTokens->points);
            const HdSampledDataSourceHandle value = points.GetPrimvarValue();
            const VtVec3fArray smeared = value ? value->GetValue(0.0f).GetWithDefault<VtVec3fArray>() : VtVec3fArray();
            check(smeared.size() == 8 && !isNear(smeared, pointsOf(stage, path), 1e-3f), std::string(path) + " is smeared");
            const HdExtentSchema extent = HdExtentSchema::GetFromParent(prim);
            kept = {prim, primvars.GetContainer(), points.GetContainer(), value, extent.GetMin(), extent.GetMax()};
        }
        check(!filter, std::string("the filter is gone while something of ") + path + " is kept");
        check(!before, "and so are the scenes before it");
    }
}

Result render(Viewport& viewport, double frame)
{
    viewport.setFrame(frame);
    return viewport.render();
}

bool isLine(const Result& result, double x, double y)
{
    // 20 pixels a unit, around the middle of the picture.
    const int column = int(std::lround(100.0 + 20.0 * x)), row = int(std::lround(100.0 + 20.0 * y));
    float sum = 0.0f;
    for (int i = column - 2; i <= column + 1; ++i)
        sum += result.color[at(i, row) * 4 + 3];
    return sum > 0.8f;
}

// A box that is smeared until frame 8, and one with motion lines.
UsdStageRefPtr pictured()
{
    const UsdStageRefPtr stage = newStage();
    const UsdGeomMesh box = addBox(stage, "/Box", 1.0f);
    slide(box);
    const UsdAttribute motion = setMotion(box.GetPrim(), "smear");
    motion.Set(TfToken("smear"), UsdTimeCode(1));
    motion.Set(TfToken("none"), UsdTimeCode(8));
    const UsdGeomMesh other = addBox(stage, "/Other", 0.5f);
    slide(other, 2.5);
    setMotion(other.GetPrim(), "none");
    return stage;
}

const double kFrames[] = {6.0, 9.0};

// What a run without the filter draws, kept for the next test.
void testWithout(const std::string& file)
{
    Viewport viewport(pictured(), SdfPath("/Camera"));
    std::ofstream out(file, std::ios::binary);
    for (const double frame : kFrames)
    {
        const Result result = render(viewport, frame);
        check(result.linePixels() > 0, "lines");
        check(isLine(result, -3.0 + 0.6 * (frame - 1.0) - 1.0, 0.0), "of the box as it is");
        out.write(reinterpret_cast<const char*>(result.color.data()), std::streamsize(result.color.size() * sizeof(float)));
    }
    check(bool(out), "writes " + file);
}

// What usdcc Line draws of a smear.
void testPicture(const std::string& file)
{
    const UsdStageRefPtr stage = pictured();
    Viewport viewport(stage, SdfPath("/Camera"));
    std::vector<std::vector<float>> without;
    std::ifstream in(file, std::ios::binary);
    for (size_t i = 0; i < 2; ++i)
    {
        without.emplace_back(size_t(kSize) * kSize * 4);
        in.read(reinterpret_cast<char*>(without.back().data()), std::streamsize(without.back().size() * sizeof(float)));
    }
    check(bool(in), "reads " + file);
    const Result smeared = render(viewport, kFrames[0]);
    check(smeared.color != without[0], "a smear is another picture");
    check(render(viewport, kFrames[1]).color == without[1], "a frame with none is that of a run without the filter");
    check(render(viewport, kFrames[0]).color == smeared.color, "and back");
    // The box is at 0 at frame 6.
    check(isLine(smeared, -1.0 - 1.8 * kCorner, 0.0) && isLine(smeared, 1.0 + 0.3 * kCorner, 0.0), "lines on the long shape");
    check(!isLine(smeared, -1.0, 0.0) && !isLine(smeared, 1.0, 0.0), "and none on the short one");
}

// One effect for a prim.
void testStats()
{
    const UsdStageRefPtr stage = pictured();
    Viewport viewport(stage, SdfPath("/Camera"));
    const UsdPrim other = stage->GetPrimAtPath(SdfPath("/Other"));
    const Result smeared = render(viewport, 6);
    check(smeared.motionLines == 0 && smeared.multiples == 0, "a smear has no lines and no multiples");
    for (const char* const kind : {"lines", "multiples"})
    {
        const std::string what = std::string("with ") + kind + " in the settings";
        viewport.set("line:motion", VtValue(TfToken(kind)));
        const Result set = render(viewport, 6);
        check(set.motionLines == 0 && set.multiples == 0 && set.color == smeared.color, "nor " + what);
        other.GetAttribute(TfToken("line:motion")).Set(TfToken(kind));
        const Result both = render(viewport, 6);
        check(both.motionLines + both.multiples > 0, "but another prim does");
        other.GetAttribute(TfToken("line:motion")).Set(TfToken("none"));
    }
    // As a setting it asks for nothing.
    stage->GetPrimAtPath(SdfPath("/Box")).RemoveProperty(TfToken("line:motion"));
    stage->GetPrimAtPath(SdfPath("/Other")).RemoveProperty(TfToken("line:motion"));
    viewport.set("line:motion", VtValue(TfToken("none")));
    const Result none = render(viewport, 6);
    viewport.set("line:motion", VtValue(TfToken("smear")));
    const Result setting = render(viewport, 6);
    check(setting.color == none.color && setting.motionLines == 0 && setting.multiples == 0, "as a setting it is none");
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: smear_test case [method] [file]\n");
        return 2;
    }
    const std::string name = argv[1];
    if (argc > 2)
        method = argv[2];
    if (name == "points")
        testPoints();
    else if (name == "still")
        testStill();
    else if (name == "skeleton")
        testSkeleton();
    else if (name == "changes")
        testChanges();
    else if (name == "pieces")
        testPieces();
    else if (name == "piece_changes")
        testPieceChanges();
    else if (name == "shape")
        testShape();
    else if (name == "outlived")
        testOutlived();
    else if (name == "stats")
        testStats();
    else if (name == "without" && argc > 3)
        testWithout(argv[3]);
    else if (name == "picture" && argc > 3)
        testPicture(argv[3]);
    else
        check(false, "knows the case " + name);
    return failures ? 1 : 0;
}
