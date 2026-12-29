// Smoke, fire and the like: numbers in a box of voxels. Whoever has a file or a simulation fills one in.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/vec3d.h>

#include <algorithm>
#include <cstddef>
#include <vector>

namespace ulr {

struct Volume
{
    // Voxels along each axis: 2 or more, or there is nothing to see. Smoke that goes up to the sides of the box is
    // cut off there.
    int size[3] = {0, 0, 0};
    std::vector<float> density;  // for each voxel, x first. 0 or less is none
    std::vector<float> heat;     // the same, from 0 to 1, or empty if nothing is hot
    // From the voxels' numbers, which are where their middles are, to the object's space.
    pxr::GfMatrix4d toObject{1.0};

    size_t index(int x, int y, int z) const
    {
        return (size_t(z) * size_t(size[1]) + size_t(y)) * size_t(size[0]) + size_t(x);
    }

    bool isValid() const
    {
        return size[0] > 1 && size[1] > 1 && size[2] > 1 &&
               density.size() == size_t(size[0]) * size_t(size[1]) * size_t(size[2]) &&
               (heat.empty() || heat.size() == density.size());
    }

    // Of one of the above, between the voxels around a place. 0 outside the box.
    float at(const std::vector<float>& values, const pxr::GfVec3d& p) const
    {
        int cell[3];
        float t[3];
        for (int i = 0; i < 3; ++i)
        {
            if (!(p[i] >= 0.0 && p[i] <= double(size[i] - 1)))
                return 0.0f;
            cell[i] = std::min(int(p[i]), size[i] - 2);
            t[i] = float(p[i] - double(cell[i]));
        }
        const float* v = &values[index(cell[0], cell[1], cell[2])];
        const size_t row = size_t(size[0]), slab = row * size_t(size[1]);
        const auto along = [&](size_t first) { return v[first] + (v[first + 1] - v[first]) * t[0]; };
        const float front = along(0) + (along(row) - along(0)) * t[1];
        const float back = along(slab) + (along(slab + row) - along(slab)) * t[1];
        return front + (back - front) * t[2];
    }
};

}  // namespace ulr
