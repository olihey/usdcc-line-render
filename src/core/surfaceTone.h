// How dark surfaces are, for what a pen draws on them: from one light, the shadows in it, and how open a place is. One
// look at each pixel says that, and where on which surface it is.
#pragma once

#include "core/frame.h"
#include "core/shapes.h"

#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec3f.h>

#include <functional>
#include <optional>
#include <vector>

namespace usdcc_npr {

class Scene;

// Of the pixels of a frame's image.
struct SurfaceTone
{
    // What is seen through the middle of a pixel. Nothing if `instance` is -1, as where something clear is before it.
    struct Place
    {
        int instance = -1, triangle = -1;
        pxr::GfVec3f own{0.0f};  // where on it, in the space of the mesh
        float depth = 1.0f;      // as an image has it
        // Which way it faces there, in the world and on the side that is seen: that of the round shape a coarse mesh
        // stands for. Only of what is asked for.
        pxr::GfVec3f normal{0.0f};
    };

    int width = 0, height = 0;
    std::vector<Place> places;
    // From 0 in full light to 1 where none gets to. 0 where there is nothing, or something that nobody asked for.
    Field dark;

    const Place& at(int x, int y) const { return places[size_t(y) * size_t(width) + size_t(x)]; }
};

// Finds all that for a scene that is committed for the frame. `wanted` says of each of its instances whether its tone
// is asked for: the others only hide what is behind them, and throw shadows unless Instance::shades says no.
//
// `light` goes towards the light, in the world. Without it the light is that of paint and smoke, which comes from the
// upper left in front of the picture, and goes with the camera.
//
// What is clear throws no shadow if some instance has marks. `frame` may show another part of the picture than the one
// the scene was committed for, or show it with more pixels. `cancelled` is asked from more than one thread. False if it
// says yes: the tone is of no use then.
bool findSurfaceTone(const Scene& scene, const Frame& frame, const std::vector<char>& wanted,
                     const std::optional<pxr::GfVec3d>& light, const std::function<bool()>& cancelled,
                     SurfaceTone* tone);

}  // namespace usdcc_npr
