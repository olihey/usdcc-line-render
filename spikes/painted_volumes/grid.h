// A volume as the spike works with it: every voxel in a row, with its place in the world. OpenVDB is only in grid.cpp.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/vec3d.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

struct Volume
{
    int size[3] = {0, 0, 0};
    std::vector<float> density;  // from 0 to 1, x first
    std::vector<float> heat;     // the same, or empty if the file has no grid for it
    // How the smoke moves, in the world's units a second along each of the world's axes. Empty if the file does not say.
    std::vector<float> velocity[3];
    // What the file's densest and hottest voxels had, by which the numbers above were divided.
    float most = 0.0f, hottest = 0.0f;
    // A voxel's place in the world is its three numbers as a row, with a 1 behind them, times this.
    pxr::GfMatrix4d toWorld{1.0};

    size_t index(int x, int y, int z) const
    {
        return (size_t(z) * size_t(size[1]) + size_t(y)) * size_t(size[0]) + size_t(x);
    }

    // Between the voxels around a place. 0 outside.
    float at(const std::vector<float>& values, const pxr::GfVec3d& p) const
    {
        const double fx = std::floor(p[0]), fy = std::floor(p[1]), fz = std::floor(p[2]);
        const int x = int(fx), y = int(fy), z = int(fz);
        if (x < 0 || y < 0 || z < 0 || x + 1 >= size[0] || y + 1 >= size[1] || z + 1 >= size[2])
            return 0.0f;
        const float tx = float(p[0] - fx), ty = float(p[1] - fy), tz = float(p[2] - fz);
        const float* v = &values[index(x, y, z)];
        const size_t row = size_t(size[0]), slab = row * size_t(size[1]);
        const float a = v[0] + (v[1] - v[0]) * tx, b = v[row] + (v[row + 1] - v[row]) * tx;
        const float c = v[slab] + (v[slab + 1] - v[slab]) * tx, d = v[slab + row] + (v[slab + row + 1] - v[slab + row]) * tx;
        const float front = a + (b - a) * ty, back = c + (d - c) * ty;
        return front + (back - front) * tz;
    }
};

// Writes a file with a puff of smoke in it that rises and opens into a head: the grids `density` and `temperature`,
// `size` voxels wide. False with a reason if that fails.
// With a `time` in seconds the puff moves: it rises along its stem, new smoke comes at its foot, its lobes roll
// outwards and its head thins away. Then the file also has `vel`, as a simulation would write it. `rough` is how
// much of the smoke is other in every frame, as that of a simulation with too few steps is: 0.3 is a lot.
bool makeSmoke(const std::string& path, int size, int seed, std::string* error, double time = -1.0, double rough = 0.0);

// Reads a grid of a file, through OpenUSD's own way to OpenVDB, as a delegate would. An empty name is `density`, or
// the first grid of numbers. A grid with more than `most` voxels along a side is read coarser. `report` gets what
// was read, or why nothing was. With `like`, a frame read before, the numbers are divided by what that one's were:
// the same smoke is then as dense in every frame.
bool readVolume(const std::string& path, const std::string& densityName, const std::string& heatName, int most,
                Volume* volume, std::string* report, const Volume* like = nullptr);
