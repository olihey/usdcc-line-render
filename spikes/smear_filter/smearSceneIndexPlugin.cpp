// Spike: a smear frame as a Hydra scene index filter. It gives the meshes that ask for it other points, before
// any render delegate sees them, so one that shades surfaces and one that draws lines get the same shape.

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/tf/staticTokens.h>
#include <pxr/base/vt/array.h>
#include <pxr/imaging/hd/extComputationPrimvarsSchema.h>
#include <pxr/imaging/hd/filteringSceneIndex.h>
#include <pxr/imaging/hd/meshSchema.h>
#include <pxr/imaging/hd/meshTopologySchema.h>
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
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <tuple>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

// Constant primvars on a prim, which all meshes below it get too.
TF_DEFINE_PRIVATE_TOKENS(_tokens,
    ((length, "smear:length"))        // frames that the rear lags behind; 0 is no smear
    ((lead, "smear:lead"))            // frames that the front runs ahead
    ((threshold, "smear:threshold"))  // units of the scene a frame; what is slower stays as it is
    ((smearJoints, "smear:joints"))   // joints of the skeleton: what follows them is smeared, each as one piece
    ((jointIndices, "skel:jointIndices"))
    ((jointWeights, "skel:jointWeights"))
    (skelBinding)
    (skeleton)
    (joints));

using Time = HdSampledDataSource::Time;

HdSampledDataSourceHandle primvarOf(HdContainerDataSourceHandle const& prim, TfToken const& name)
{
    return HdPrimvarsSchema::GetFromParent(prim).GetPrimvar(name).GetPrimvarValue();
}

double numberOf(HdSampledDataSourceHandle const& source, Time time, double otherwise)
{
    const VtValue value = source ? source->GetValue(time) : VtValue();
    if (value.IsHolding<float>())
        return double(value.UncheckedGet<float>());
    if (value.IsHolding<double>())
        return value.UncheckedGet<double>();
    if (value.IsHolding<VtFloatArray>() && value.UncheckedGet<VtFloatArray>().size() == 1)
        return double(value.UncheckedGet<VtFloatArray>()[0]);
    return otherwise;
}

std::vector<std::string> namesOf(HdSampledDataSourceHandle const& source)
{
    std::vector<std::string> names;
    const VtValue value = source ? source->GetValue(0.0f) : VtValue();
    if (value.IsHolding<VtTokenArray>())
        for (TfToken const& name : value.UncheckedGet<VtTokenArray>())
            names.push_back(name.GetString());
    else if (value.IsHolding<VtStringArray>())
        for (std::string const& name : value.UncheckedGet<VtStringArray>())
            names.push_back(name);
    return names;
}

// The way of a point in the world: from the last time after the frame to the first one before it.
struct Track
{
    std::vector<GfVec3d> way;
    int now = 0;  // which of them is at the frame

    // Where the point was `steps` earlier, or will be if that is negative: on a smooth curve through the places
    // it is known to have, and straight on beyond the first and the last of them.
    GfVec3d earlier(double steps) const
    {
        const int last = int(way.size()) - 1;
        const double x = now + steps;
        if (x >= last)
            return way[size_t(last)] + (way[size_t(last)] - way[size_t(last - 1)]) * (x - last);
        if (x <= 0.0)
            return way[0] + (way[0] - way[1]) * -x;
        const int from = int(std::floor(x));
        const double u = x - from;
        const auto at = [&](int i) {
            if (i < 0)
                return way[0] * 2.0 - way[1];
            if (i > last)
                return way[size_t(last)] * 2.0 - way[size_t(last - 1)];
            return way[size_t(i)];
        };
        const GfVec3d p0 = at(from - 1), p1 = at(from), p2 = at(from + 1), p3 = at(from + 2);
        return (p1 * 2.0 + (p2 - p0) * u + (p0 * 2.0 - p1 * 5.0 + p2 * 4.0 - p3) * (u * u) +
                (p1 * 3.0 - p0 - p2 * 3.0 + p3) * (u * u * u)) * 0.5;
    }
};

