// Smoke, fire and the like: numbers in a box of voxels. Whoever has a file or a simulation fills one in.
#pragma once

#include "core/style.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/tf/token.h>
#include <pxr/usd/sdf/path.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <vector>

namespace ulr {

struct Volume
{
    // Voxels along each axis: 2 or more, or there is nothing to see. Smoke that goes up to the sides of the box is
    // cut off there.
    int size[3] = {0, 0, 0};
    std::vector<float> density;  // for each voxel, x first. 0 or less is none
    std::vector<float> heat;     // the same in any unit, or empty if nothing is hot. 0 or less is cold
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

// How smoke is painted.
struct VolumeLook
{
    enum class Fill
    {
        kNone,    // only its outlines are drawn
        kShapes,  // each tone is an area of one color
    };
    Fill fill = Fill::kNone;
    // What it is filled with: the medium of this style and the numbers of that, its opacity, and its width for the
    // brush. Empty for ink. What a style says of a hand is for lines, and does nothing here.
    pxr::SdfPath style;
    // Of the tones, from shadow to light. Linear.
    std::vector<pxr::GfVec3f> colors = {pxr::GfVec3f(0.045f, 0.06f, 0.11f), pxr::GfVec3f(0.25f, 0.29f, 0.38f),
                                        pxr::GfVec3f(0.80f, 0.78f, 0.72f)};
    pxr::GfVec3f hotColor = pxr::GfVec3f(1.0f, 0.75f, 0.35f);
    // How lit smoke is, from 0 to 1, where one tone ends and the next one begins: one less than there are tones.
    std::vector<float> cuts = {0.3f, 0.5f};
    double strength = 0.0;  // see Smoke. 0 finds one for each picture
    double hottest = 0.0;   // what counts as hot as can be, in the unit of the heat. 0 for the hottest place there is
    // Pixels by which the tones are blurred before they are cut, in a picture as high as
    // StyleSettings::referenceHeight.
    float smooth = 2.2f;
};

struct VolumePlacement
{
    std::vector<pxr::GfMatrix4d> instances;
    // For its lines: the border of the smoke is an outline, and those between its tones are creases. What styles the
    // instances ask for, and which of these each instance does.
    std::vector<StyleBinding> styles;
    std::vector<int> instanceStyles;
    int primId = -1;
    pxr::TfToken renderTag;
    VolumeLook look;
    // The same smoke a frame before and after, or null. The tones are a mix of all there are, so that what is there for
    // one frame only does not flicker.
    std::shared_ptr<const Volume> before, after;
};

}  // namespace ulr
