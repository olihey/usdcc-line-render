// Strokes: the lines of a picture as connected runs of points. Every stage after visibility takes
// strokes, so a stage that changes how lines are drawn goes between two of them.
#pragma once

#include "core/style.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec3i.h>
#include <pxr/base/gf/vec4d.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace usdcc_npr {

// How sharply the surface turns at a line.
struct Turn
{
    // Pixels, of the curve by which a surface turns away from the camera at its outline. 0 at an edge.
    float radius = 0.0f;
    // Of an edge: from 0, where its faces are just far enough from flat, to 1 at a right angle or more.
    float sharpness = 1.0f;
};

// A visible or hidden piece of one edge, or of one line where surfaces meet, in pixels.
struct Segment
{
    pxr::GfVec2f p[2];
    float depth[2];  // 0 at the near plane, 1 at the far plane
    // The point at each end, or -1 where the piece ends somewhere along its edge.
    int point[2];
    int group;     // whose points these are: those of an instance, or of two that meet
    int style;     // of the frame's StyleTable
    int primId, instanceId, elementId;
    bool isCut[2];  // whether an end that is no point is where the camera stops seeing the edge
    pxr::GfVec4d place[2];  // see StrokePoint
    Turn turn;
    // Of the faces on both sides of it, in the world and one long. 0 where there is none.
    pxr::GfVec3f normal[2] = {pxr::GfVec3f(0.0f), pxr::GfVec3f(0.0f)};
    pxr::GfVec3i mirror = pxr::GfVec3i(-1);  // see StrokePoint
};

// Whether a line is meant to go round at a point where its pieces turn: the surface beside it does so too, and
// has no crease there.
enum Round : char
{
    kRoundNot,
    kRoundEdge,      // along an edge, as the rim of a cylinder
    kRoundOutline,   // where a surface turns away from the camera
    kRoundMaybe,     // a gentle turn beside flat faces, which say nothing: it takes several to make a curve
    kRoundStraight,  // no turn at all, only another triangle of the same face
};

struct StrokePoint
{
    pxr::GfVec2f p;
    float depth;
    float width;     // pixels
    float distance;  // pixels along the stroke
    // Of the piece from this point to the next.
    int primId, instanceId, elementId;
    // Where on its object the point is, which stays the same however the camera or the object moves: in the
    // object's own axes, but with the scene's unit of length. Its three numbers and 1 are divided by the
    // distance from the camera, or by 1 without a perspective, so they change evenly along a piece on screen.
    pxr::GfVec4d place = pxr::GfVec4d(0.0);
    Turn turn = {};  // of the same piece as the ids
    bool isSoft = false;  // whether that piece is the outline of a surface without a crease there
    Round round = kRoundNot;
    // Of a line in a mirror: the ids of the mirror, which is what there is to pick. -1 for any other.
    pxr::GfVec3i mirror = pxr::GfVec3i(-1);
    // What is left of the width that its style gives it, whatever then draws it: less in mist. `width` has it already.
    float part = 1.0f;
};

// A point of the piece from a to b, from 0 at a to 1 at b.
StrokePoint mix(const StrokePoint& a, const StrokePoint& b, double t);

// Why a stroke ends.
enum StrokeEnd : int
{
    kEndPoint,   // so does its edge
    kEndHidden,  // something hides the rest, or stops hiding it
    kEndCut,     // it goes on, but not here: beyond the picture, or as another stroke that covers the rest
};

struct Stroke
{
    size_t begin, end;  // of its points. A closed stroke repeats its first point at the end.
    int style;
    size_t line;  // the same for all dashes of one line
    bool closed;
    // Whether an end is cut off square, not round.
    bool flatStart, flatEnd;
    // Not for a closed one.
    StrokeEnd ends[2] = {kEndPoint, kEndPoint};
    // Which brush of its medium draws it, if it is to have the same one in every frame. 0 for the next one of its prim.
    uint32_t brush = 0;
    // Linear, in place of that of its style. One that follows another stroke with another color lies over it.
    std::optional<pxr::GfVec3f> color = {};
    std::optional<pxr::GfVec3f> mixColor = {};  // the same for the second color on a brush with oil paint
    // Whether it is some of what fills surfaces, as paint does. It goes over borders, so a pixel has the ids of what is seen there.
    bool isFilling = false;
};

struct Strokes
{
    std::vector<StrokePoint> points;
    std::vector<Stroke> strokes;
};

// Joins the segments that meet at a point of one group and have one style. Where more than two
// meet, the straightest pairs go on into each other. The segments of a group follow each other. Faces that
// turn by more than `creaseAngle` have a crease between them.
void joinSegments(const std::vector<Segment>& segments, const StyleTable& styles, Strokes* strokes,
                  double creaseAngle = 30.0);

// Lays another stroke under each visible one whose style has something there, at the same place.
void addUnderlines(const StyleTable& styles, Strokes* strokes);

// The lengths of a style's dashes and gaps in turn, in pixels, and an even number of them. Nothing for
// a solid line, or one that looks like it.
std::vector<double> dashPattern(const LineStyle& style);

// A dash of a stroke, as distances along it.
struct Dash
{
    double begin, end;
    bool flatStart, flatEnd;
};

// The dashes between two distances, for a pattern as dashPattern() has it.
std::vector<Dash> findDashes(const std::vector<double>& pattern, double first, double last);

// Cuts every stroke whose style is dashed into its dashes, each a stroke with square ends. The
// pattern starts where the distance along the stroke is 0, and runs on around its corners.
void cutDashes(const StyleTable& styles, Strokes* strokes);

}  // namespace usdcc_npr
