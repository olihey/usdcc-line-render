// Smoke in a picture: its outlines, areas of paint for its tones, and the lines it hides. All of it is strokes, which
// go the same way as any others from here on.
#pragma once

#include "core/frame.h"
#include "core/scene.h"
#include "core/stroke.h"

#include <pxr/usd/sdf/path.h>

#include <functional>
#include <map>
#include <string>

namespace usdcc_npr {

struct VolumeStats
{
    size_t volumes = 0;             // in the picture
    size_t lines = 0, areas = 0;    // strokes for their outlines, and for their paint
    size_t marks = 0;               // and for their marks
    // Of the paint, those that the smoke carries along, how many of them are new in this frame, and of how many volumes
    // all are, because no frame is known that this one could go on from.
    size_t carried = 0, fresh = 0, anew = 0;
    std::string problem;  // with the file that keeps their places
    // Of each of the scene's volumes, or of its first instance: see Smoke. 0 for one without smoke.
    std::map<pxr::SdfPath, double> strengths;
    std::map<pxr::SdfPath, double> hottest;  // the same of those with something hot
};

// Takes out the parts of the strokes that the scene's volumes hide, or gives them the style of hidden lines, and adds
// the strokes of the volumes themselves. This comes before addUnderlines(). A line is hidden where more than half of
// it is, which is also where smoke has its border.
//
// Lines in a mirror are hidden by smoke before the mirror, and not by what is in it, nor is smoke seen there.
// False when `cancelled` stopped it. It is asked from more than one thread.
bool addVolumes(Scene& scene, const Frame& frame, const std::function<bool()>& cancelled, StyleTable* styles,
                Strokes* strokes, VolumeStats* stats);

}  // namespace usdcc_npr
