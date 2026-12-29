// Smear frames: what moves fast is drawn long. A Hydra scene index filter for every renderer gives the meshes
// below a prim that says line:motion = "smear" other points, before any render delegate sees them, so one that
// shades surfaces and one that draws lines get the same shape. docs/smear-filter.md has the plan.
#include "smear/figures.h"
#include "smear/smear.h"

#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/imaging/hd/extComputationPrimvarsSchema.h>
#include <pxr/imaging/hd/extentSchema.h>
#include <pxr/imaging/hd/filteringSceneIndex.h>
#include <pxr/imaging/hd/meshSchema.h>
#include <pxr/imaging/hd/overlayContainerDataSource.h>
#include <pxr/imaging/hd/primvarSchema.h>
#include <pxr/imaging/hd/primvarsSchema.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/imaging/hd/sceneIndexPlugin.h>
#include <pxr/imaging/hd/sceneIndexPluginRegistry.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hd/xformSchema.h>
#include <pxr/imaging/hdsi/extComputationPrimvarPruningSceneIndex.h>

#include <algorithm>
#include <memory>
#include <set>
#include <unordered_set>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

using Time = HdSampledDataSource::Time;
using FiguresPtr = std::shared_ptr<UsdccSmear_Figures>;

HdSampledDataSourceHandle primvarOf(HdContainerDataSourceHandle const& prim, TfToken const& name)
{
    return HdPrimvarsSchema::GetFromParent(prim).GetPrimvar(name).GetPrimvarValue();
}

// The times of the points and those of the transform: a mesh that only its transform moves bends in the shutter
// now. The meshes that share a piece with it are not asked: they move as it does.
bool timesOf(HdContainerDataSourceHandle const& prim, Time start, Time end, std::vector<Time>* times)
{
    const std::vector<HdSampledDataSourceHandle> sources = {primvarOf(prim, HdTokens->points),
                                                            HdXformSchema::GetFromParent(prim).GetMatrix()};
    return HdGetMergedContributingSampleTimesForInterval(sources.size(), sources.data(), start, end, times);
}

// The points of a mesh as a smear frame has them. They are worked out when a renderer asks for them.
class SmearedPoints final : public HdSampledDataSource
{
public:
    HD_DECLARE_DATASOURCE(SmearedPoints);

    VtValue GetValue(Time shutterOffset) override
    {
        if (const std::optional<UsdccSmear_Points> smeared = _figures->pointsOf(_path, shutterOffset))
            return VtValue(smeared->points);
        HdSampledDataSourceHandle const points = primvarOf(_prim, HdTokens->points);
        return points ? points->GetValue(shutterOffset) : VtValue();
    }

    bool GetContributingSampleTimesForInterval(Time start, Time end, std::vector<Time>* times) override
    {
        return timesOf(_prim, start, end, times);
    }

private:
    SmearedPoints(HdContainerDataSourceHandle const& prim, SdfPath const& path, FiguresPtr const& figures)
        : _prim(prim), _path(path), _figures(figures)
    {
    }

    HdContainerDataSourceHandle _prim;
    SdfPath _path;
    FiguresPtr _figures;
};

// One end of the box around a mesh, as far as the smeared points reach. That of the file stays in it: it may leave
// room for what a renderer does to the surface.
class SmearedCorner final : public HdTypedSampledDataSource<GfVec3d>
{
public:
    HD_DECLARE_DATASOURCE(SmearedCorner);

    VtValue GetValue(Time shutterOffset) override { return VtValue(GetTypedValue(shutterOffset)); }

    GfVec3d GetTypedValue(Time shutterOffset) override
    {
        GfVec3d corner = _corner->GetTypedValue(shutterOffset);
        const std::optional<UsdccSmear_Points> smeared = _figures->pointsOf(_path, shutterOffset);
        if (smeared && smeared->isMoved)
            for (GfVec3f const& point : smeared->points.AsConst())
                for (size_t axis = 0; axis < 3; ++axis)
                    corner[axis] = _isMost ? std::max(corner[axis], double(point[axis]))
                                           : std::min(corner[axis], double(point[axis]));
        return corner;
    }

    bool GetContributingSampleTimesForInterval(Time start, Time end, std::vector<Time>* times) override
    {
        return timesOf(_prim, start, end, times);
    }

private:
    SmearedCorner(HdContainerDataSourceHandle const& prim, SdfPath const& path, FiguresPtr const& figures,
                  HdVec3dDataSourceHandle const& corner, bool isMost)
        : _prim(prim), _path(path), _figures(figures), _corner(corner), _isMost(isMost)
    {
    }

