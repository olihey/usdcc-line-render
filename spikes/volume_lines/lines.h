// Two ways to draw smoke with lines alone: contour lines with relief, and engraved lines. See README.md.
#pragma once

#include "core/frame.h"
#include "core/shapes.h"
#include "core/stroke.h"
#include "core/toneMap.h"

#include <map>
#include <vector>

// What the lines are made from: the renderer's own tone map, blurred.
struct SmokeView
{
    usdcc_npr::Field alpha;   // how much the smoke hides
    usdcc_npr::Field lit;     // from 0 to 1 between the darkest and the lightest of it
    usdcc_npr::Field height;  // how far the smoke comes towards the camera from the middle of the volume, in pixels
};

// Between which numbers of the tone map the smoke is. Those of one frame are for all of a sequence.
struct Range
{
    float low = 0.0f, high = 1.0f;
};
Range rangeOf(const usdcc_npr::ToneMap& map);

struct Blurs
{
    double border = 2.2, tone = 2.2, height = 7.0;  // pixels
};
SmokeView viewOf(const usdcc_npr::ToneMap& map, const usdcc_npr::Frame& frame, const pxr::GfVec3d& middle,
              const Range& range, const Blurs& blurs);

// Strokes of ink in a few colors, a later one over an earlier one.
class Pen
{
public:
    explicit Pen(double height);
    int ink(const pxr::GfVec3f& color);
    // Points with a width each. What is thinner than the renderer can draw in full gets paler by itself.
    // `line` says which one it is, the same in every frame: a level, or a line of the plate.
    void add(const std::vector<pxr::GfVec2f>& points, const std::vector<float>& widths, int ink, int line);
    // The points of each of these, about as far from each other as those of all others.
    const std::map<int, std::vector<pxr::GfVec2f>>& lines() const { return _lines; }
    size_t count() const { return _strokes.strokes.size(); }
    // Over what the image has.
    void draw(const usdcc_npr::Frame& frame, usdcc_npr::Image* image) const;

private:
    usdcc_npr::StyleTable _styles;
    usdcc_npr::Strokes _strokes;
    std::map<int, std::vector<pxr::GfVec2f>> _lines;
    int _order = 0;
};

struct Contours
{
    // What has its levels drawn: how near the smoke is, which gives a relief, or how lit it is.
    enum class Of { kHeight, kTone };
    Of of = Of::kHeight;
    float interval = 15.0f;  // pixels of height from one line to the next, or a part of the tones
    float width = 4.2f;      // at most
    bool hasLight = true;    // lines that face the light are white, others dark (Tanaka 1950). Else all are dark
    bool isEven = false;     // all of one width, as the bands of a print
};
void drawContours(const SmokeView& view, const Contours& look, Pen* pen);

struct Engraving
{
    enum class Lines { kStraight, kSpiral };
    Lines lines = Lines::kStraight;
    float spacing = 8.0f;     // pixels from one line to the next
    float angle = 14.0f;      // degrees from the horizontal
    float bend = 0.35f;       // how far lines move up for each pixel that the smoke comes nearer
    float most = 0.86f;       // the part of the spacing that the widest line covers
    float least = 0.07f;      // a thinner one is left out
    bool isWhite = false;     // light is cut out of a black block, instead of shadow drawn on paper
    float ground = 0.0f;      // how wide the lines go on beside the smoke, as a part of the spacing. 0: they end there
    bool crosses = false;     // a second set of lines over the darkest parts
};
void drawEngraving(const SmokeView& view, const Engraving& look, Pen* pen);
