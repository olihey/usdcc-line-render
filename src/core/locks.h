// The locks of long hair: which strands hang together, and the form that they have together.
#pragma once

#include "core/strands.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/vec3d.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace usdcc_npr {

// Which strands are a lock. They are found once, where the hair is at rest, so that they stay together in every frame.
struct HairLocks
{
    std::vector<std::vector<uint32_t>> strands;  // of each lock
    std::vector<uint32_t> middle;                // the one of them that is the nearest to all
};

// `atRest`: the same strands as will be drawn, where they are at rest. `size` is how far strands are from the middle of
// their lock, in the mean, against how long they are: short hair has smaller locks than long hair.
std::shared_ptr<const HairLocks> findHairLocks(const Strands& atRest, double size);

// A lock is a tube around the middle of its strands, as wide and as flat as they are spread, with a point at its end. It
// has this many points around each of kHairPoints rings, the one after the other.
inline constexpr int kLockSides = 12;
// Empty for a lock of too few strands to have a form.
std::vector<pxr::GfVec3d> tubeOf(const Strands& strands, const std::vector<uint32_t>& lock, const pxr::GfMatrix4d& place);

}  // namespace usdcc_npr
