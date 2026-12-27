// Repairs the outlines of curved surfaces. Such an outline runs from edge to edge of the triangles that
// stand for the surface, not quite where the surface has it. Where the surface is saddle-shaped, the
// triangles fold over it, and hide small pieces of an outline that the surface shows from end to end.
#pragma once

#include "core/stroke.h"

#include <pxr/base/gf/vec2d.h>

#include <cstddef>
#include <vector>

namespace ulr {

// What only the outline of a curved surface needs to know about one of its segments.
struct OutlinePiece
{
    size_t segment;
    int edge;  // of the mesh
    int visibleStyle;
    bool visible;
    bool folded;     // hidden, and only by the very rim of something
    bool continues;  // the piece before is the part of the same edge that ends where this one starts
};

// Makes hidden pieces visible where something hides an outline by its very rim only, between two
// visible parts. The pieces of an instance follow each other, and those of an edge do so in order.
void closeGaps(const std::vector<OutlinePiece>& pieces, std::vector<Segment>* segments);

// Where another surface covers the outline of a curved one, though the triangles or closeGaps() show it: a
// straight line on screen along which the two surfaces meet, and an edge of the outline that is close.
struct Cover
{
    int instance, edge;
    pxr::GfVec2d p[2];
    int style;  // of the line where they meet
};

// Gives the visible pieces of an outline the style of such lines, as far as these are no more than
// `most` pixels away. The pieces are as closeGaps() has left them.
void coverOutlines(const std::vector<OutlinePiece>& pieces, std::vector<Cover>* covers, double most,
                   std::vector<Segment>* segments);

}  // namespace ulr
