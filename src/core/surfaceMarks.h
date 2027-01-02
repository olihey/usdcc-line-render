// Marks of a pen on solid surfaces, which show light and form as those on smoke do. They are fixed to the object: a line
// is where a plane cuts through it, so it stays where it is when the camera moves. How many planes there are goes by
// their distance in the picture.
#pragma once

#include "core/cutPaper.h"
#include "core/frame.h"
#include "core/stroke.h"

#include <pxr/base/gf/vec3f.h>

#include <cstddef>
#include <functional>
#include <vector>

namespace usdcc_npr {

class Scene;

// What goes where a prim says nothing else. The spacing is in pixels, as lengths of a style are. The axis is up more than
// anything else, and along no side of a box.
inline constexpr float kUsualMarkSpacing = 9.0f;
inline const pxr::GfVec3f kUsualMarkAxis(0.28f, 0.9f, 0.33f);

// What is at a pixel where a surface is painted or cut out of paper.
struct SeenSurface
{
    float depth = 1.0f;
    int primId = -1, instanceId = -1, elementId = -1;
};

// Adds the marks that the instances of a scene ask for, which has to be committed for the frame. Without any the strokes
// stay as they are. They are areas, so they lie under all lines, and under all that fills smoke.
//
// They are found on a picture that has `fineness` times as many pixels along each side as the frame.
// Surfaces that are cut paper are no strokes: `paper` gets them, as shapes if it `wantsShapes` and else as a picture.
//
// `styleBases` is the first style of each of the instances, for how wide their outlines are. `count` is the number of
// them. `seen` gets one for each pixel of the frame if anything is painted. It is only for a fineness of 1. False when `cancelled` stopped it, which is asked from more than one thread.
bool addSurfaceMarks(const Scene& scene, const Frame& frame, double fineness, const std::vector<int>& styleBases,
                     const std::function<bool()>& cancelled, StyleTable* styles, Strokes* strokes, size_t* count,
                     std::vector<SeenSurface>* seen = nullptr, CutPaper* paper = nullptr, bool wantsShapes = false);

}  // namespace usdcc_npr
