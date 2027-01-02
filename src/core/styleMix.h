// Several full-frame styles in one picture: each object has its own.
#pragma once

#include "core/styleFrame.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace usdcc_npr {

// For each pixel the style of the object that is there, as a place in `styles`. Where a style has blocks they stay
// whole: each goes by the object in its middle.
std::vector<uint16_t> findPixelStyles(const StyleBuffers& buffers, const std::vector<FrameStyleSettings>& styles);

struct MixedResult : StylizedResult
{
    // As findPixelStyles() gives it. Empty if all pixels have the first style.
    std::vector<uint16_t> pixelStyles;
};

// Stylizes a frame with the first of `styles`, and the objects that `buffers.objectStyles` names with the others. Each
// style that shows is drawn as if there were only its objects, so nothing of the colors around gets into them, and then
// goes on beyond their edges as styleEdge() says. Where a style is `off` nothing is drawn but the lines. With `compositeLines` those
// lie over all of it, as strong as the first style says.
//
// Where a style can't be drawn the base render shows instead, and `ok` is false. So it is once `cancelled`
// says that the frame is not wanted any more, and then the picture is of no use.
MixedResult stylizeFrame(const StyleBuffers& buffers, const std::vector<FrameStyleSettings>& styles,
                         const std::string& resourceDir = {}, bool compositeLines = false,
                         const std::function<bool()>& cancelled = {});

}  // namespace usdcc_npr