VtValue valueOf(HdContainerDataSourceHandle const& from, TfToken const& name)
{
    auto const source = from ? HdSampledDataSource::Cast(from->Get(name)) : nullptr;
    return source ? source->GetValue(0.0f) : VtValue();
}

// The skeleton that poses a mesh, if one does.
SdfPath skeletonOf(HdContainerDataSourceHandle const& prim)
{
    return valueOf(HdContainerDataSource::Cast(prim->Get(_tokens->skelBinding)), _tokens->skeleton).GetWithDefault<SdfPath>();
}

// How much each point of a mesh follows a joint or a joint below it. Nothing if none follows it by half.
std::vector<float> weightsOf(HdContainerDataSourceHandle const& prim, HdSceneIndexBaseRefPtr const& scene,
                             std::string const& name, size_t pointCount)
{
    HdContainerDataSourceHandle const binding = HdContainerDataSource::Cast(prim->Get(_tokens->skelBinding));
    if (!binding || pointCount == 0)
        return {};
    // The mesh may name the joints it is bound to. Otherwise they are the skeleton's.
    VtTokenArray order = valueOf(binding, _tokens->joints).GetWithDefault<VtTokenArray>();
    if (order.empty() && scene)
    {
        const SdfPath path = skeletonOf(prim);
        HdContainerDataSourceHandle const bound = path.IsEmpty() ? nullptr : scene->GetPrim(path).dataSource;
        order = valueOf(bound ? HdContainerDataSource::Cast(bound->Get(_tokens->skeleton)) : nullptr, _tokens->joints)
                    .GetWithDefault<VtTokenArray>();
    }
    HdSampledDataSourceHandle const indicesOf = primvarOf(prim, _tokens->jointIndices);
    HdSampledDataSourceHandle const weightsOf = primvarOf(prim, _tokens->jointWeights);
    const VtIntArray indices = indicesOf ? indicesOf->GetValue(0.0f).GetWithDefault<VtIntArray>() : VtIntArray();
    const VtFloatArray weights = weightsOf ? weightsOf->GetValue(0.0f).GetWithDefault<VtFloatArray>() : VtFloatArray();
    if (order.empty() || indices.empty() || indices.size() != weights.size())
        return {};
    // As many for each point, or the same ones for all of them.
    const bool perPoint = indices.size() % pointCount == 0;
    const size_t each = perPoint ? indices.size() / pointCount : indices.size();
    const std::string within = "/" + name + "/";
    std::vector<char> follows;
    for (TfToken const& joint : order)
        follows.push_back(("/" + joint.GetString() + "/").find(within) != std::string::npos);
    std::vector<float> part(pointCount, 0.0f);
    bool any = false;
    for (size_t p = 0; p < pointCount; ++p)
        for (size_t k = 0; k < each; ++k)
        {
            const size_t at = (perPoint ? p * each : 0) + k;
            const int joint = indices[at];
            if (joint < 0 || size_t(joint) >= follows.size() || !follows[size_t(joint)] || !(weights[at] > 0.0f))
                continue;
            part[p] += weights[at];
            any = any || part[p] >= 0.5f;
        }
    return any ? part : std::vector<float>();
}

// Where the points of a mesh are in the world, at a time in frames from the one that is drawn.
bool placesOf(HdContainerDataSourceHandle const& prim, Time time, std::vector<GfVec3d>* places)
{
    HdSampledDataSourceHandle const source = primvarOf(prim, HdTokens->points);
    const VtValue value = source ? source->GetValue(time) : VtValue();
    if (!value.IsHolding<VtVec3fArray>())
        return false;
    const VtVec3fArray& points = value.UncheckedGet<VtVec3fArray>();
    HdMatrixDataSourceHandle const matrix = HdXformSchema::GetFromParent(prim).GetMatrix();
    const GfMatrix4d toWorld = matrix ? matrix->GetTypedValue(time) : GfMatrix4d(1.0);
    places->resize(points.size());
    for (size_t i = 0; i < points.size(); ++i)
        (*places)[i] = toWorld.Transform(GfVec3d(points[i]));
    return true;
}

