// Smoke from OpenVDB files. Nothing else in the delegate knows that library.
#pragma once

#include "core/volume.h"

#include <pxr/pxr.h>

#include <memory>
#include <optional>
#include <string>

PXR_NAMESPACE_OPEN_SCOPE

struct HdUsdccNprVdbGrid
{
    std::string file;  // resolved
    std::string name;  // empty for the first one that has a number for each voxel
    int index = 0;     // among those of this name

    bool operator==(HdUsdccNprVdbGrid const& other) const
    {
        return file == other.file && name == other.name && index == other.index;
    }
};

struct HdUsdccNprVdbSmoke
{
    HdUsdccNprVdbGrid density;
    std::optional<HdUsdccNprVdbGrid> heat, velocity;
    int resolution = 0;  // the most voxels along a side: a finer grid is read in larger steps

    bool operator==(HdUsdccNprVdbSmoke const& other) const
    {
        return density == other.density && heat == other.heat && velocity == other.velocity &&
               resolution == other.resolution;
    }
};

// The density and the heat are those of the file, but for a level set, which has 1 inside. Null if there is no smoke,
// and `problem` says why unless that is just how the file is.
std::shared_ptr<const usdcc_npr::Volume> HdUsdccNprReadVdb(HdUsdccNprVdbSmoke const& smoke, std::string* problem);

PXR_NAMESPACE_CLOSE_SCOPE
