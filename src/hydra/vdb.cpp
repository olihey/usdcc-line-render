#include "hydra/vdb.h"

#include <pxr/base/work/loops.h>
#include <pxr/imaging/hioOpenVDB/vdbAssetInterface.h>
#include <pxr/usd/ar/asset.h>
#include <pxr/usd/ar/resolvedPath.h>
#include <pxr/usd/ar/resolver.h>

#include <openvdb/io/Stream.h>
#include <openvdb/openvdb.h>
#include <openvdb/tools/Interpolation.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <istream>
#include <stdexcept>
#include <streambuf>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

// The bytes of a file. Nothing is read or looked for outside of them.
class Bytes : public std::streambuf
{
public:
    Bytes(char const* bytes, size_t count)
    {
        char* const start = const_cast<char*>(bytes);  // It is only read
        setg(start, start, start + count);
    }

protected:
    pos_type seekoff(off_type offset, std::ios_base::seekdir from, std::ios_base::openmode) override
    {
        const off_type size = egptr() - eback();
        const off_type start = from == std::ios_base::beg ? 0 : from == std::ios_base::cur ? gptr() - eback() : size;
        if (offset < -start || offset > size - start)
            return pos_type(off_type(-1));
        setg(eback(), eback() + start + offset, egptr());
        return pos_type(start + offset);
    }

    pos_type seekpos(pos_type place, std::ios_base::openmode mode) override
    {
        return seekoff(off_type(place), std::ios_base::beg, mode);
    }
};

// As HioOpenVDBGridsFromAsset, but it throws where a file ends too early. OpenVDB does not look for that: it goes on
// with whatever is in the memory as the number of what comes next, which can take all the memory there is.
openvdb::GridPtrVecPtr ReadGrids(std::string const& file)
{
    std::shared_ptr<ArAsset> const asset = ArGetResolver().OpenAsset(ArResolvedPath(file));
    if (!asset)
        return nullptr;
    if (auto const* const own = dynamic_cast<HioOpenVDBArAssetInterface const*>(asset.get()))
        return own->GetGrids();
    std::shared_ptr<const char> const buffer = asset->GetBuffer();
    if (!buffer)
        return nullptr;
    Bytes bytes(buffer.get(), asset->GetSize());
    std::istream stream(&bytes);
    stream.exceptions(std::ios_base::failbit | std::ios_base::badbit);
    openvdb::GridPtrVecPtr grids;
    try
    {
        // At once: else it reads from a copy of the file that it makes, and does not look for the end of that.
        grids = openvdb::io::Stream(stream, /* delayLoad = */ false).getGrids();
    }
    catch (std::ios_base::failure const&)
    {
        throw std::runtime_error("it ends too early");
    }
    // In the order in which OpenVDB has those of a copy, and so Storm.
    if (grids)
        std::stable_sort(grids->begin(), grids->end(), [](openvdb::GridBase::Ptr const& a,
                                                          openvdb::GridBase::Ptr const& b) {
            return a && b && a->getName() < b->getName();
        });
    return grids;
}

// Of the grids in a file. The same rules as Storm's.
openvdb::FloatGrid::ConstPtr FindGrid(openvdb::GridPtrVec const& grids, HdUlrVdbGrid const& asked)
{
    int index = 0;
    for (openvdb::GridBase::Ptr const& grid : grids)
    {
        if (!grid || (!asked.name.empty() && grid->getName() != asked.name))
            continue;
        openvdb::FloatGrid::ConstPtr const found = openvdb::gridConstPtrCast<openvdb::FloatGrid>(grid);
        // Without a name the others do not count.
        if (!found && asked.name.empty())
            continue;
        if (index++ == std::max(asked.index, 0))
            return found;
    }
    return nullptr;
}

std::string NamesOf(openvdb::GridPtrVec const& grids)
{
    std::string names;
    for (openvdb::GridBase::Ptr const& grid : grids)
        if (grid)
            names += (names.empty() ? "" : ", ") + grid->getName() + " (" + grid->valueType() + ")";
    return names.empty() ? "none" : names;
}

// The voxels of a volume as places in a grid.
struct Steps
{
    openvdb::Coord start;
    int size = 1;  // voxels of the grid for one of the volume

    openvdb::Vec3d at(double x, double y, double z) const
    {
        // The middle of the voxels that this one stands for.
        const double middle = 0.5 * double(size) - 0.5;
        return {start.x() + x * size + middle, start.y() + y * size + middle, start.z() + z * size + middle};
    }
};