    HdContainerDataSourceHandle _prim;
    SdfPath _path;
    FiguresPtr _figures;
    HdVec3dDataSourceHandle _corner;
    bool _isMost;
};

// What a mesh has for the short shape alone. Every renderer works out normals from the faces where it has none.
bool isOfTheShortShape(TfToken const& primvar)
{
    return primvar == HdTokens->normals || primvar == HdTokens->velocities || primvar == HdTokens->accelerations;
}

// The primvars of a smeared mesh.
class SmearedPrimvars final : public HdContainerDataSource
{
public:
    HD_DECLARE_DATASOURCE(SmearedPrimvars);

    TfTokenVector GetNames() override
    {
        const TfTokenVector given = _primvars->GetNames();
        const bool isLeftOut = std::any_of(given.begin(), given.end(), isOfTheShortShape) && _IsMoved();
        // Each once: a mesh that has points of its own and computed ones has that name twice, and Storm would write
        // a shader with both.
        TfTokenVector names;
        for (TfToken const& name : given)
            if (!(isLeftOut && isOfTheShortShape(name)) && std::find(names.begin(), names.end(), name) == names.end())
                names.push_back(name);
        return names;
    }

    HdDataSourceBaseHandle Get(TfToken const& name) override
    {
        HdDataSourceBaseHandle const primvar = _primvars->Get(name);
        if (primvar && isOfTheShortShape(name))
            return _IsMoved() ? nullptr : primvar;
        HdContainerDataSourceHandle const points =
            name == HdTokens->points ? HdContainerDataSource::Cast(primvar) : nullptr;
        if (!points)
            return primvar;
        return HdOverlayContainerDataSource::New(
            HdRetainedContainerDataSource::New(HdPrimvarSchemaTokens->primvarValue,
                                               SmearedPoints::New(_prim, _path, _figures)),
            points);
    }

private:
    SmearedPrimvars(HdContainerDataSourceHandle const& prim, HdContainerDataSourceHandle const& primvars,
                    SdfPath const& path, FiguresPtr const& figures)
        : _prim(prim), _primvars(primvars), _path(path), _figures(figures)
    {
    }

    // At the frame: where the mesh stands still it has all that the file says.
    bool _IsMoved() const
    {
        const std::optional<UsdccSmear_Points> smeared = _figures->pointsOf(_path, 0.0f);
        return smeared && smeared->isMoved;
    }

    HdContainerDataSourceHandle _prim, _primvars;
    SdfPath _path;
    FiguresPtr _figures;
};

// A mesh. Scene indices downstream keep a prim's container across edits and frames, so this one is the same
// whether the mesh is smeared or not, and looks each time it is asked: a mesh that is not smeared now is the
// one that came in, name by name.
class MeshDataSource final : public HdContainerDataSource
{
public:
    HD_DECLARE_DATASOURCE(MeshDataSource);

    TfTokenVector GetNames() override
    {
        HdContainerDataSourceHandle const posed = _Posed();
        return posed ? posed->GetNames() : _prim->GetNames();
    }

    HdDataSourceBaseHandle Get(TfToken const& name) override
    {
        HdContainerDataSourceHandle const posed = _Posed();
        if (!posed)
            return _prim->Get(name);
        if (name == HdPrimvarsSchemaTokens->primvars)
        {
            HdContainerDataSourceHandle const primvars = HdContainerDataSource::Cast(posed->Get(name));
            return primvars ? HdDataSourceBaseHandle(SmearedPrimvars::New(posed, primvars, _path, _figures)) : nullptr;
        }
        if (name == HdExtentSchemaTokens->extent)
        {
            const HdExtentSchema extent = HdExtentSchema::GetFromParent(posed);
            if (extent && extent.GetMin() && extent.GetMax())
                return HdRetainedContainerDataSource::New(
                    HdExtentSchemaTokens->min, SmearedCorner::New(posed, _path, _figures, extent.GetMin(), false),
                    HdExtentSchemaTokens->max, SmearedCorner::New(posed, _path, _figures, extent.GetMax(), true));
        }
        return posed->Get(name);
    }

private:
    MeshDataSource(HdContainerDataSourceHandle const& prim, SdfPath const& path, FiguresPtr const& figures)
        : _prim(prim), _path(path), _figures(figures)
    {
    }

