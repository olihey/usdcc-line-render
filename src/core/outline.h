// Finds outlines that are only specks, and repairs those of curved surfaces. Such an outline runs from edge to edge
// of the triangles that stand for the surface, not quite where the surface has it. Where the surface is saddle-shaped,
// the triangles fold over it, and hide small pieces of an outline that the surface shows from end to end.
#pragma once

#include "core/stroke.h"

#include <pxr/base/gf/vec2d.h>

#include <cstddef>
#include <functional>
#include <vector>

namespace usdcc_npr {

// A visible or hidden part of an edge that is an outline of a curved surface.
struct OutlinePiece
{
    // Its segment, if it has one, or else the first one that comes after it.
    size_t segment;
    bool hasSegment;
    int group, edge;      // the instance, and the edge of its mesh
    int point[2];         // as in Segment
    int visibleStyle;
    bool visible;
    bool continues;       // the piece before is the part of the same edge that ends where this one starts
    double from, to;      // the parts of the way along what the camera sees of the edge, on screen
    bool folded = false;  // hidden, and known to be so by the very rim of something only
};

// Makes hidden pieces of an instance visible where something hides an outline by its very rim only, between two
// visible parts. The pieces of an edge follow each other in order. Most hidden ones are nowhere near a visible
// one, so `isFolded` is only asked where it matters.
void closeGaps(std::vector<OutlinePiece>* pieces, const std::function<bool(const OutlinePiece&)>& isFolded);

// Makes the parts of an edge that look the same one segment again. Those left over get a style of -1. All
// pieces have a segment.
void mergePieces(const std::vector<OutlinePiece>& pieces, std::vector<Segment>* segments);

// Where another surface covers the outline of a curved one, though the triangles or closeGaps() show it: a
// straight line on screen along which the two surfaces meet, and an edge of the outline that is close.
struct Cover
{
    int instance, edge;
    pxr::GfVec2d p[2];
    int style;  // of the line where they meet
};

// Gives the visible pieces of an outline the style of such lines, as far as these are no more than
// `most` pixels away. The pieces are as closeGaps() has left them, and all have a segment.
void coverOutlines(const std::vector<OutlinePiece>& pieces, std::vector<Cover>* covers, double most,
                   std::vector<Segment>* segments);

// An edge that is an outline, whether something hides it or not.
struct OutlineEdge
{
    int edge;
    int point[2];  // of the mesh
    double length;  // pixels
    // Whether the outline goes on beyond what is known of it, as it does at the border of the picture.
    bool isOpen;
};

// The edges, in order, of outlines that are shorter than `least` pixels and stand alone. The length is that of all
// edges that hang together, so a short piece of a longer outline is none of them, whatever hides the rest. Nor is
// one that ends at one of the points `others`, where a line of another type goes on.
std::vector<int> findSpecks(const std::vector<OutlineEdge>& edges, std::vector<int> others, double least);

}  // namespace usdcc_npr