// A grid at the places of the volume's voxels, which `steps` has in the grid `from`.
std::vector<float> Sample(openvdb::FloatGrid const& grid, openvdb::FloatGrid const& from, Steps const& steps,
                          ulr::Volume const& volume)
{
    std::vector<float> values(size_t(volume.size[0]) * size_t(volume.size[1]) * size_t(volume.size[2]));
    WorkParallelForN(size_t(volume.size[2]), [&](size_t begin, size_t end) {
        const openvdb::FloatGrid::ConstAccessor accessor = grid.getConstAccessor();
        for (size_t z = begin; z < end; ++z)
            for (int y = 0; y < volume.size[1]; ++y)
                for (int x = 0; x < volume.size[0]; ++x)
                {
                    openvdb::Vec3d place = steps.at(x, y, double(z));
                    if (&grid != &from)
                        place = grid.transform().worldToIndex(from.transform().indexToWorld(place));
                    const float value = openvdb::tools::BoxSampler::sample(accessor, place);
                    values[volume.index(x, y, int(z))] = std::isfinite(value) ? value : 0.0f;
                }
    });
    return values;
}

std::shared_ptr<const ulr::Volume> Read(HdUlrVdbSmoke const& smoke, std::string* problem)
{
    openvdb::initialize();
    openvdb::GridPtrVecPtr const grids = ReadGrids(smoke.density.file);
    if (!grids)
    {
        *problem = "'" + smoke.density.file + "' cannot be read";
        return nullptr;
    }
    openvdb::FloatGrid::ConstPtr const density = FindGrid(*grids, smoke.density);
    if (!density)
    {
        *problem = "'" + smoke.density.file + "' has no grid '" + smoke.density.name +
                   "' with one number for each voxel. There are: " + NamesOf(*grids);
        return nullptr;
    }
    if (!density->transform().isLinear())
    {
        *problem = "the grid '" + density->getName() + "' in '" + smoke.density.file +
                   "' is not a box in space, but the view of a camera";
        return nullptr;
    }
    openvdb::CoordBBox box = density->evalActiveVoxelBoundingBox();
    // As a simulation has it before its first smoke.
    if (box.empty())
        return nullptr;

    auto volume = std::make_shared<ulr::Volume>();
    // Smoke fades beyond its last voxel, and is not cut off there. So there is one more on each side.
    const int most = std::max(smoke.resolution, 4) - 2;
    Steps steps;
    steps.size = std::max(1, (std::max({box.dim().x(), box.dim().y(), box.dim().z()}) + most - 1) / most);
    steps.start = box.min().offsetBy(-steps.size);
    for (int i = 0; i < 3; ++i)
        volume->size[i] = (box.dim()[i] + steps.size - 1) / steps.size + 2;
    volume->density = Sample(*density, *density, steps, *volume);
    if (density->getGridClass() == openvdb::GRID_LEVEL_SET)
    {
        // A distance to the surface, less than 0 inside. The border is two voxels wide.
        const float voxel = float(density->voxelSize()[0]) * float(steps.size);
        for (float& value : volume->density)
            value = std::clamp(0.5f - 0.5f * value / voxel, 0.0f, 1.0f);
    }

    if (smoke.heat)
    {
        openvdb::GridPtrVecPtr const others =
            smoke.heat->file == smoke.density.file ? grids : ReadGrids(smoke.heat->file);
        openvdb::FloatGrid::ConstPtr const heat = others ? FindGrid(*others, *smoke.heat) : nullptr;
        if (heat && heat->transform().isLinear())
            volume->heat = Sample(*heat, *density, steps, *volume);
        else  // The smoke is there without it.
            *problem = "'" + smoke.heat->file + "' has no grid '" + smoke.heat->name +
                       "' for what is hot. There are: " + (others ? NamesOf(*others) : "none");
    }

    const auto placeOf = [&](double x, double y, double z) {
        const openvdb::Vec3d p = density->transform().indexToWorld(steps.at(x, y, z));
        return GfVec3d(p.x(), p.y(), p.z());
    };
    const GfVec3d origin = placeOf(0, 0, 0);
    volume->toObject.SetIdentity();
    volume->toObject.SetRow3(0, placeOf(1, 0, 0) - origin);
    volume->toObject.SetRow3(1, placeOf(0, 1, 0) - origin);
    volume->toObject.SetRow3(2, placeOf(0, 0, 1) - origin);
    volume->toObject.SetRow3(3, origin);
    return volume;
}

}  // namespace

std::shared_ptr<const ulr::Volume> HdUlrReadVdb(HdUlrVdbSmoke const& smoke, std::string* problem)
{
    // OpenVDB throws at a file that is none of its own, or a broken one.
    try
    {
        return Read(smoke, problem);
    }
    catch (std::exception const& error)
    {
        *problem = "'" + smoke.density.file + "' cannot be read: " + error.what();
        return nullptr;
    }
}

PXR_NAMESPACE_CLOSE_SCOPE
