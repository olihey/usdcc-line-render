// Surfaces as sheets of colored paper that lie on each other: what is seen of an object in one color is a piece, and each
// tone of its light is a sheet on that. Pieces go on below those over them, so that nothing is open where they are cut
// more simply than what they show.
#pragma once

#include "core/shapes.h"
#include "core/style.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/rect2i.h>
#include <pxr/base/gf/vec2d.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3f.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace usdcc_npr {

// What is seen of one object in one color. Lengths are pixels of the picture that is drawn.
struct PaperPiece
{
    int object = -1;
    std::vector<pxr::GfVec3f> colors;  // of its sheets, from the whole piece in the shadow to the smallest in the light
    float spacing = 0.0f;  // the smallest thing that the scissors cut
    float shadow = 0.0f, curl = 0.0f;
    float scale = 1.0f;  // pixels for each one of the settings
    pxr::GfVec2f anchor{0.0f};  // a place that goes with the object, for the grain
    uint32_t key = 0;
};

// What is seen on a picture that may have more pixels than the one that is drawn, or fewer.
struct PaperView
{
    int width = 0, height = 0;
    std::vector<int> pieces;  // of each pixel, or -1
    std::vector<float> light;  // from 0 to 1
    pxr::GfVec2d finer{1.0}, start{0.0};  // pixels for each one of the picture that is drawn, and where that begins
};

// A shape to cut out, in pixels of the picture that is drawn: borders of shapes counterclockwise and those of holes
// clockwise.
struct PaperSheet
{
    pxr::GfVec3f color{1.0f};
    size_t piece = 0, tone = 0;  // the number of its piece in the pile, and which of its sheets it is
    std::vector<Border> borders, shadow;
};

// What sheets are asked for as: a picture, premultiplied and with four floats a pixel, or shapes, or both.
struct CutPaper
{
    int width = 0, height = 0;
    std::vector<float> color;
    std::vector<PaperSheet> sheets;  // from the lowest to the highest
    size_t count = 0;  // of the sheets that there are
    bool isEmpty() const { return color.empty() && sheets.empty(); }
};

// The order of some things from the lowest to the highest. `over` says for two of them, the lower number first, how much
// more the second one lies over the first than the other way around. Things that it says nothing of are in order of how far
// `away` they are, the farthest first. Where it goes around in a circle, the least of it is given up.
std::vector<int> pileUp(const std::vector<float>& away, const std::map<std::pair<int, int>, float>& over);

// Gives each part of a piece that is smaller than `least` pixels to the piece of the same object around it, if there is one.
void joinSpecks(const std::vector<PaperPiece>& pieces, double least, PaperView* view);

// Cuts the pieces, which are in order from the lowest to the highest. `window` is the part of the picture that is wanted,
// whose sides are `width` and `height`. `wantsShapes` asks for shapes, which end at the window, and else there is a picture.
// False if `cancelled` says so, which is asked from more than one thread.
bool cutPaper(const PaperView& view, const std::vector<PaperPiece>& pieces, const Paper& paper, int width, int height,
              const pxr::GfRect2i& window, bool wantsShapes, const std::function<bool()>& cancelled, CutPaper* out);

// Lays it under a picture.
void layUnder(const CutPaper& paper, std::vector<float>* color);

}  // namespace usdcc_npr
