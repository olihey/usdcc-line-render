#include "grid.h"

#include "core/noise.h"

#include <pxr/base/work/loops.h>
#include <pxr/imaging/hioOpenVDB/utils.h>

#include <openvdb/openvdb.h>
#include <openvdb/tools/Dense.h>
#include <openvdb/tools/Interpolation.h>

#include <random>

using namespace pxr;

namespace {

struct Ball
{
    GfVec3d middle;
    double radius;
};

// The balls around one place on the stem, and a ball that holds them all.
struct Cluster
{
    Ball reach;
    std::vector<Ball> balls;
};

// Round lobes along a stem that leans and opens into a head, with smaller lobes on each: a cauliflower, as smoke
// that billows is.
std::vector<Cluster> puff(int seed)
{
    std::mt19937 random{uint32_t(seed) * 2654435761u + 17u};
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    const auto anyWay = [&]() {
        GfVec3d way(2.0 * unit(random) - 1.0, 2.0 * unit(random) - 1.0, 2.0 * unit(random) - 1.0);
        return way.GetLength() > 1e-3 ? way.GetNormalized() : GfVec3d(0.0, 1.0, 0.0);
    };
    std::vector<Cluster> clusters;
    const int stations = 9;
    for (int i = 0; i < stations; ++i)
    {
        const double t = double(i) / (stations - 1);
        const GfVec3d middle(-0.12 + 0.3 * t + 0.16 * std::sin(3.0 * t + 0.5), 0.3 + 1.95 * std::pow(t, 0.9),
                             0.1 * std::sin(5.0 * t));
        const double r = 0.13 + 0.52 * std::pow(t, 1.25) * (1.0 - 0.28 * std::max(0.0, t - 0.8) / 0.2);
        Cluster cluster{{middle, 0.0}, {{middle, 0.72 * r}}};
        const int lobes = 5 + int(9.0 * t);
        for (int k = 0; k < lobes; ++k)
        {
            const double turn = 6.2831853 * (k + 0.8 * unit(random)) / lobes;
            const GfVec3d way = GfVec3d(std::cos(turn), -0.6 + 1.5 * unit(random), std::sin(turn)).GetNormalized();
            const Ball lobe{middle + way * r * (0.68 + 0.27 * unit(random)), r * (0.34 + 0.2 * unit(random))};
            cluster.balls.push_back(lobe);
            for (int small = 0; small < 4; ++small)
            {
                const GfVec3d out = (way + anyWay() * 0.9).GetNormalized();
                cluster.balls.push_back(
                    {lobe.middle + out * lobe.radius * (0.75 + 0.2 * unit(random)), lobe.radius * (0.38 + 0.17 * unit(random))});
            }
        }
        for (const Ball& ball : cluster.balls)
            cluster.reach.radius = std::max(cluster.reach.radius, (ball.middle - middle).GetLength() + ball.radius);
        clusters.push_back(std::move(cluster));
    }
    return clusters;
}

// A ball of the puff that moves, with how it moves and how thin its smoke is.
struct Drift
{
    GfVec3d velocity{0.0};
    double thin = 1.0;
};

double ease(double from, double to, double x)
{
    const double t = std::clamp((x - from) / (to - from), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

constexpr int kStations = 9;
constexpr double kRise = 0.085;  // of the stem a second
constexpr double kRoll = 0.9;    // radians a second

// The same puff at a time. Each cluster rises along the stem and grows, and comes again at the foot when it has left
// at the top. Its lobes go around a ring: out at the top, down at the outside and in below, as smoke that rises
// rolls. `thin` gets how much of each cluster's smoke is left, from 1 to 0 at the top.
std::vector<Cluster> movingPuff(int seed, double time, std::vector<double>* thin)
{
    std::vector<Cluster> clusters;
    for (int i = 0; i < kStations; ++i)
    {
        // Its own numbers, the same at every time.
        std::mt19937 random{uint32_t(seed) * 2654435761u + 17u + uint32_t(i) * 7919u};
        std::uniform_real_distribution<double> unit(0.0, 1.0);
        const auto anyWay = [&]() {
            GfVec3d way(2.0 * unit(random) - 1.0, 2.0 * unit(random) - 1.0, 2.0 * unit(random) - 1.0);
            return way.GetLength() > 1e-3 ? way.GetNormalized() : GfVec3d(0.0, 1.0, 0.0);
        };
        double t = double(i) / kStations + kRise * time;
        t -= std::floor(t);
        const GfVec3d middle(-0.12 + 0.3 * t + 0.16 * std::sin(3.0 * t + 0.5), 0.3 + 1.95 * std::pow(t, 0.9),
                             0.1 * std::sin(5.0 * t));
        const double gone = ease(0.78, 1.0, t);
        const double r = (0.13 + 0.52 * std::pow(t, 1.25)) * ease(0.0, 0.07, t) * (1.0 - 0.3 * gone);
        thin->push_back(1.0 - gone);
        Cluster cluster{{middle, 0.0}, {{middle, 0.72 * r}}};
        const int lobes = 7 + int(6.0 * unit(random));
        for (int k = 0; k < lobes; ++k)
        {
            const double turn = 6.2831853 * (k + 0.8 * unit(random)) / lobes + 0.15 * time;
            const GfVec3d out(std::cos(turn), 0.0, std::sin(turn));
            const double around = 6.2831853 * unit(random) - kRoll * time * (0.7 + 0.6 * unit(random));
            const double reach = 0.68 + 0.27 * unit(random);
            // On a ring around the middle, and around that ring.
            const GfVec3d place = middle + out * (0.42 * r * reach) +
                                  (out * std::cos(around) + GfVec3d(0.0, 1.0, 0.0) * std::sin(around)) * (0.5 * r * reach);
            const Ball lobe{place, r * (0.34 + 0.2 * unit(random))};
            cluster.balls.push_back(lobe);
            const GfVec3d way = (place - middle).GetLength() > 1e-6 ? (place - middle).GetNormalized() : out;
            for (int small = 0; small < 4; ++small)
            {
                const GfVec3d off = (way + anyWay() * 0.9).GetNormalized();
                cluster.balls.push_back(
                    {lobe.middle + off * lobe.radius * (0.75 + 0.2 * unit(random)), lobe.radius * (0.38 + 0.17 * unit(random))});
            }
        }
        for (const Ball& ball : cluster.balls)
            cluster.reach.radius = std::max(cluster.reach.radius, (ball.middle - middle).GetLength() + ball.radius);
        clusters.push_back(std::move(cluster));
    }
    return clusters;
}

template <class Grid>
typename Grid::ConstPtr gridOf(const openvdb::GridPtrVec& grids, const std::string& name)
{
    for (const openvdb::GridBase::Ptr& grid : grids)
        if (grid && grid->getName() == name)
            return openvdb::gridConstPtrCast<Grid>(grid);
    return nullptr;
}

}  // namespace

bool makeSmoke(const std::string& path, int size, int seed, std::string* error, double time, double rough)
{
    const int nx = size, ny = size * 3 / 2, nz = size;
    const double voxel = 2.0 / size;
    const bool moves = time >= 0.0;
    std::vector<double> thins;
    const std::vector<Cluster> clusters = moves ? movingPuff(seed, time, &thins) : puff(seed);
    // How each ball moves: where it is a little later, less where it was a little earlier.
    std::vector<std::vector<Drift>> drifts;
    if (moves)
    {
        const double span = 0.02;
        std::vector<double> unused;
        const std::vector<Cluster> before = movingPuff(seed, time - span, &unused), after = movingPuff(seed, time + span, &unused);
        for (size_t c = 0; c < clusters.size(); ++c)
        {
            std::vector<Drift> drift(clusters[c].balls.size());
            for (size_t b = 0; b < drift.size(); ++b)
            {
                const GfVec3d velocity = (after[c].balls[b].middle - before[c].balls[b].middle) / (2.0 * span);
                // A cluster that leaves at the top and comes again at the foot does not fly there.
                drift[b] = {velocity.GetLength() < 3.0 ? velocity : GfVec3d(0.0), thins[c]};
            }
            drifts.push_back(std::move(drift));
        }
    }
    const uint32_t moment = uint32_t(seed) + 100u + uint32_t(std::lround(std::max(time, 0.0) * 1000.0));
    // The fine shape of the smoke rises with it.
    const GfVec3d risen(0.0, moves ? 0.17 * time : 0.0, 0.0);
    std::vector<float> density(size_t(nx) * size_t(ny) * size_t(nz), 0.0f), heat(density.size(), 0.0f);
    std::vector<openvdb::Vec3f> flow(moves ? density.size() : 0, openvdb::Vec3f(0.0f));
    WorkParallelForN(size_t(nz), [&](size_t begin, size_t end) {
        for (size_t z = begin; z < end; ++z)
            for (int y = 0; y < ny; ++y)
                for (int x = 0; x < nx; ++x)
                {
                    const GfVec3d p(-1.0 + (x + 0.5) * voxel, (y + 0.5) * voxel, -1.0 + (double(z) + 0.5) * voxel);
                    double distance = 1e9;
                    const Drift* drift = nullptr;
                    for (size_t c = 0; c < clusters.size(); ++c)
                        if ((p - clusters[c].reach.middle).GetLength() < clusters[c].reach.radius + 0.1)
                            for (size_t b = 0; b < clusters[c].balls.size(); ++b)
                            {
                                const Ball& ball = clusters[c].balls[b];
                                const double here = (p - ball.middle).GetLength() - ball.radius;
                                if (here < distance)
                                {
                                    distance = here;
                                    drift = moves ? &drifts[c][b] : nullptr;
                                }
                            }
                    if (distance > 0.1)
                        continue;
                    const size_t i = (z * size_t(ny) + size_t(y)) * size_t(nx) + size_t(x);
                    // Smoke moves as the ball does that it belongs to, and so does the air next to it.
                    if (drift)
                        flow[i] = openvdb::Vec3f(float(drift->velocity[0]), float(drift->velocity[1]), float(drift->velocity[2]));
                    // The lobes are not quite round, and their borders are thin.
                    const GfVec3d q = p - risen;
                    distance += 0.02 * usdcc_npr::kNoiseScale * usdcc_npr::noise(q * 3.3, uint32_t(seed) + 1u) +
                                0.01 * usdcc_npr::kNoiseScale * usdcc_npr::noise(q * 8.0, uint32_t(seed) + 2u);
                    if (rough > 0.0)
                        distance += 0.1 * rough * usdcc_npr::kNoiseScale * usdcc_npr::noise(p * 6.0, moment);
                    const double inside = std::clamp(-distance / 0.05, 0.0, 1.0);
                    if (inside <= 0.0)
                        continue;
                    const double thin = (0.8 + 0.2 * usdcc_npr::kNoiseScale * usdcc_npr::noise(q * 5.0, uint32_t(seed) + 3u)) *
                                        (drift ? drift->thin : 1.0) *
                                        (rough > 0.0 ? std::max(0.0, 1.0 + rough * usdcc_npr::kNoiseScale * usdcc_npr::noise(p * 9.0, moment + 1u)) : 1.0);
                    density[i] = float(std::clamp(inside * thin, 0.0, 1.0));
                    // Hot at the foot of the stem, and less so higher up and further out.
                    const double out = std::hypot(p[0] + 0.1, p[2]);
                    const double hot = std::clamp(1.25 - p[1] / 0.95, 0.0, 1.0) * std::clamp(1.3 - out / 0.26, 0.0, 1.0) *
                                       (0.8 + 0.5 * usdcc_npr::kNoiseScale * usdcc_npr::noise(p * 6.0, uint32_t(seed) + 4u));
                    heat[i] = float(std::clamp(hot * inside, 0.0, 1.0));
                }
    });

    openvdb::initialize();
    const openvdb::CoordBBox box(openvdb::Coord(0), openvdb::Coord(nx - 1, ny - 1, nz - 1));
    const openvdb::math::Transform::Ptr transform = openvdb::math::Transform::createLinearTransform(voxel);
    transform->postTranslate(openvdb::Vec3d(-1.0 + 0.5 * voxel, 0.5 * voxel, -1.0 + 0.5 * voxel));
    openvdb::GridPtrVec grids;
    const std::pair<const char*, std::vector<float>*> parts[] = {{"density", &density}, {"temperature", &heat}};
    for (const auto& [name, values] : parts)
    {
        const openvdb::tools::Dense<float, openvdb::tools::LayoutXYZ> dense(box, values->data());
        const openvdb::FloatGrid::Ptr grid = openvdb::FloatGrid::create(0.0f);
        openvdb::tools::copyFromDense(dense, *grid, 0.0f);
        grid->setName(name);
        grid->setGridClass(openvdb::GRID_FOG_VOLUME);
        grid->setTransform(transform);
        grids.push_back(grid);
    }
    if (moves)
    {
        const openvdb::tools::Dense<openvdb::Vec3f, openvdb::tools::LayoutXYZ> dense(box, flow.data());
        const openvdb::Vec3fGrid::Ptr grid = openvdb::Vec3fGrid::create(openvdb::Vec3f(0.0f));
        openvdb::tools::copyFromDense(dense, *grid, openvdb::Vec3f(0.0f));
        grid->setName("vel");
        grid->setVectorType(openvdb::VEC_CONTRAVARIANT_RELATIVE);
        grid->setTransform(transform);
        grids.push_back(grid);
    }
    try
    {
        openvdb::io::File file(path);
        file.write(grids);
        file.close();
    }
    catch (const std::exception& e)
    {
        *error = e.what();
        return false;
    }
    return true;
}

bool readVolume(const std::string& path, const std::string& densityName, const std::string& heatName, int most,
                Volume* volume, std::string* report, const Volume* like)
{
    openvdb::initialize();
    const openvdb::GridPtrVecPtr grids = HioOpenVDBGridsFromAsset(path);
    if (!grids || grids->empty())
    {
        *report = "no grids in " + path;
        return false;
    }
    std::string names;
    for (const openvdb::GridBase::Ptr& grid : *grids)
        names += " " + grid->getName() + "(" + grid->valueType() + ")";

    openvdb::FloatGrid::ConstPtr density = gridOf<openvdb::FloatGrid>(*grids, densityName.empty() ? "density" : densityName);
    if (!density && densityName.empty())
        for (const openvdb::GridBase::Ptr& grid : *grids)
            if ((density = openvdb::gridConstPtrCast<openvdb::FloatGrid>(grid)))
                break;
    if (!density)
    {
        *report = "no grid of that name with one number a voxel. The file has:" + names;
        return false;
    }
    if (!density->transform().isLinear())
    {
        *report = "the grid " + density->getName() + " is not a box in the world: a frustum grid is not read";
        return false;
    }
    const openvdb::CoordBBox box = density->evalActiveVoxelBoundingBox();
    if (box.empty())
    {
        *report = "the grid " + density->getName() + " is empty";
        return false;
    }
    const openvdb::Coord dim = box.dim();
    const int stride = std::max(1, (std::max({dim.x(), dim.y(), dim.z()}) + most - 1) / most);
    for (int i = 0; i < 3; ++i)
        volume->size[i] = std::max(2, (dim[i] + stride - 1) / stride);
    const size_t count = size_t(volume->size[0]) * size_t(volume->size[1]) * size_t(volume->size[2]);
    volume->density.assign(count, 0.0f);

    // A level set is a distance: inside is smoke, and the border is a voxel wide.
    const bool isDistance = density->getGridClass() == openvdb::GRID_LEVEL_SET;
    const double voxel = density->voxelSize()[0];
    const auto read = [&](const openvdb::FloatGrid& grid, bool sameGrid, std::vector<float>* values) {
        WorkParallelForN(size_t(volume->size[2]), [&](size_t begin, size_t end) {
            const openvdb::FloatGrid::ConstAccessor accessor = grid.getConstAccessor();
            for (size_t z = begin; z < end; ++z)
                for (int y = 0; y < volume->size[1]; ++y)
                    for (int x = 0; x < volume->size[0]; ++x)
                    {
                        // The middle of the voxels that this one stands for.
                        const openvdb::Vec3d here(box.min().x() + (x + 0.5) * stride - 0.5,
                                                  box.min().y() + (y + 0.5) * stride - 0.5,
                                                  box.min().z() + (double(z) + 0.5) * stride - 0.5);
                        const openvdb::Vec3d place =
                            sameGrid ? here : grid.transform().worldToIndex(density->transform().indexToWorld(here));
                        (*values)[volume->index(x, y, int(z))] = openvdb::tools::BoxSampler::sample(accessor, place);
                    }
        });
    };
    read(*density, true, &volume->density);
    if (isDistance)
        for (float& value : volume->density)
            value = float(std::clamp(0.5 - 0.5 * double(value) / voxel, 0.0, 1.0));
    float most0 = 0.0f;
    for (const float value : volume->density)
        most0 = std::max(most0, value);
    if (most0 <= 0.0f)
    {
        *report = "the grid " + density->getName() + " has no smoke in it";
        return false;
    }
    volume->most = like ? like->most : most0;
    for (float& value : volume->density)
        value = std::clamp(value / volume->most, 0.0f, 1.0f);

    volume->heat.clear();
    openvdb::FloatGrid::ConstPtr heat;
    for (const std::string& name : heatName.empty() ? std::vector<std::string>{"temperature", "heat", "flame"}
                                                    : std::vector<std::string>{heatName})
        if ((heat = gridOf<openvdb::FloatGrid>(*grids, name)))
            break;
    if (heat && heat->transform().isLinear())
    {
        volume->heat.assign(count, 0.0f);
        read(*heat, false, &volume->heat);
        float hottest = 0.0f;
        for (const float value : volume->heat)
            hottest = std::max(hottest, value);
        volume->hottest = like && like->hottest > 0.0f ? like->hottest : hottest;
        if (hottest > 0.0f)
            for (float& value : volume->heat)
                value = std::clamp(value / volume->hottest, 0.0f, 1.0f);
        else
            volume->heat.clear();
    }

    // How it moves, if the file says: `vel` is what Houdini writes, `v` what others do.
    for (std::vector<float>& values : volume->velocity)
        values.clear();
    openvdb::Vec3fGrid::ConstPtr flow;
    for (const char* name : {"vel", "v", "velocity"})
        if ((flow = gridOf<openvdb::Vec3fGrid>(*grids, name)))
            break;
    if (flow && flow->transform().isLinear())
    {
        for (std::vector<float>& values : volume->velocity)
            values.assign(count, 0.0f);
        WorkParallelForN(size_t(volume->size[2]), [&](size_t begin, size_t end) {
            const openvdb::Vec3fGrid::ConstAccessor accessor = flow->getConstAccessor();
            for (size_t z = begin; z < end; ++z)
                for (int y = 0; y < volume->size[1]; ++y)
                    for (int x = 0; x < volume->size[0]; ++x)
                    {
                        const openvdb::Vec3d here(box.min().x() + (x + 0.5) * stride - 0.5,
                                                  box.min().y() + (y + 0.5) * stride - 0.5,
                                                  box.min().z() + (double(z) + 0.5) * stride - 0.5);
                        const openvdb::Vec3f value = openvdb::tools::BoxSampler::sample(
                            accessor, flow->transform().worldToIndex(density->transform().indexToWorld(here)));
                        for (int axis = 0; axis < 3; ++axis)
                            volume->velocity[axis][volume->index(x, y, int(z))] = value[axis];
                    }
        });
    }

    const auto world = [&](double x, double y, double z) {
        const openvdb::Vec3d p = density->transform().indexToWorld(
            openvdb::Vec3d(box.min().x() + (x + 0.5) * stride - 0.5, box.min().y() + (y + 0.5) * stride - 0.5,
                           box.min().z() + (z + 0.5) * stride - 0.5));
        return GfVec3d(p.x(), p.y(), p.z());
    };
    const GfVec3d origin = world(0, 0, 0), ex = world(1, 0, 0) - origin, ey = world(0, 1, 0) - origin,
                  ez = world(0, 0, 1) - origin;
    volume->toWorld.Set(ex[0], ex[1], ex[2], 0.0, ey[0], ey[1], ey[2], 0.0, ez[0], ez[1], ez[2], 0.0, origin[0],
                        origin[1], origin[2], 1.0);

    *report = "grids:" + names + "\nread " + density->getName() + ": " + std::to_string(dim.x()) + " x " +
              std::to_string(dim.y()) + " x " + std::to_string(dim.z()) + " voxels" +
              (stride > 1 ? ", every " + std::to_string(stride) + "th" : std::string()) +
              (isDistance ? ", a level set" : "") + (volume->heat.empty() ? "" : ", with " + heat->getName()) +
              (volume->velocity[0].empty() ? "" : ", and how it moves from " + flow->getName());
    return true;
}