// What follows a joint, as one piece that goes one way: over all the meshes of a skeleton that smear it. A glove
// and the fingers in it are two meshes and have to lag by the same, or they part.
struct Piece
{
    GfVec3d way = GfVec3d(0.0);    // which way it goes, in the world
    double speed = 0.0;            // units a frame; 0 if it does not move
    double low = 0.0, high = 0.0;  // from its rear to its front along that way
};

// The meshes that ask for a smear, and the pieces of their skeletons. Renderers ask for points on many threads.
class Figures
{
public:
    explicit Figures(HdSceneIndexBaseRefPtr const& scene) : _scene(scene) {}

    void note(SdfPath const& path, bool asks)
    {
        const std::lock_guard<std::mutex> lock(_mutex);
        if (asks)
            _meshes.insert(path);
        else
            _meshes.erase(path);
    }

    void forgetBelow(SdfPath const& path)
    {
        const std::lock_guard<std::mutex> lock(_mutex);
        for (auto it = _meshes.lower_bound(path); it != _meshes.end() && it->HasPrefix(path);)
            it = _meshes.erase(it);
        _pieces.clear();
    }

    // Something in the scene is no longer as it was.
    void changed()
    {
        const std::lock_guard<std::mutex> lock(_mutex);
        _pieces.clear();
    }

    std::vector<SdfPath> meshes()
    {
        const std::lock_guard<std::mutex> lock(_mutex);
        return std::vector<SdfPath>(_meshes.begin(), _meshes.end());
    }

    Piece pieceOf(SdfPath const& skeleton, std::string const& joint, Time time)
    {
        const std::lock_guard<std::mutex> lock(_mutex);
        const auto [known, isNew] = _pieces.try_emplace(std::make_tuple(skeleton, joint, time));
        Piece& piece = known->second;
        if (!isNew)
            return piece;
        // The points that follow the joint by half or more, of every mesh: where they are, and how far they
        // have come in a frame.
        std::vector<GfVec3d> solid;
        for (SdfPath const& path : _meshes)
        {
            HdContainerDataSourceHandle const prim = _scene->GetPrim(path).dataSource;
            if (!prim || skeletonOf(prim) != skeleton)
                continue;
            const std::vector<std::string> names = namesOf(primvarOf(prim, _tokens->smearJoints));
            if (std::find(names.begin(), names.end(), joint) == names.end())
                continue;
            std::vector<GfVec3d> now, before;
            if (!placesOf(prim, time, &now) || !placesOf(prim, time - Time(1), &before) || now.size() != before.size())
                continue;
            const std::vector<float> weights = weightsOf(prim, _scene, joint, now.size());
            for (size_t i = 0; i < weights.size(); ++i)
            {
                if (weights[i] < 0.5f)
                    continue;
                piece.way += now[i] - before[i];
                piece.speed += (now[i] - before[i]).GetLength();
                solid.push_back(now[i]);
            }
        }
        if (solid.empty() || piece.way.Normalize() == 0.0)
        {
            piece = Piece();
            return piece;
        }
        piece.speed /= double(solid.size());
        piece.low = 1e300;
        piece.high = -1e300;
        for (GfVec3d const& place : solid)
        {
            const double along = GfDot(place, piece.way);
            piece.low = std::min(piece.low, along);
            piece.high = std::max(piece.high, along);
        }
        return piece;
    }

private:
    HdSceneIndexBaseRefPtr _scene;
    std::mutex _mutex;
    std::set<SdfPath> _meshes;
    std::map<std::tuple<SdfPath, std::string, Time>, Piece> _pieces;
};

// The points of a mesh as a smear frame has them. They are worked out when a renderer asks for them, from the
// points and the place of the mesh at the frames around the one it asks for.
class SmearedPoints final : public HdSampledDataSource
{
public:
    HD_DECLARE_DATASOURCE(SmearedPoints);

