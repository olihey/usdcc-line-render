// Strokes as an SVG document.
#pragma once

#include "core/cutPaper.h"
#include "core/stroke.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/rect2i.h>

#include <string>

namespace usdcc_npr {

// The part of the picture that `window` covers, one unit a pixel, with nothing behind the lines. It
// looks like what rasterize() draws of the same strokes: the same order, ends and corners, and where
// lines of one color and opacity overlap they look like one.
//
// The strokes are whole: their dashes are cut here, out of the curves that the straight pieces of a
// stroke stand for. Those may be `tolerance` pixels off, which also tells a curve from a polygon (see
// SmoothLine).
//
// Each layer is a group, and in it each type of line with one width. A line is a path, however many
// dashes it has. A second path has the round ends of a dashed line, and its dots: a path has one kind
// of end only. A line whose width changes is a filled path along its border. A line by a pencil has the
// pencil's mean tone, and no grain.
//
// Cut paper lies below all of that, in a group `paper`. Each piece has a group in it, from the lowest to the highest, with a
// filled path for each of its sheets, before which there is one for its shadow.
std::string toSvg(const Strokes& strokes, const StyleTable& styles, const pxr::GfRect2i& window,
                  double tolerance, const CutPaper* paper = nullptr);

// Cut paper alone, for a plotter or a laser: each sheet is a layer with nothing but the lines where it is cut, in its color.
// They are thin, and below other sheets they go on as the paper does.
std::string toCuts(const CutPaper& paper, const pxr::GfRect2i& window, double tolerance);

}  // namespace usdcc_npr
