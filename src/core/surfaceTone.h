// How dark surfaces are, for what a pen draws on them: from one light, the shadows in it, how open a place is, and how
// bright its material is as far as MarkEdits::material says. First
// one look at each pixel says where on which surface it is. Then the tone is found, which takes most of the time, for all
// pixels or only for those that matter.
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

// Finds the places for a scene that is committed for the frame. `wanted` says of each of its instances whether its tone
// is asked for: the others only hide what is behind them, and throw shadows unless Instance::shades says no.
//
// `frame` may show another part of the picture than the one the scene was committed for, or show it with more pixels.
// `cancelled` is asked from more than one thread. False if it says yes: what is found is of no use then.
bool findSurfaces(const Scene& scene, const Frame& frame, const std::vector<char>& wanted,
                  const std::function<bool()>& cancelled, SurfaceTone* tone);

// How light a material looks, from 0 to 1, for its brightness as Instance has it. White paint is as light as paper.
double lightnessOf(double brightness);

// Rays around a place that say how open it is. With fewer the tone has more grain.
inline constexpr int kToneRays = 24, kPreviewToneRays = 8;

// Finds how dark the places are that findSurfaces() has found for the same scene, frame and instances. `where` says for
// each pixel whether its tone is asked for, and the others stay 0. If it is empty, all are.
//
// `light` goes towards the light, in the world. Without it the light is that of paint and smoke, which comes from the
// upper left in front of the picture, and goes with the camera.
//
// What is clear throws no shadow if some instance has marks.
bool findSurfaceTone(const Scene& scene, const Frame& frame, const std::vector<char>& wanted,
                     const std::optional<pxr::GfVec3d>& light, int rays, const std::vector<char>& where,
                     const std::function<bool()>& cancelled, SurfaceTone* tone);

}  // namespace usdcc_npr