    VtValue GetValue(Time shutterOffset) override
    {
        const VtValue value = _points->GetValue(shutterOffset);
        if (!value.IsHolding<VtVec3fArray>())
            return value;
        const VtVec3fArray points = value.UncheckedGet<VtVec3fArray>();
        const double length = std::clamp(numberOf(primvarOf(_prim, _tokens->length), shutterOffset, 0.0), 0.0, 20.0);
        const double lead = std::clamp(numberOf(primvarOf(_prim, _tokens->lead), shutterOffset, 0.0), 0.0, 20.0);
        const double threshold = std::max(numberOf(primvarOf(_prim, _tokens->threshold), shutterOffset, 0.0), 0.0);
        // Without a length there is no smear, whatever the lead: one number turns it off.
        if (points.empty() || length <= 0.0)
            return value;

        // Where every point is in the world, from `ahead` frames after to `back` frames before. A frame is one
        // unit of a shutter offset.
        const int ahead = lead > 0.0 ? int(std::ceil(lead)) : 0, back = std::max(int(std::ceil(length)), 1);
        HdMatrixDataSourceHandle const matrix = HdXformSchema::GetFromParent(_prim).GetMatrix();
        std::vector<std::vector<GfVec3d>> places;
        GfMatrix4d toMesh(1.0);
        bool moves = false;
        for (int step = -ahead; step <= back; ++step)
        {
            const Time time = shutterOffset - Time(step);
            const VtValue then = step == 0 ? value : _points->GetValue(time);
            const VtVec3fArray& at = then.IsHolding<VtVec3fArray>() && then.UncheckedGet<VtVec3fArray>().size() == points.size()
                                         ? then.UncheckedGet<VtVec3fArray>()
                                         : points;
            const GfMatrix4d toWorld = matrix ? matrix->GetTypedValue(time) : GfMatrix4d(1.0);
            if (step == 0)
                toMesh = toWorld.GetInverse();
            places.emplace_back(points.size());
            for (size_t i = 0; i < points.size(); ++i)
                places.back()[i] = toWorld.Transform(GfVec3d(at[i]));
            moves = moves || places.back() != places.front();
        }
        if (!moves)
            return value;
        const auto trackOf = [&](size_t i) {
            Track track;
            track.now = ahead;
            for (std::vector<GfVec3d> const& place : places)
                track.way.push_back(place[i]);
            return track;
        };
        // Units a frame, and which way.
        const auto speedOf = [](Track const& track, GfVec3d* along) {
            *along = track.way[size_t(track.now)] - track.way[size_t(track.now) + 1];
            return along->Normalize();
        };

        VtVec3fArray result = points;
        if (!_names.empty())
        {
            // What follows a joint goes as one piece. Its rear, as it lies along the way it goes, lags behind on
            // that way and its front runs ahead, less where a point follows the joint less. So a hand is long and
            // stays a hand, and it stays on its arm.
            const SdfPath skeleton = skeletonOf(_prim);
            for (std::string const& name : _names)
            {
                const std::vector<float> weights = weightsOf(_prim, _scene, name, points.size());
                if (weights.empty())
                    continue;
                const Piece piece = _figures->pieceOf(skeleton, name, shutterOffset);
                if (piece.speed <= threshold || piece.speed == 0.0)
                    continue;
                const double fast = 1.0 - threshold / piece.speed;
                for (size_t i = 0; i < points.size(); ++i)
                {
                    if (weights[i] <= 0.0f)
                        continue;
                    const Track track = trackOf(i);
                    const double along = GfDot(track.way[size_t(ahead)], piece.way);
                    const double rear =
                        piece.high > piece.low ? std::clamp((piece.high - along) / (piece.high - piece.low), 0.0, 1.0) : 0.0;
                    const double frames = double(weights[i]) * fast * (length * rear - lead * (1.0 - rear));
                    result[i] += GfVec3f(toMesh.Transform(track.earlier(frames))) - points[i];
                }
            }
            return VtValue(result);
        }

        // Without joints: what faces back along its way lags behind on that way, and what faces forward runs
        // ahead.
        const std::vector<GfVec3d> normals = _normals(points);
        const GfMatrix4d normalToWorld = toMesh.GetTranspose();
        for (size_t i = 0; i < points.size(); ++i)
        {
            const Track track = trackOf(i);
            GfVec3d along;
            const double speed = speedOf(track, &along);
            GfVec3d normal = normalToWorld.TransformDir(normals[i]);
            if (speed <= threshold || speed == 0.0 || normal.Normalize() == 0.0)
                continue;
            const double facing = GfDot(normal, along), fast = 1.0 - threshold / speed;
            const double frames = facing < 0.0 ? length * -facing * fast : -lead * facing * fast;
            result[i] = GfVec3f(toMesh.Transform(track.earlier(frames)));
        }
        return VtValue(result);
    }