    // The mesh with points of its own, if it is to be smeared.
    HdContainerDataSourceHandle _Posed() const
    {
        return _figures->isSmeared(_path) ? _figures->posed(_path, _prim) : nullptr;
    }

    HdContainerDataSourceHandle _prim;
    SdfPath _path;
    FiguresPtr _figures;
};

// The scene before the filter for a scene index whose data sources keep their scene alive, as those of Hydra's
// own that works out computed points do. This is what they keep alive then. It keeps nothing alive itself, so
// whoever lets go of it last takes down this and no more.
class BorrowedScene;
TF_DECLARE_REF_PTRS(BorrowedScene);

class BorrowedScene final : public HdSceneIndexBase
{
public:
    static BorrowedSceneRefPtr New(HdSceneIndexBasePtr const& scene) { return TfCreateRefPtr(new BorrowedScene(scene)); }

    // Nothing once the scene is gone.
    HdSceneIndexPrim GetPrim(SdfPath const& path) const override
    {
        HdSceneIndexBase const* const scene = get_pointer(_scene);
        return scene ? scene->GetPrim(path) : HdSceneIndexPrim();
    }

    SdfPathVector GetChildPrimPaths(SdfPath const& path) const override
    {
        HdSceneIndexBase const* const scene = get_pointer(_scene);
        return scene ? scene->GetChildPrimPaths(path) : SdfPathVector();
    }

    // What the scene tells, passed on by the filter. This does not listen to the scene itself: it may be thrown
    // away on any thread, also while the scene tells of something.
    void added(HdSceneIndexObserver::AddedPrimEntries const& entries) { _SendPrimsAdded(entries); }
    void removed(HdSceneIndexObserver::RemovedPrimEntries const& entries) { _SendPrimsRemoved(entries); }
    void dirtied(HdSceneIndexObserver::DirtiedPrimEntries const& entries) { _SendPrimsDirtied(entries); }

private:
    explicit BorrowedScene(HdSceneIndexBasePtr const& scene) : _scene(scene) {}

    HdSceneIndexBasePtr const _scene;
};

class SmearSceneIndex;
TF_DECLARE_REF_PTRS(SmearSceneIndex);

class SmearSceneIndex final : public HdSingleInputFilteringSceneIndexBase
{
public:
    static SmearSceneIndexRefPtr New(HdSceneIndexBaseRefPtr const& input)
    {
        return TfCreateRefPtr(new SmearSceneIndex(input));
    }

    HdSceneIndexPrim GetPrim(SdfPath const& path) const override
    {
        HdSceneIndexPrim prim = _GetInputSceneIndex()->GetPrim(path);
        if (prim.primType == HdPrimTypeTokens->mesh && prim.dataSource)
            prim.dataSource = MeshDataSource::New(prim.dataSource, path, _figures);
        return prim;
    }

    SdfPathVector GetChildPrimPaths(SdfPath const& path) const override
    {
        return _GetInputSceneIndex()->GetChildPrimPaths(path);
    }

protected:
    void _PrimsAdded(HdSceneIndexBase const&, HdSceneIndexObserver::AddedPrimEntries const& entries) override
    {
        _borrowed->added(entries);
        Dirtied dirtied;
        for (HdSceneIndexObserver::AddedPrimEntry const& entry : entries)
            _Tell(_Add(entry.primPath, entry.primType), true, &dirtied);
        _SendPrimsAdded(entries);
        if (dirtied.entries.empty() && dirtied.sharing.empty())
            return;
        // What comes may speak for meshes that were there before, or share a piece with them. Those that came with
        // it are read anyway.
        std::unordered_set<SdfPath, SdfPath::Hash> added;
        for (HdSceneIndexObserver::AddedPrimEntry const& entry : entries)
            added.insert(entry.primPath);
        _Send(&dirtied, &added);
    }

    void _PrimsRemoved(HdSceneIndexBase const&, HdSceneIndexObserver::RemovedPrimEntries const& entries) override
    {
        _borrowed->removed(entries);
        Dirtied dirtied;
        for (HdSceneIndexObserver::RemovedPrimEntry const& entry : entries)
            _Tell(_figures->forget(entry.primPath), false, &dirtied);
        _SendPrimsRemoved(entries);
        // Not what is gone itself.
        for (HdSceneIndexObserver::RemovedPrimEntry const& entry : entries)
            for (auto mesh = dirtied.sharing.lower_bound(entry.primPath);
                 mesh != dirtied.sharing.end() && mesh->HasPrefix(entry.primPath);)
                mesh = dirtied.sharing.erase(mesh);
        _Send(&dirtied);
    }

