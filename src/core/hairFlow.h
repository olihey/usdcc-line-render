// Long hair in a picture. Its strands hang far away from where they start, so how the skin faces there says nothing
// about them (see strandLines.h). Its lines are found in a picture of all strands instead.
#pragma once

#include "core/frame.h"
#include "core/scene.h"
#include "core/strandLines.h"
#include "core/stroke.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/rect2i.h>

#include <functional>
#include <vector>

namespace usdcc_npr {

// The hair that is seen at each pixel of a part of the picture.
struct HairPixels
{
    struct Pixel
    {
        int primId = -1, instanceId = -1, elementId = -1;
        float depth = 1.0f;
    };
    pxr::GfRect2i window;
    std::vector<Pixel> all;  // row by row, from the lowest. None if there is no such hair
};

// Adds the strokes of the scene's curves that are long hair (see isLongHair()), which has to be committed for the
// frame. They are authored lines in the style of their prim:
//
// - The border of the hair, where there is no body before it: that has its own lines.
// - Lines on some of the strands, its guides, where they are not under others: at the edge of a lock, where the hair
//   beside it is much deeper, and along the flow where the hair is dark. Where it shines there is none.
//
// With StrandLook::Draw::kLocks the last of these are others: the outlines of whole locks (see locks.h) where what is beside
// them is deeper, and lines along them where the hair is dark. The border goes only where no such outline is near.
//
// Every guide has room around it that is always the same. It is drawn where that room is wide enough in the picture, and
// gets thin before it goes. So what is drawn of one never depends on another, or on any other picture.
//
// Hair hides the strokes that are there already and lie behind it, as surfaces hide lines. Adds to `stats`. `pixels` may
// be null.
//
// False when `cancelled` stopped it. It is asked from more than one thread.
bool addHairFlow(const Scene& scene, const Frame& frame, const std::function<bool()>& cancelled, StyleTable* styles,
                 Strokes* strokes, StrandStats* stats, HairPixels* pixels);

}  // namespace usdcc_npr
