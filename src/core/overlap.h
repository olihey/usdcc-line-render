// Lines that lie on each other, or go on into each other, though they are of different objects. A
// picture shows them as one, but a file has each of them.
#pragma once

#include "core/stroke.h"

namespace usdcc_npr {

// Takes away what other strokes cover: a part of a stroke that is no more than `tolerance` pixels
// from one that is at least as wide and drawn over it, or in the same color. So the picture stays as
// it is, but for the tolerance, and for the pixels at a line's border where another color shone
// through. A solid line covers any other. A dashed one covers only a line with the same dashes, which
// would otherwise fill its gaps. This comes before cutDashes().
//
// Of two lines that cover each other the visible one stays, or the longer one. What is left of a
// stroke becomes strokes of their own, whose dashes stay where they were. Where two lines only cross
// or run into each other, both stay whole.
void removeCovered(const StyleTable& styles, double tolerance, Strokes* strokes);

// Makes one stroke of those that meet end to end, no more than `tolerance` pixels apart, and that look
// the same and are of one type. Where more than two meet, the straightest pairs go on into each other.
// Dashes run on from the first one, so this comes before cutDashes() too.
//
// Of lines that lie on each other each would go on into any other, so removeCovered() comes first.
void joinEnds(const StyleTable& styles, double tolerance, Strokes* strokes);

}  // namespace usdcc_npr
