// The files a stage's RenderSettings prim asks for.
#pragma once

#include "core/frame.h"

#include <pxr/pxr.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/renderPassState.h>

#include <string>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

struct HdUsdccNprSvgFile
{
    std::string path;
    usdcc_npr::Frame frame;

    // Whether it shows the same view. What else is in a frame is the pass's.
    bool operator==(HdUsdccNprSvgFile const& other) const
    {
        return path == other.path && frame.view == other.frame.view && frame.projection == other.frame.projection &&
               frame.window == other.frame.window && frame.fullHeight == other.frame.fullHeight;
    }
};

// The SVG products of the active RenderSettings prim, each with its own camera and resolution. What
// a product does not have comes from `pass`, and so does the rest of the frame. `problems` says which
// products are left out, and why: a line each.
std::vector<HdUsdccNprSvgFile> HdUsdccNprFindSvgProducts(HdRenderIndex* index, HdRenderPassState const& passState,
                                                         usdcc_npr::Frame const& pass, std::string* problems);

PXR_NAMESPACE_CLOSE_SCOPE
