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
#include <string>
#include <vector>

namespace usdcc_npr {

// How smoke moves, on a grid that is coarser than that of the smoke: it takes strokes along, and those are large.
struct Flow
{
    int size[3] = {0, 0, 0};
    double step = 1.0;  // voxels of the volume from one to the next. The first one is at the volume's first voxel
    std::vector<pxr::GfVec3f> ways;  // for each, x first: how far in a second, in the object's space

    bool isValid() const
    {
        return size[0] > 0 && size[1] > 0 && size[2] > 0 && step > 0.0 &&
               ways.size() == size_t(size[0]) * size_t(size[1]) * size_t(size[2]);
    }
    // At a place among the volume's voxels, or the one in the box that is nearest to it.
    pxr::GfVec3f at(const pxr::GfVec3d& p) const
    {
        size_t low[3], high[3];
        float t[3];
        for (int i = 0; i < 3; ++i)
        {
            const double x = std::clamp(p[i] / step, 0.0, double(size[i] - 1));
            low[i] = size_t(x);
            high[i] = std::min(low[i] + 1, size_t(size[i] - 1));
            t[i] = float(x - double(low[i]));
        }
        pxr::GfVec3f way(0.0f);
        for (int corner = 0; corner < 8; ++corner)
        {
            const size_t x = corner & 1 ? high[0] : low[0], y = corner & 2 ? high[1] : low[1],
                         z = corner & 4 ? high[2] : low[2];
            way += ways[(z * size_t(size[1]) + y) * size_t(size[0]) + x] * (corner & 1 ? t[0] : 1.0f - t[0]) *
                   (corner & 2 ? t[1] : 1.0f - t[1]) * (corner & 4 ? t[2] : 1.0f - t[2]);
        }
        return way;
    }
};

struct Volume
{
    // Voxels along each axis: 2 or more, or there is nothing to see. Smoke that goes up to the sides of the box is
    // cut off there.
    int size[3] = {0, 0, 0};
    std::vector<float> density;  // for each voxel, x first. 0 or less is none
    std::vector<float> heat;     // the same in any unit, or empty if nothing is hot. 0 or less is cold
    // If this is set the heat is light: how much of it a voxel gives off over a length of 1 in the scene. Of that,
    // smoke with a density of 1 swallows all but exp(-dims) over the same length.
    bool glows = false;
    float dims = 0.0f;
    Flow flow;                   // without a size if nothing says how it moves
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
        kStrokes,  // strokes of a brush that the smoke carries along, each in the tone of its place
    };
    Fill fill = Fill::kNone;
    // What it is filled with: the medium of this style and the numbers of that, its opacity, and its width for the
    // brush. Empty for ink. What a style says of a hand is for lines, and does nothing here.
    pxr::SdfPath style;
    // Of the tones, from shadow to light. Linear.
    std::vector<pxr::GfVec3f> colors = {pxr::GfVec3f(0.045f, 0.06f, 0.11f), pxr::GfVec3f(0.25f, 0.29f, 0.38f),
                                        pxr::GfVec3f(0.80f, 0.78f, 0.72f)};
    // Of what is hot, from cool to hot, and how hot it is, from 0 to 1, where each of them begins: as many. Anything
    // cooler than the first is smoke. Strokes have the colors in between, too.
    std::vector<pxr::GfVec3f> heatColors = {pxr::GfVec3f(1.0f, 0.75f, 0.35f)};
    std::vector<float> heatCuts = {0.42f};
    // How lit smoke is, from 0 to 1, where one tone ends and the next one begins: one less than there are tones.
    std::vector<float> cuts = {0.3f, 0.5f};
    double strength = 0.0;  // see Smoke. 0 finds one for each picture
    // What counts as hot as can be, in the unit of the heat. 0 for the hottest place there is. Not for what glows.
    double hottest = 0.0;
    // Pixels by which the tones are blurred before they are cut, in a picture as high as
    // StyleSettings::referenceHeight.
    float smooth = 2.2f;
    // Of strokes: how many of them lie over each other, on average, and the file that keeps where they are in each
    // frame. That may be empty (see PlaceBook).
    float strokes = 8.0f;
    std::string places;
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

}  // namespace usdcc_npr
