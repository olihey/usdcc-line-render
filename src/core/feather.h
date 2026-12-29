// Ink that runs out of a line, as from a fountain pen on cheap paper: the border frays, and is paler further out.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/gf/vec2f.h>

#include <cstdint>

namespace usdcc_npr {

// How much ink there is `beyond` pixels outside the border of a line, whose nearest place is `border`: from 0 to 1,
// and 0 from `reach` pixels on. The same for all of a stroke with that key.
double featherAt(const pxr::GfVec2f& border, double beyond, double reach, uint32_t key);

// The most that can be there, whatever the border.
double mostFeatherAt(double beyond, double reach);

}  // namespace usdcc_npr