    // The points of a smeared mesh depend on more than the points that came in, and some of it is on other prims.
    // What they depend on is passed on as a change of the points. See "What the points depend on" in
    // docs/smear-filter.md.
    void _PrimsDirtied(HdSceneIndexBase const&, HdSceneIndexObserver::DirtiedPrimEntries const& entries) override
    {
        static const HdDataSourceLocator says(UsdccSmearTokens->lineSmear);
        static const HdDataSourceLocatorSet numbers{says.Append(UsdccSmearTokens->length),
                                                    says.Append(UsdccSmearTokens->lead),
                                                    says.Append(UsdccSmearTokens->threshold)};
        // Where the mesh is, with all above it, its points, and what says where its surface looks.
        static const HdDataSourceLocatorSet shape{
            HdXformSchema::GetDefaultLocator(), HdMeshSchema::GetTopologyLocator(),
            HdPrimvarsSchema::GetPointsLocator(), HdPrimvarsSchema::GetNormalsLocator(),
            HdExtComputationPrimvarsSchema::GetDefaultLocator()};
        // Which joints it follows, and how much each of its points does. Other faces come with other points.
        static const HdDataSourceLocatorSet binding{
            HdDataSourceLocator(TfToken("skelBinding")), HdMeshSchema::GetTopologyLocator(),
            HdPrimvarsSchema::GetDefaultLocator().Append(TfToken("skel:jointIndices")),
            HdPrimvarsSchema::GetDefaultLocator().Append(TfToken("skel:jointWeights"))};
        const auto speaks = [](HdSceneIndexObserver::DirtiedPrimEntry const& entry) {
            return entry.dirtyLocators.Intersects(says);
        };
        _borrowed->dirtied(entries);
        if (!_figures->any() && std::none_of(entries.begin(), entries.end(), speaks))
        {
            _SendPrimsDirtied(entries);
            return;
        }
        Dirtied dirtied;
        dirtied.entries.reserve(entries.size());
        for (HdSceneIndexObserver::DirtiedPrimEntry const& entry : entries)
        {
            if (speaks(entry))
                // The meshes that go by this prim: smeared from now on, no longer, or by other numbers.
                _Tell(_figures->say(entry.primPath, UsdccSmear_SaidBy(_GetInputSceneIndex()->GetPrim(entry.primPath).dataSource)),
                      entry.dirtyLocators.Intersects(numbers), &dirtied);
            const bool isBinding = entry.dirtyLocators.Intersects(binding);
            const bool isChange = isBinding || entry.dirtyLocators.Intersects(shape);
            if (isChange)
                _Tell(_figures->change(entry.primPath, isBinding), false, &dirtied);
            if (!_figures->isSmeared(entry.primPath))
            {
                dirtied.entries.push_back(entry);
                continue;
            }
            // A skeleton's points are worked out here, and are points like any other after that. An instanced mesh
            // keeps its computation, so that is passed on too.
            HdDataSourceLocatorSet locators = entry.dirtyLocators;
            locators.insert(entry.dirtyLocators.ReplacePrefix(HdExtComputationPrimvarsSchema::GetDefaultLocator(),
                                                              HdPrimvarsSchema::GetDefaultLocator()));
            if (isChange || entry.dirtyLocators.Intersects(HdExtentSchema::GetDefaultLocator()))
                locators.insert(_OfTheShape());
            dirtied.entries.emplace_back(entry.primPath, locators);
            if (isChange)
                dirtied.told.insert(entry.primPath);
        }
        _Send(&dirtied);
    }

private:
    // What to tell those downstream.
    struct Dirtied
    {
        HdSceneIndexObserver::DirtiedPrimEntries entries;
        std::unordered_set<SdfPath, SdfPath::Hash> told;  // of a new shape
        std::set<SdfPath> sharing;                        // meshes that have one too, by a piece they share
    };

    explicit SmearSceneIndex(HdSceneIndexBaseRefPtr const& input)
        : HdSingleInputFilteringSceneIndexBase(input), _borrowed(BorrowedScene::New(input)),
          _computed(HdSiExtComputationPrimvarPruningSceneIndex::New(_borrowed)),
          _figures(std::make_shared<UsdccSmear_Figures>(input, _computed))
    {
        // A scene that is there already tells of nothing.
        SdfPathVector open{SdfPath::AbsoluteRootPath()};
        while (!open.empty())
        {
            const SdfPath path = open.back();
            open.pop_back();
            _Add(path, input->GetPrim(path).primType);
            for (SdfPath const& child : input->GetChildPrimPaths(path))
                open.push_back(child);
        }
    }

