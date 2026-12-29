// What moves in a picture that stands still: lines behind it along its way, or outlines of where it was.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/vec3i.h>
#include <pxr/base/vt/array.h>
#include <pxr/base/vt/types.h>
#include <pxr/usd/sdf/path.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace usdcc_npr {

enum class MotionKind
{
    kNone,
    kLines,      // lines from the rear outline of what moves, back along its way
    kMultiples,  // its outline again where it was, fainter the longer ago
};

// What the renderer's settings say about motion. Lengths are pixels of a picture as high as the reference (see
// StyleSettings::referenceHeight), times are frames.
struct MotionSettings
{
    MotionKind kind = MotionKind::kNone;  // for prims that say nothing themselves
    float length = 3.0f;   // how far back a line reaches, or the last of the multiples
    int subframes = 1;     // how many times a frame the scene is asked where things were
    int count = 3;         // how many multiples
    float threshold = 4.0f;  // pixels a frame: what is slower leaves nothing
    float spacing = 7.0f;    // from one line to the next, across the motion
    float spacingDisarray = 0.6f;  // how uneven that is, 0 to 1
    int group = 3;           // lines come in bundles of up to this many
    float groupSpacing = 3.0f;  // between two bundles, as a multiple of the spacing
    float lengthDisarray = 0.6f;  // how much shorter some lines are, 0 to 1
    float offset = 3.0f;          // left free between the outline and the start of a line
    float widthDisarray = 0.5f;   // how much thinner some lines are, 0 to 1
    bool replace = false;  // the lines stand for the rear outline, which is left out
    bool whole = false;    // the prims of one figure count as one for what is rear, and no line runs over them

    // The same with its lengths in pixels of a picture where each of them is `scale` pixels.
    MotionSettings scaled(double scale) const
    {
        MotionSettings other = *this;
        other.threshold = float(double(threshold) * scale);
        other.spacing = float(double(spacing) * scale);
        other.offset = float(double(offset) * scale);
        return other;
    }

    // How far apart the times are, and how many of them before the frame.
    double step() const { return 1.0 / double(std::clamp(subframes, 1, 16)); }
    int steps() const { return int(std::ceil(double(std::clamp(length, 0.0f, 100.0f)) / step())) + 1; }

    bool operator==(const MotionSettings& other) const
    {
        return kind == other.kind && length == other.length && subframes == other.subframes && count == other.count &&
               threshold == other.threshold && spacing == other.spacing && spacingDisarray == other.spacingDisarray &&
               group == other.group && groupSpacing == other.groupSpacing && lengthDisarray == other.lengthDisarray &&
               offset == other.offset && widthDisarray == other.widthDisarray && replace == other.replace &&
               whole == other.whole;
    }
    bool operator!=(const MotionSettings& other) const { return !(*this == other); }
};

// Where a mesh was before the frame. The times are `step` frames apart, the nearest first.
struct Motion
{
    std::optional<MotionKind> kind;  // what the prim asks for, if it says so
    // Meshes with the same one are one figure. Empty for a mesh by itself.
    pxr::SdfPath figure;
    double step = 1.0;
    // For each time: the places of the instances then, as Placement::instances has them at the frame.
    std::vector<std::vector<pxr::GfMatrix4d>> instances;
    // Of a mesh that changes its shape: its points at the frame and then at each time, as many each, and
    // triangles between them with the face of each. A line follows the nearest place on these.
    std::vector<pxr::VtVec3fArray> points;
    pxr::VtVec3iArray triangles;
    std::vector<int> triangleFaces;
    // Whether joints say what is drawn again, not how fast a place is. Then for each of them that the mesh
    // follows: how much each of the points does, 0 to 1. A mesh that follows none is not drawn again.
    bool byParts = false;
    std::vector<std::vector<float>> parts;
};

}  // namespace usdcc_npr