    bool GetContributingSampleTimesForInterval(Time start, Time end, std::vector<Time>* times) override
    {
        return _points->GetContributingSampleTimesForInterval(start, end, times);
    }

private:
    SmearedPoints(HdContainerDataSourceHandle const& prim, HdSampledDataSourceHandle const& points,
                  HdSceneIndexBaseRefPtr const& scene, std::shared_ptr<Figures> const& figures)
        : _prim(prim), _points(points), _scene(scene), _figures(figures),
          _names(namesOf(primvarOf(prim, _tokens->smearJoints)))
    {
    }

    // The normal at each point, as the faces around it have it, in the mesh's own space.
    std::vector<GfVec3d> _normals(VtVec3fArray const& points) const
    {
        std::vector<GfVec3d> normals(points.size(), GfVec3d(0.0));
        const HdMeshTopologySchema topology = HdMeshSchema::GetFromParent(_prim).GetTopology();
        HdIntArrayDataSourceHandle const countsOf = topology.GetFaceVertexCounts(), indicesOf = topology.GetFaceVertexIndices();
        if (!countsOf || !indicesOf)
            return normals;
        const VtIntArray counts = countsOf->GetTypedValue(0.0f), indices = indicesOf->GetTypedValue(0.0f);
        HdTokenDataSourceHandle const orientation = topology.GetOrientation();
        const double side = orientation && orientation->GetTypedValue(0.0f) == HdMeshTopologySchemaTokens->leftHanded ? -1.0 : 1.0;
        size_t first = 0;
        for (const int count : counts)
        {
            if (count < 3 || first + size_t(count) > indices.size())
                break;
            GfVec3d normal(0.0);
            bool isWhole = true;
            for (int k = 0; k < count; ++k)
                isWhole = isWhole && indices[first + size_t(k)] >= 0 && size_t(indices[first + size_t(k)]) < points.size();
            if (isWhole)
            {
                const GfVec3d a(points[size_t(indices[first])]);
                for (int k = 1; k + 1 < count; ++k)
                    normal += GfCross(GfVec3d(points[size_t(indices[first + size_t(k)])]) - a,
                                      GfVec3d(points[size_t(indices[first + size_t(k) + 1])]) - a);
                for (int k = 0; k < count; ++k)
                    normals[size_t(indices[first + size_t(k)])] += normal * side;
            }
            first += size_t(count);
        }
        return normals;
    }

    HdContainerDataSourceHandle _prim;
    HdSampledDataSourceHandle _points;
    HdSceneIndexBaseRefPtr _scene;
    std::shared_ptr<Figures> _figures;
    std::vector<std::string> _names;
};

bool asksForSmear(HdSceneIndexPrim const& prim)
{
    return prim.primType == HdPrimTypeTokens->mesh && prim.dataSource && primvarOf(prim.dataSource, _tokens->length);
}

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
        const HdSceneIndexPrim prim = _GetInputSceneIndex()->GetPrim(path);
        if (!asksForSmear(prim))
            return prim;
        // A skeleton's points come from a computation that a render delegate would run. Here they are worked out
        // before, so that they can be moved, and the mesh has them like points of its own.
        HdContainerDataSourceHandle const computed = _computed->GetPrim(path).dataSource;
        HdSampledDataSourceHandle const points = primvarOf(computed, HdTokens->points);
        if (!points)
            return prim;
        _figures->note(path, true);
        return {prim.primType,
                HdOverlayContainerDataSource::New(
                    HdRetainedContainerDataSource::New(
                        HdPrimvarsSchemaTokens->primvars,
                        HdRetainedContainerDataSource::New(
                            HdTokens->points,
                            HdRetainedContainerDataSource::New(
                                HdPrimvarSchemaTokens->primvarValue,
                                SmearedPoints::New(computed, points, _GetInputSceneIndex(), _figures)))),
                    computed)};
    }

    SdfPathVector GetChildPrimPaths(SdfPath const& path) const override
    {
        return _GetInputSceneIndex()->GetChildPrimPaths(path);
    }

