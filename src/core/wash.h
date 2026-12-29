// Watercolor: pigment in a film of water that flows on the paper, soaks into it and dries. Unlike everything else
// that draws a line, this is worked out step by step: where the pigment ends up is not known from where the brush
// was. After Curtis, Anderson, Seims, Fleischer and Salesin, "Computer-Generated Watercolor", 1997, with a flow
// that follows the level of the water and nothing else.
#pragma once

#include "core/pencil.h"
#include "core/style.h"

#include <pxr/base/gf/vec3f.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace usdcc_npr {

// How a pigment takes light, after Kubelka and Munk, and how it settles. The numbers are for as much of it as a
// pixel of an even wash has, which is the amount 1.
struct Pigment
{
    pxr::GfVec3f absorb = pxr::GfVec3f(0.0f), scatter = pxr::GfVec3f(0.0f);  // for red, green and blue
    float granulation = 0.5f;
};

// The pigment that has a color as an even wash on white paper.
Pigment pigmentOf(const pxr::GfVec3f& color, float granulation);

// What a layer reflects and lets through that absorbs and scatters this much.
void layerOf(double absorb, double scatter, double* reflect, double* through);

// Where a pixel is under a brush.
struct BrushTouch
{
    double along = 0.0;     // pixels from where the stroke begins
    double length = 0.0;    // of the whole stroke
    double side = 0.0;      // pixels to the side of its middle
    double half = 0.0;      // half its width there
    double usual = 0.0;     // the width of its style
    double distance = 0.0;  // pixels to its middle, which is more than to the side beyond its ends
    double coverage = 0.0;  // how much of the pixel the stroke covers
    double scale = 1.0;     // how many pixels each of the reference's is: see StyleTable::scale()
    uint32_t key = 0;       // the same for all of a stroke
};

// The paint on a part of a sheet. A coat is what is wet at the same time: it is laid, then dries, and what it
// leaves stays where it is under the coats after it.
class Wash
{
public:
    static constexpr size_t kMostPigments = 8;  // in one coat

    // For the pixels from (minX, minY) to (maxX, maxY).
    Wash(std::shared_ptr<const Sheet> sheet, int minX, int minY, int maxX, int maxY);

    // Starts a coat of these pigments.
    void begin(const std::vector<Pigment>& pigments);

    // What a brush leaves in a pixel: water, and one of the coat's pigments in it, `strength` of an even wash.
    // From any thread, but from one at a time for a pixel. The answer is how much pigment it left.
    float lay(int x, int y, size_t pigment, const Watercolor& look, double strength, const BrushTouch& touch);

    // Lets the coat flow and dry. The same every time, on any number of threads. False if it was cancelled.
    bool dry(const std::function<bool()>& cancelled);

    // What all dry coats in a pixel reflect and let through. False where there is no pigment.
    bool colorAt(int x, int y, pxr::GfVec3f* reflect, pxr::GfVec3f* through) const;

    // How much a pixel's pigment absorbs, all colors and coats together: more where there is more of it.
    float pigmentAt(int x, int y) const;

    int steps() const { return _steps; }  // that the last coat took to dry

private:
    static constexpr int kTile = 16;

    size_t _index(int x, int y) const { return size_t(y - _minY + 1) * size_t(_width) + size_t(x - _minX + 1); }
    // From the copy `now` to the other one. The answer is whether any of the row takes part.
    bool _wake(size_t tileRow, int now);
    void _step(size_t tileRow, int now, bool isLast);
    void _relax(size_t tileRow, int now);
    void _keep(size_t tile, int now);

    int _minX, _minY, _width, _height;  // with a border of one pixel that stays dry
    int _tilesX, _tilesY;
    int _steps = 0;
    std::vector<float> _paper;  // how high each pixel is, from 0 to 1
    // Each twice: a step reads one and writes the other.
    std::vector<float> _water[2];  // the film on the paper
    std::vector<float> _damp[2];   // the water in the paper
    std::vector<float> _inside[2];  // how far inside the film a place is
    std::vector<std::vector<float>> _afloat[2], _settled[2];  // one for each pigment
    int _now = 0;
    std::vector<Pigment> _pigments;
    std::vector<float> _dried;  // what all coats absorb and scatter: six numbers a pixel
    std::vector<char> _active, _used;  // tiles
    std::vector<char> _hasWater[2];    // the same, before and after a step
};

}  // namespace usdcc_npr
