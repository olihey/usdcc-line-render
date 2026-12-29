#include "smear/figures.h"

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/work/withScopedParallelism.h>
#include <pxr/imaging/hd/extComputationPrimvarsSchema.h>
#include <pxr/imaging/hd/instancedBySchema.h>
#include <pxr/imaging/hd/meshSchema.h>
#include <pxr/imaging/hd/meshTopologySchema.h>
#include <pxr/imaging/hd/primvarSchema.h>
#include <pxr/imaging/hd/primvarsSchema.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hd/xformSchema.h>

#include <algorithm>
#include <cmath>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

using Time = UsdccSmear_Time;

// OpenUSD's names for what binds a mesh to a skeleton.
TF_DEFINE_PRIVATE_TOKENS(_tokens,
    (skelBinding)
    (skeleton)
    (joints)
    ((jointIndices, "skel:jointIndices"))
    ((jointWeights, "skel:jointWeights")));

// What a smear is like where nobody says so. Frames, frames, and units of the scene a frame.
constexpr double kLength = 3.0, kLead = 0.5, kThreshold = 0.0;
// More frames than this are not looked at, whatever a stage says.
constexpr double kMostFrames = 20.0;

double numberOf(HdContainerDataSourceHandle const& says, TfToken const& name, Time time, double otherwise)
{
    HdSampledDataSourceHandle const source = says ? HdSampledDataSource::Cast(says->Get(name)) : nullptr;
    const VtValue value = source ? source->GetValue(time) : VtValue();
    const double number = value.IsHolding<float>()    ? double(value.UncheckedGet<float>())
                          : value.IsHolding<double>() ? value.UncheckedGet<double>()
                          : value.IsHolding<int>()    ? double(value.UncheckedGet<int>())
                                                      : otherwise;
    return std::isfinite(number) ? number : otherwise;
}

VtValue valueOf(HdContainerDataSourceHandle const& from, TfToken const& name)
{
    HdSampledDataSourceHandle const source = from ? HdSampledDataSource::Cast(from->Get(name)) : nullptr;
    return source ? source->GetValue(0.0f) : VtValue();
}