protected:
    void _PrimsAdded(HdSceneIndexBase const&, HdSceneIndexObserver::AddedPrimEntries const& entries) override
    {
        for (HdSceneIndexObserver::AddedPrimEntry const& entry : entries)
            _Note(entry.primPath);
        _figures->changed();
        _SendPrimsAdded(entries);
    }

    void _PrimsRemoved(HdSceneIndexBase const&, HdSceneIndexObserver::RemovedPrimEntries const& entries) override
    {
        for (HdSceneIndexObserver::RemovedPrimEntry const& entry : entries)
            _figures->forgetBelow(entry.primPath);
        _SendPrimsRemoved(entries);
    }

    void _PrimsDirtied(HdSceneIndexBase const&, HdSceneIndexObserver::DirtiedPrimEntries const& entries) override
    {
        HdSceneIndexObserver::DirtiedPrimEntries edited;
        for (HdSceneIndexObserver::DirtiedPrimEntry const& entry : entries)
            if (entry.dirtyLocators.Intersects(HdPrimvarsSchema::GetDefaultLocator()))
                _Note(entry.primPath);
        _figures->changed();
        const std::vector<SdfPath> meshes = _figures->meshes();
        const std::set<SdfPath> smeared(meshes.begin(), meshes.end());
        for (HdSceneIndexObserver::DirtiedPrimEntry const& entry : entries)
        {
            // What says that computed points have changed says so of the points here.
            edited.emplace_back(entry.primPath,
                                smeared.count(entry.primPath)
                                    ? entry.dirtyLocators.ReplacePrefix(HdExtComputationPrimvarsSchema::GetDefaultLocator(),
                                                                        HdPrimvarsSchema::GetDefaultLocator())
                                    : entry.dirtyLocators);
        }
        // The points here depend on what moves the mesh, at this frame and at others, and nothing says when
        // that changes. So with anything, they count as changed. A real filter would know what they depend on.
        if (!entries.empty())
            for (SdfPath const& path : meshes)
                edited.emplace_back(path, HdPrimvarsSchema::GetPointsLocator());
        _SendPrimsDirtied(edited);
    }

private:
    explicit SmearSceneIndex(HdSceneIndexBaseRefPtr const& input)
        : HdSingleInputFilteringSceneIndexBase(input), _computed(HdSiExtComputationPrimvarPruningSceneIndex::New(input)),
          _figures(std::make_shared<Figures>(_computed))
    {
    }

    void _Note(SdfPath const& path)
    {
        _figures->note(path, asksForSmear(_GetInputSceneIndex()->GetPrim(path)));
    }

    HdSceneIndexBaseRefPtr _computed;
    std::shared_ptr<Figures> _figures;
};

}  // namespace

class Smear_SceneIndexPlugin final : public HdSceneIndexPlugin
{
public:
    Smear_SceneIndexPlugin() = default;

protected:
    HdSceneIndexBaseRefPtr _AppendSceneIndex(HdSceneIndexBaseRefPtr const& inputScene,
                                             HdContainerDataSourceHandle const&) override
    {
        return SmearSceneIndex::New(inputScene);
    }
};

TF_REGISTRY_FUNCTION(TfType)
{
    HdSceneIndexPluginRegistry::Define<Smear_SceneIndexPlugin>();
}

TF_REGISTRY_FUNCTION(HdSceneIndexPlugin)
{
    // For every renderer: that is what the empty name stands for.
    const HdSceneIndexPluginRegistry::InsertionPhase insertionPhase = 0;
    HdSceneIndexPluginRegistry::GetInstance().RegisterSceneIndexForRenderer(
        std::string(), TfToken("Smear_SceneIndexPlugin"), nullptr, insertionPhase,
        HdSceneIndexPluginRegistry::InsertionOrderAtStart);
}

PXR_NAMESPACE_CLOSE_SCOPE
