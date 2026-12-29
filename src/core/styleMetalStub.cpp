#include "core/styleMetal.h"

namespace usdcc_npr {

bool metalStyleAvailable()
{
    return false;
}

StylizedResult stylizeFrameMetal(const StyleBuffers& buffers, const FrameStyleSettings&, const std::string&, bool)
{
    StylizedResult result;
    result.width = buffers.width;
    result.height = buffers.height;
    result.error = "Classical Metal stylization is only built on macOS";
    return result;
}

}  // namespace usdcc_npr