GfMatrix4d placeOf(HdContainerDataSourceHandle const& prim, Time time)
{
    HdMatrixDataSourceHandle const matrix = HdXformSchema::GetFromParent(prim).GetMatrix();
    return matrix ? matrix->GetTypedValue(time) : GfMatrix4d(1.0);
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

// Where all points of a mesh are around a frame.
struct Tracks
{
    std::vector<std::vector<GfVec3d>> places;
    int ahead = 0;

    void read(size_t point, Track* track) const
    {
        track->now = ahead;
        track->way.resize(places.size());
        for (size_t step = 0; step < places.size(); ++step)
            track->way[step] = places[step][point];
    }
};

// The normal at each point, as the faces around it have it, in the mesh's own space. Those of the file are not
// looked at: they come for points, for corners of faces or not at all.
std::vector<GfVec3d> normalsOf(HdContainerDataSourceHandle const& prim, VtVec3fArray const& points)
{
    std::vector<GfVec3d> normals(points.size(), GfVec3d(0.0));
    const HdMeshTopologySchema topology = HdMeshSchema::GetFromParent(prim).GetTopology();
    HdIntArrayDataSourceHandle const countsOf = topology.GetFaceVertexCounts(), indicesOf = topology.GetFaceVertexIndices();
    if (!countsOf || !indicesOf)
        return normals;
    const VtIntArray counts = countsOf->GetTypedValue(0.0f), indices = indicesOf->GetTypedValue(0.0f);
    HdTokenDataSourceHandle const orientation = topology.GetOrientation();
    const double side = orientation && orientation->GetTypedValue(0.0f) == HdMeshTopologySchemaTokens->leftHanded ? -1.0 : 1.0;
    size_t first = 0;
    for (const int count : counts)
    {
        if (count < 0 || first + size_t(count) > indices.size())
            break;
        GfVec3d normal(0.0);
        bool isWhole = count >= 3;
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

// How much each point of a mesh follows a joint or one below it, 0 to 1. Nothing if none does.
std::vector<float> weightsOf(HdContainerDataSourceHandle const& prim, HdSceneIndexBase const& scene,
                             std::string const& name, size_t pointCount)
{
    HdContainerDataSourceHandle const binding = HdContainerDataSource::Cast(prim->Get(_tokens->skelBinding));
    if (!binding || pointCount == 0 || name.empty())
        return {};
    // The mesh may name the joints it is bound to. Otherwise they are the skeleton's.
    VtTokenArray order = valueOf(binding, _tokens->joints).GetWithDefault<VtTokenArray>();
    if (order.empty())
    {
        const SdfPath path = valueOf(binding, _tokens->skeleton).GetWithDefault<SdfPath>();
        HdContainerDataSourceHandle const bound = path.IsEmpty() ? nullptr : scene.GetPrim(path).dataSource;
        order = valueOf(bound ? HdContainerDataSource::Cast(bound->Get(_tokens->skeleton)) : nullptr, _tokens->joints)
                    .GetWithDefault<VtTokenArray>();
    }
    const HdPrimvarsSchema primvars = HdPrimvarsSchema::GetFromParent(prim);
    const HdPrimvarSchema indicesOf = primvars.GetPrimvar(_tokens->jointIndices);
    const HdPrimvarSchema weightsOf = primvars.GetPrimvar(_tokens->jointWeights);
    HdSampledDataSourceHandle const indexSource = indicesOf.GetPrimvarValue(), weightSource = weightsOf.GetPrimvarValue();
    const VtIntArray indices = indexSource ? indexSource->GetValue(0.0f).GetWithDefault<VtIntArray>() : VtIntArray();
    const VtFloatArray weights =
        weightSource ? weightSource->GetValue(0.0f).GetWithDefault<VtFloatArray>() : VtFloatArray();
    if (order.empty() || indices.empty() || indices.size() != weights.size())
        return {};
    // As many for each point, or the same ones for all of them.
    HdTokenDataSourceHandle const interpolation = indicesOf.GetInterpolation();
    const bool perPoint = !(interpolation && interpolation->GetTypedValue(0.0f) == HdPrimvarSchemaTokens->constant);
    if (perPoint && indices.size() % pointCount != 0)
        return {};
    const size_t each = perPoint ? indices.size() / pointCount : indices.size();
    // A joint is named by one part of its path within the skeleton.
    const std::string within = "/" + name + "/";
    std::vector<char> follows;
    for (TfToken const& joint : order)
        follows.push_back(("/" + joint.GetString() + "/").find(within) != std::string::npos);
    std::vector<float> part(pointCount, 0.0f);
    bool any = false;
    for (size_t p = 0; p < pointCount; ++p)
    {
        for (size_t k = 0; k < each; ++k)
        {
            const size_t at = (perPoint ? p * each : 0) + k;
            const int joint = indices[at];
            if (joint >= 0 && size_t(joint) < follows.size() && follows[size_t(joint)] && weights[at] > 0.0f)
                part[p] += weights[at];
        }
        part[p] = std::min(part[p], 1.0f);
        any = any || part[p] > 0.0f;
    }
    return any ? part : std::vector<float>();
}

bool isInstanced(HdContainerDataSourceHandle const& prim)
{
    HdPathArrayDataSourceHandle const instancers = HdInstancedBySchema::GetFromParent(prim).GetPaths();
    return instancers && !instancers->GetTypedValue(0.0f).empty();
}

}  // namespace

UsdccSmear_Said UsdccSmear_SaidBy(HdContainerDataSourceHandle const& prim)
{
    UsdccSmear_Said said;
    said.says = prim ? HdContainerDataSource::Cast(prim->Get(UsdccSmearTokens->lineSmear)) : nullptr;
    if (!said.says || !said.says->Get(UsdccSmearTokens->motion))
        return UsdccSmear_Said();
    said.is = true;
    const VtValue motion = valueOf(said.says, UsdccSmearTokens->motion);
    said.smears = motion.IsHolding<TfToken>()       ? motion.UncheckedGet<TfToken>() == UsdccSmearTokens->smear
                  : motion.IsHolding<std::string>() ? motion.UncheckedGet<std::string>() == UsdccSmearTokens->smear
                                                    : false;
    // Always asked for: that is how the stage knows to tell of it.
    const VtValue joints = valueOf(said.says, UsdccSmearTokens->joints);
    if (joints.IsHolding<VtTokenArray>())
        for (TfToken const& name : joints.UncheckedGet<VtTokenArray>())
            said.joints.push_back(name.GetString());
    else if (joints.IsHolding<VtStringArray>())
        for (std::string const& name : joints.UncheckedGet<VtStringArray>())
            said.joints.push_back(name);
    std::sort(said.joints.begin(), said.joints.end());
    said.joints.erase(std::unique(said.joints.begin(), said.joints.end()), said.joints.end());
    return said;
}

UsdccSmear_Figures::UsdccSmear_Figures(HdSceneIndexBasePtr const& input, HdSceneIndexBasePtr const& computed)
    : _input(input), _computed(computed)
{
}

HdContainerDataSourceHandle UsdccSmear_Figures::_given(SdfPath const& mesh) const
{
    HdSceneIndexBase const* const input = get_pointer(_input);
    return input ? input->GetPrim(mesh).dataSource : nullptr;
}

std::map<SdfPath, UsdccSmear_Said>::const_iterator UsdccSmear_Figures::_nearest(SdfPath const& path) const
{
    for (SdfPath at = path; !at.IsEmpty() && !at.IsAbsoluteRootPath(); at = at.GetParentPath())
        if (const auto found = _said.find(at); found != _said.end())
            return found;
    return _said.end();
}

// The meshes at or below a prim that no prim between the two speaks for.
std::vector<SdfPath> UsdccSmear_Figures::_hearing(SdfPath const& path) const
{
    std::vector<SdfPath> hearing;
    for (auto mesh = _meshes.lower_bound(path); mesh != _meshes.end() && mesh->first.HasPrefix(path); ++mesh)
    {
        bool hears = true;
        for (SdfPath at = mesh->first; hears && at != path; at = at.GetParentPath())
            hears = _said.count(at) == 0;
        if (hears)
            hearing.push_back(mesh->first);
    }
    return hearing;
}

bool UsdccSmear_Figures::isSmeared(SdfPath const& mesh) const
{
    if (!any())
        return false;
    const std::shared_lock<std::shared_mutex> lock(_mutex);
    const auto figure = _nearest(mesh);
    return figure != _said.end() && figure->second.smears && _meshes.count(mesh) != 0;
}

HdContainerDataSourceHandle UsdccSmear_Figures::posed(SdfPath const& mesh, HdContainerDataSourceHandle const& prim) const
{
    if (!prim || isInstanced(prim))
        return nullptr;
    if (!HdExtComputationPrimvarsSchema::GetFromParent(prim))
        return prim;
    HdSceneIndexBase const* const scene = get_pointer(_computed);
    HdContainerDataSourceHandle const computed = scene ? scene->GetPrim(mesh).dataSource : nullptr;
    return computed ? computed : prim;
}

// --- What is worked out -------------------------------------------------------------------------------------------

// Locks are held while a skeleton's points are computed, which may use other threads. Whoever waits for those must
// not take up the work of another mesh that wants the same lock, so all of it is a region of its own.

std::optional<UsdccSmear_Points> UsdccSmear_Figures::pointsOf(SdfPath const& mesh, Time time) const
{
    Said said;
    SdfPath figure;
    UsdccSmear_MemoryPtr memory;
    {
        const std::shared_lock<std::shared_mutex> lock(_mutex);
        const auto nearest = _nearest(mesh);
        const auto known = _meshes.find(mesh);
        if (nearest == _said.end() || !nearest->second.smears || known == _meshes.end())
            return std::nullopt;
        figure = nearest->first;
        said = nearest->second;
        memory = known->second;
    }
    return WorkWithScopedParallelism([&]() -> std::optional<UsdccSmear_Points> {
        const std::lock_guard<std::mutex> lock(memory->smearedMutex);
        if (const auto known = memory->smeared.find(time); known != memory->smeared.end())
            return known->second;
        HdContainerDataSourceHandle const prim = posed(mesh, _given(mesh));
        if (!prim)
            return std::nullopt;
        UsdccSmear_Points smeared = _smear(mesh, figure, said, *memory, prim, time);
        if (smeared.points.empty())
            return std::nullopt;
        return memory->smeared.emplace(time, std::move(smeared)).first->second;
    });
}

VtVec3fArray UsdccSmear_Figures::_givenOf(HdContainerDataSourceHandle const& prim, UsdccSmear_Memory& memory, Time time,
                                          bool isKept) const
{
    const auto read = [&] {
        HdSampledDataSourceHandle const source =
            HdPrimvarsSchema::GetFromParent(prim).GetPrimvar(HdTokens->points).GetPrimvarValue();
        return source ? source->GetValue(time).GetWithDefault<VtVec3fArray>() : VtVec3fArray();
    };
    if (!isKept)
        return read();
    const std::lock_guard<std::mutex> lock(memory.givenMutex);
    if (const auto known = memory.given.find(time); known != memory.given.end())
        return known->second;
    return memory.given.emplace(time, read()).first->second;
}

// Where the points of a mesh are in the world. Several pieces ask for that, and the mesh itself, so it is kept.
std::vector<GfVec3d> UsdccSmear_Figures::_placesOf(SdfPath const& mesh, UsdccSmear_Memory& memory, Time time) const
{
    HdContainerDataSourceHandle const prim = posed(mesh, _given(mesh));
    if (!prim)
        return {};
    const VtVec3fArray points = _givenOf(prim, memory, time, true);
    const GfMatrix4d toWorld = placeOf(prim, time);
    std::vector<GfVec3d> places(points.size());
    for (size_t i = 0; i < points.size(); ++i)
        places[i] = toWorld.Transform(GfVec3d(points.cdata()[i]));
    return places;
}

void UsdccSmear_Figures::_gather(SdfPath const& figure, Piece& piece) const
{
    if (piece.followers)
        return;
    piece.followers.emplace();
    std::vector<std::pair<SdfPath, UsdccSmear_MemoryPtr>> meshes;
    {
        const std::shared_lock<std::shared_mutex> lock(_mutex);
        for (SdfPath const& mesh : _hearing(figure))
            meshes.emplace_back(mesh, _meshes.at(mesh));
    }
    HdSceneIndexBase const* const input = get_pointer(_input);
    if (!input)
        return;
    for (auto const& [mesh, memory] : meshes)
    {
        HdContainerDataSourceHandle const given = input->GetPrim(mesh).dataSource;
        if (!given || !given->Get(_tokens->skelBinding))
            continue;
        HdContainerDataSourceHandle const prim = posed(mesh, given);
        if (!prim)
            continue;
        Piece::Follower follower;
        follower.memory = memory;
        follower.weights = weightsOf(given, *input, piece.joint, _givenOf(prim, *memory, 0.0f, true).size());
        if (follower.weights.empty())
            continue;
        follower.isSolid = std::any_of(follower.weights.begin(), follower.weights.end(),
                                       [](float weight) { return weight >= 0.5f; });
        piece.followers->emplace(mesh, std::move(follower));
    }
}

UsdccSmear_Piece::Way UsdccSmear_Figures::_wayOf(Piece& piece, Time time) const
{
    const auto [known, isNew] = piece.ways.try_emplace(time);
    Piece::Way& way = known->second;
    if (!isNew)
        return way;
    // The points that follow the joint by half or more, of every mesh: where they are, and how far they have come
    // in a frame.
    std::vector<GfVec3d> solid;
    for (auto const& [mesh, follower] : *piece.followers)
    {
        if (!follower.isSolid)
            continue;
        const std::vector<GfVec3d> now = _placesOf(mesh, *follower.memory, time);
        const std::vector<GfVec3d> before = _placesOf(mesh, *follower.memory, time - Time(1));
        if (now.size() != before.size() || now.size() != follower.weights.size())
            continue;
        for (size_t i = 0; i < now.size(); ++i)
        {
            if (follower.weights[i] < 0.5f)
                continue;
            way.along += now[i] - before[i];
            way.speed += (now[i] - before[i]).GetLength();
            solid.push_back(now[i]);
        }
    }
    if (solid.empty() || way.along.Normalize() == 0.0)
    {
        way = Piece::Way();
        return way;
    }
    way.speed /= double(solid.size());
    way.low = way.high = GfDot(solid.front(), way.along);
    for (GfVec3d const& place : solid)
    {
        const double along = GfDot(place, way.along);
        way.low = std::min(way.low, along);
        way.high = std::max(way.high, along);
    }
    return way;
}

UsdccSmear_Points UsdccSmear_Figures::_smear(SdfPath const& mesh, SdfPath const& figure, Said const& said,
                                             UsdccSmear_Memory& memory, HdContainerDataSourceHandle const& prim,
                                             Time time) const
{
    const bool byJoints = !said.pieces.empty();
    UsdccSmear_Points result;
    result.points = _givenOf(prim, memory, time, byJoints);
    const VtVec3fArray points = result.points;
    const GfVec3f* const given = points.cdata();
    const double length = std::clamp(numberOf(said.says, UsdccSmearTokens->length, time, kLength), 0.0, kMostFrames);
    const double lead = std::clamp(numberOf(said.says, UsdccSmearTokens->lead, time, kLead), 0.0, kMostFrames);
    const double threshold = std::max(numberOf(said.says, UsdccSmearTokens->threshold, time, kThreshold), 0.0);
    if (points.empty() || (length <= 0.0 && lead <= 0.0))
        return result;

    // The pieces that go fast enough and that this mesh follows, with how much each of its points does.
    struct Part
    {
        Piece::Way way;
        double fast = 0.0;
        std::vector<float> weights;
    };
    std::vector<Part> parts;
    for (std::shared_ptr<Piece> const& piece : said.pieces)
    {
        const std::lock_guard<std::mutex> lock(piece->mutex);
        _gather(figure, *piece);
        const auto follower = piece->followers->find(mesh);
        if (follower == piece->followers->end() || follower->second.weights.size() != points.size())
            continue;
        const Piece::Way way = _wayOf(*piece, time);
        if (way.speed > threshold && way.speed > 0.0)
            parts.push_back({way, 1.0 - threshold / way.speed, follower->second.weights});
    }
    if (byJoints && parts.empty())
        return result;

    // Where every point is in the world, from `ahead` frames after to `back` frames before. A frame is one unit of
    // a time. One frame back is always looked at: it says how fast a point is.
    Tracks tracks;
    tracks.ahead = lead > 0.0 ? int(std::ceil(lead)) : 0;
    const int back = std::max(int(std::ceil(length)), 1);
    GfMatrix4d toMesh(1.0);
    bool moves = false;
    for (int step = -tracks.ahead; step <= back; ++step)
    {
        const Time then = time - Time(step);
        // With other points it was another mesh.
        VtVec3fArray at = step == 0 ? points : _givenOf(prim, memory, then, byJoints);
        if (at.size() != points.size())
            at = points;
        const GfMatrix4d toWorld = placeOf(prim, then);
        if (step == 0)
            toMesh = toWorld.GetInverse();
        tracks.places.emplace_back(points.size());
        for (size_t i = 0; i < points.size(); ++i)
            tracks.places.back()[i] = toWorld.Transform(GfVec3d(at.cdata()[i]));
        moves = moves || tracks.places.back() != tracks.places.front();
    }
    if (!moves)
        return result;

    Track track;
    VtVec3fArray moved = points;
    GfVec3f* const out = moved.data();
    if (byJoints)
    {
        // The rear of a piece, as it lies along the way the piece goes, lags behind on that way and its front runs
        // ahead, less where a point follows the joint less. So a hand is long and stays a hand, and it stays on
        // its arm. What follows several joints that are named goes by each in part, and by no more than all.
        for (size_t i = 0; i < points.size(); ++i)
        {
            double all = 0.0;
            for (Part const& part : parts)
                all += double(part.weights[i]);
            if (all <= 0.0)
                continue;
            tracks.read(i, &track);
            GfVec3d const& place = track.way[size_t(track.now)];
            GfVec3d shift(0.0);
            for (Part const& part : parts)
            {
                if (part.weights[i] <= 0.0f)
                    continue;
                const double size = part.way.high - part.way.low;
                const double rear =
                    size > 0.0 ? std::clamp((part.way.high - GfDot(place, part.way.along)) / size, 0.0, 1.0) : 0.0;
                const double frames = double(part.weights[i]) * part.fast * (length * rear - lead * (1.0 - rear));
                shift += (track.earlier(frames) - place) / std::max(all, 1.0);
            }
            if (shift == GfVec3d(0.0))
                continue;
            out[i] = GfVec3f(toMesh.Transform(place + shift));
            result.isMoved = result.isMoved || out[i] != given[i];
        }
    }
    else
    {
        // What faces back along its way lags behind on that way, and what faces forward runs ahead.
        const std::vector<GfVec3d> normals = normalsOf(prim, points);
        const GfMatrix4d normalToWorld = toMesh.GetTranspose();
        for (size_t i = 0; i < points.size(); ++i)
        {
            tracks.read(i, &track);
            // Units a frame, and which way.
            GfVec3d along = track.way[size_t(track.now)] - track.way[size_t(track.now) + 1];
            const double speed = along.Normalize();
            GfVec3d normal = normalToWorld.TransformDir(normals[i]);
            if (speed <= threshold || speed == 0.0 || normal.Normalize() == 0.0)
                continue;
            // It grows from the threshold on, so that it does not snap on.
            const double facing = GfDot(normal, along), fast = 1.0 - threshold / speed;
            const double frames = facing < 0.0 ? length * -facing * fast : -lead * facing * fast;
            if (frames == 0.0)
                continue;
            out[i] = GfVec3f(toMesh.Transform(track.earlier(frames)));
            result.isMoved = result.isMoved || out[i] != given[i];
        }
    }
    if (result.isMoved)
        result.points = std::move(moved);
    return result;
}

// --- What changes -------------------------------------------------------------------------------------------------

void UsdccSmear_Figures::_drop(UsdccSmear_Pieces const& pieces, UsdccSmear_News* news)
{
    for (std::shared_ptr<Piece> const& piece : pieces)
    {
        const std::lock_guard<std::mutex> lock(piece->mutex);
        if (piece->followers)
            for (auto const& [mesh, follower] : *piece->followers)
                news->sharing.insert(mesh);
        piece->followers.reset();
        piece->ways.clear();
    }
}

void UsdccSmear_Figures::renew(SdfPath const& mesh)
{
    const std::shared_lock<std::shared_mutex> lock(_mutex);
    const auto known = _meshes.find(mesh);
    if (known == _meshes.end())
        return;
    const std::lock_guard<std::mutex> smeared(known->second->smearedMutex);
    known->second->smeared.clear();
}

UsdccSmear_News UsdccSmear_Figures::change(SdfPath const& mesh, bool isBinding)
{
    UsdccSmear_News news;
    const std::unique_lock<std::shared_mutex> lock(_mutex);
    const auto known = _meshes.find(mesh);
    if (known == _meshes.end())
        return news;
    known->second->smeared.clear();
    known->second->given.clear();
    const auto figure = _nearest(mesh);
    if (figure == _said.end())
        return news;
    if (isBinding)
    {
        _drop(figure->second.pieces, &news);
        return news;
    }
    // The way of a piece is that of the meshes that follow it by half or more. A piece that nobody has asked for
    // since the last change has told already.
    for (std::shared_ptr<Piece> const& piece : figure->second.pieces)
    {
        const std::lock_guard<std::mutex> pieceLock(piece->mutex);
        if (!piece->followers || piece->ways.empty())
            continue;
        const auto follower = piece->followers->find(mesh);
        if (follower == piece->followers->end() || !follower->second.isSolid)
            continue;
        piece->ways.clear();
        for (auto const& other : *piece->followers)
            news.sharing.insert(other.first);
    }
    return news;
}

UsdccSmear_News UsdccSmear_Figures::add(SdfPath const& path, bool isMesh, Said const& now)
{
    const std::unique_lock<std::shared_mutex> lock(_mutex);
    const bool wasMesh = _meshes.erase(path) != 0;
    if (isMesh)
        _meshes.emplace(path, std::make_shared<UsdccSmear_Memory>());
    UsdccSmear_News news = _say(path, now);
    // A mesh that comes or goes may change the pieces of its figure.
    if (isMesh || wasMesh)
        if (const auto figure = _nearest(path); figure != _said.end())
            _drop(figure->second.pieces, &news);
    return news;
}

UsdccSmear_News UsdccSmear_Figures::say(SdfPath const& path, Said const& now)
{
    const std::unique_lock<std::shared_mutex> lock(_mutex);
    return _say(path, now);
}

UsdccSmear_News UsdccSmear_Figures::forget(SdfPath const& path)
{
    UsdccSmear_News news;
    const std::unique_lock<std::shared_mutex> lock(_mutex);
    bool hadMeshes = false;
    for (auto said = _said.lower_bound(path); said != _said.end() && said->first.HasPrefix(path);)
        said = _said.erase(said);
    for (auto mesh = _meshes.lower_bound(path); mesh != _meshes.end() && mesh->first.HasPrefix(path);)
    {
        mesh = _meshes.erase(mesh);
        hadMeshes = true;
    }
    if (const auto figure = _nearest(path); hadMeshes && figure != _said.end())
        _drop(figure->second.pieces, &news);
    _any.store(!_said.empty(), std::memory_order_release);
    return news;
}

UsdccSmear_News UsdccSmear_Figures::_say(SdfPath const& path, Said now)
{
    UsdccSmear_News news;
    const auto found = _said.find(path);
    const Said before = found == _said.end() ? Said() : found->second;
    if (!before.is && !now.is)
        return news;
    news.hasOtherJoints = now.joints != before.joints;
    // The same pieces for the same joints: what went by them still does.
    if (now.is && now.smears && !news.hasOtherJoints && before.smears)
        now.pieces = before.pieces;
    else
    {
        _drop(before.pieces, &news);
        if (now.smears)
            for (std::string const& joint : now.joints)
                now.pieces.push_back(std::make_shared<Piece>(joint));
    }
    if (now.is)
        _said[path] = now;
    else
        _said.erase(found);
    _any.store(!_said.empty(), std::memory_order_release);
    // Where the prim says nothing, the next one above is heard.
    const auto above = _nearest(path.GetParentPath());
    const bool aboveSmears = above != _said.end() && above->second.smears;
    // Its meshes leave the pieces of that one, or come to them.
    if (before.is != now.is && above != _said.end())
        _drop(above->second.pieces, &news);
    const bool was = before.is ? before.smears : aboveSmears, is = now.is ? now.smears : aboveSmears;
    if (was || is)
        for (SdfPath const& mesh : _hearing(path))
        {
            news.heard.push_back({mesh, was, is});
            UsdccSmear_Memory& memory = *_meshes.at(mesh);
            memory.smeared.clear();
            if (!is)
                memory.given.clear();
        }
    return news;
}

PXR_NAMESPACE_CLOSE_SCOPE
