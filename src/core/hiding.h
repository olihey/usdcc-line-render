// Takes out of strokes what something in front of them hides that is no surface: smoke, or hair.
#pragma once

#include "core/stroke.h"
#include "core/style.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/vec2f.h>

#include <functional>

namespace usdcc_npr {

// The strokes, without the parts for which `isHidden` is true, which gets a pixel and a depth as StrokePoint has them
// and is asked from more than one thread. Those parts are drawn as hidden lines are, where they are.
void hideWhere(const std::function<bool(const pxr::GfVec2f& p, double depth)>& isHidden, const StyleTable& styles,
               Strokes* strokes);

}  // namespace usdcc_npr
