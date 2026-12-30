// What a painter makes of the shape of smoke: borders that are torn, round or pointed, and facets with straight sides.
#pragma once

#include "core/shapes.h"
#include "core/volume.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/vec2f.h>

#include <cstdint>
#include <functional>
#include <vector>

namespace usdcc_npr {

// Lengths are pixels of the picture.
struct EdgeLook
{
    VolumeLook::Edge edge = VolumeLook::Edge::kSmooth;
    float size = 30.0f, amount = 0.5f;
    pxr::GfVec2f anchor{0.0f};  // the place that everything is counted from
};

// How far a border like that gets beyond the one it is made from, at most.
float reachOf(const EdgeLook& look);

// A shape, which is where a field is above 0, with another border: how far inside it a pixel is, in pixels, below 0
// outside. All of it changes evenly with the shape, so nothing jumps from frame to frame. `wayAt` says for a place where
// tongues point to, one long.
Field withEdge(const Field& shape, const EdgeLook& look, const std::function<pxr::GfVec2f(const pxr::GfVec2f&)>& wayAt);

// Triangles that fill a picture. Their corners lie a little off the places of a grid, always the same ones.
class Facets
{
public:
    Facets(int width, int height, float size, const pxr::GfVec2f& anchor);

    // A field that goes evenly from corner to corner, so that its levels have straight sides.
    Field flattened(const Field& field) const;
    // One number for each facet: the mean of its corners.
    std::vector<float> meansOf(const Field& field) const;
    // Where each facet's plane faces, if the field is a height: a direction that is one long, with z to the camera.
    std::vector<pxr::GfVec3f> normalsOf(const Field& height) const;
    size_t count() const { return _facets.size(); }
    // A picture of numbers of the facets.
    Field spread(const std::vector<float>& numbers) const;
    // How far inside those facets a pixel is whose number is above a level, up to a few pixels. Below 0 in the others.
    Field above(const std::vector<float>& numbers, float level) const;

private:
    struct Facet
    {
        int corners[3];
        int beside[3];  // the facet behind the side from this corner to the next. -1 for none
    };
    std::vector<pxr::GfVec2f> _corners;
    std::vector<Facet> _facets;
    int _width, _height;
    std::vector<int> _facetOf;  // of each pixel
};

}  // namespace usdcc_npr