    UsdccSmear_News _Add(SdfPath const& path, TfToken const& type)
    {
        return _figures->add(path, type == HdPrimTypeTokens->mesh,
                             UsdccSmear_SaidBy(_GetInputSceneIndex()->GetPrim(path).dataSource));
    }

    // All that a smear changes about a mesh.
    static HdDataSourceLocatorSet const& _OfTheShape()
    {
        static const HdDataSourceLocatorSet locators{
            HdPrimvarsSchema::GetPointsLocator(), HdPrimvarsSchema::GetNormalsLocator(),
            HdPrimvarsSchema::GetDefaultLocator().Append(HdTokens->velocities),
            HdPrimvarsSchema::GetDefaultLocator().Append(HdTokens->accelerations), HdExtentSchema::GetDefaultLocator()};
        return locators;
    }

    void _Tell(UsdccSmear_News const& news, bool hasOtherNumbers, Dirtied* dirtied) const
    {
        for (UsdccSmear_News::Heard const& mesh : news.heard)
        {
            if (mesh.was == mesh.is && !news.hasOtherJoints && !hasOtherNumbers)
                continue;
            HdDataSourceLocatorSet locators = _OfTheShape();
            // One that a skeleton poses has its points among its primvars while it is smeared, and from a
            // computation while it is not.
            if (mesh.was != mesh.is &&
                HdExtComputationPrimvarsSchema::GetFromParent(_GetInputSceneIndex()->GetPrim(mesh.mesh).dataSource))
            {
                locators.insert(HdPrimvarsSchema::GetDefaultLocator());
                locators.insert(HdExtComputationPrimvarsSchema::GetDefaultLocator());
            }
            dirtied->entries.emplace_back(mesh.mesh, locators);
            dirtied->told.insert(mesh.mesh);
        }
        dirtied->sharing.insert(news.sharing.begin(), news.sharing.end());
    }

    // `known`: what is read anyway.
    void _Send(Dirtied* dirtied, std::unordered_set<SdfPath, SdfPath::Hash> const* known = nullptr)
    {
        for (SdfPath const& mesh : dirtied->sharing)
        {
            _figures->renew(mesh);
            if (dirtied->told.count(mesh) == 0 && _figures->isSmeared(mesh))
                dirtied->entries.emplace_back(mesh, _OfTheShape());
        }
        if (known)
        {
            HdSceneIndexObserver::DirtiedPrimEntries& entries = dirtied->entries;
            entries.erase(std::remove_if(entries.begin(), entries.end(),
                                         [&](auto const& entry) { return known->count(entry.primPath) != 0; }),
                          entries.end());
        }
        if (!dirtied->entries.empty())
            _SendPrimsDirtied(dirtied->entries);
    }

    // The scene with the points worked out that a skeleton or blend shapes compute. Kept here and not by the
    // figures: the data sources share those, and may be the last to let go of them.
    BorrowedSceneRefPtr _borrowed;
    HdSceneIndexBaseRefPtr _computed;
    FiguresPtr _figures;
};

}  // namespace

class UsdccSmear_SceneIndexPlugin final : public HdSceneIndexPlugin
{
public:
    UsdccSmear_SceneIndexPlugin() = default;

protected:
    HdSceneIndexBaseRefPtr _AppendSceneIndex(HdSceneIndexBaseRefPtr const& inputScene,
                                             HdContainerDataSourceHandle const&) override
    {
        return SmearSceneIndex::New(inputScene);
    }
};

TF_REGISTRY_FUNCTION(TfType)
{
    HdSceneIndexPluginRegistry::Define<UsdccSmear_SceneIndexPlugin>();
}

TF_REGISTRY_FUNCTION(HdSceneIndexPlugin)
{
    // For every renderer: that is what the empty name stands for. Before the filters that a renderer brings
    // itself, which are in phase 0 and later, so that each of them sees the long mesh.
    const HdSceneIndexPluginRegistry::InsertionPhase insertionPhase = -1;
    HdSceneIndexPluginRegistry::GetInstance().RegisterSceneIndexForRenderer(
        std::string(), TfToken("UsdccSmear_SceneIndexPlugin"), nullptr, insertionPhase,
        HdSceneIndexPluginRegistry::InsertionOrderAtStart);
}

PXR_NAMESPACE_CLOSE_SCOPE
