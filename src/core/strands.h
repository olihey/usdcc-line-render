// Curves that are drawn as lines: wires, and the strands of hair and fur. Whoever has a `BasisCurves` prim fills one in.
#pragma once

#include "core/style.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/range3d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/tf/token.h>
#include <pxr/usd/sdf/path.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace usdcc_npr {

// What the points of a curve mean.
enum class CurveKind
{
    kLinear,      // straight pieces from one to the next
    kBezier,      // four for the first piece, and three more for each further one
    kBSpline,     // a smooth curve near them
    kCatmullRom,  // a smooth curve through them
};

// Whether a curve ends where its points do.
enum class CurveWrap
{
    kOpen,    // a smooth one stops short of its first and last point
    kClosed,  // it goes on from its last point to its first
    kPinned,  // a smooth one reaches its first and last point
};

// What strands are built from.
struct StrandsInput
{
    std::vector<pxr::GfVec3f> points;  // of all curves, one after the other
    std::vector<int> counts;           // the points of each curve
    // How wide a curve is at each of its points, in its own space. Empty if nothing says it.
    std::vector<float> widths;
    CurveKind kind = CurveKind::kLinear;
    CurveWrap wrap = CurveWrap::kOpen;
};

// The part of a smooth curve between two of its points is straight pieces: one for every so many degrees that it
// turns, and no more than this many. A hair that is nearly straight has few, and a bent wire is round.
inline constexpr double kStrandTurn = 12.0;
inline constexpr int kMostStrandPieces = 16;

// Some grooms are written as short pieces of strands, one curve each. Of these a strand is made again where a curve starts
// at one of the points of the curve before it, as most of them do there. `curves` gets the first curve of each strand.
// Nothing changes, and `curves` stays empty, for other curves and for few.
StrandsInput joinPieces(const StrandsInput& input, std::vector<int>* curves);

// The curves as straight pieces. It stays as it is made.
class Strands
{
public:
    // The skin that each strand stands for (see areas()) is found here, unless it is given: it only changes with how
    // many strands there are and where they start, and a groom that moves keeps that.
    explicit Strands(const StrandsInput& input, std::shared_ptr<const std::vector<float>> areas = nullptr);

    // The number of the curve that a strand is, or that it starts with if it is made from several.
    int curveOf(size_t strand) const { return _curves.empty() ? int(strand) : _curves[strand]; }
    size_t count() const { return _firsts.empty() ? 0 : _firsts.size() - 1; }
    // The first point of each strand, and one more at the end: a strand has at least two.
    const std::vector<size_t>& firsts() const { return _firsts; }
    const std::vector<pxr::GfVec3f>& points() const { return _points; }
    // One for each point, or none at all.
    const std::vector<float>& widths() const { return _widths; }
    // Whether a strand goes on from its last point to its first, which is there again at its end.
    bool isClosed() const { return _isClosed; }
    // For each strand, how much of the surface it grows on is its own: what there is around its start, divided by the
    // strands that start there. From how close together they start, as nothing says which surface that is.
    const std::shared_ptr<const std::vector<float>>& areas() const { return _areas; }
    const pxr::GfRange3d& bounds() const { return _bounds; }
    // Different for all strands that are made.
    uint64_t version() const { return _version; }

private:
    uint64_t _version = 0;
    std::vector<size_t> _firsts;
    std::vector<pxr::GfVec3f> _points;
    std::vector<float> _widths;
    std::vector<int> _curves;
    bool _isClosed = false;
    std::shared_ptr<const std::vector<float>> _areas;
    pxr::GfRange3d _bounds;
};

// Long hair is looked at at this many places along each strand, the same part of its length apart.
inline constexpr int kHairPoints = 32;

// The strands of long hair that lines along its flow may be drawn on. They are found once, where the hair is at rest, so
// that a line that is there in one frame is there in the next.
struct HairGuides
{
    // In such an order that each is as unlike those before it as can be: the first few stand for all.
    std::vector<uint32_t> strands;
    // For each of them at kHairPoints places: how far the nearest of those before it is there.
    std::vector<float> room;
};

// `atRest`: the same strands as will be drawn, where they are at rest.
std::shared_ptr<const HairGuides> findHairGuides(const Strands& atRest);

// `count` points of one strand that are the same part of its length apart, each moved by `place`. Returns how long it is.
double spreadStrand(const Strands& strands, size_t strand, const pxr::GfMatrix4d& place, int count, pxr::GfVec3d* points);

struct HairLocks;  // see locks.h

// Which strands are drawn, and how many of them.
struct StrandLook
{
    enum class Draw
    {
        kAuto,    // all of them if they are few, and a choice if they are many
        kAll,     // every one, as a wire
        kChosen,  // more where the surface turns away from the camera and in the shadow, and hardly any in the light
        kFlow,    // long hair: its border, the edges of its locks and lines along them. See hairFlow.h
        kLocks,   // the same, with the outlines of whole locks
        kNone,
    };
    Draw draw = Draw::kAuto;
    float spacing = 6.0f;  // pixels from one to the next where all of them are wanted, as lengths of a style are
    float shadow = 0.8f;   // how much of that is wanted where it is dark. 0 leaves the rim, and of long hair the edges
    // All strands together hide those of the far side, also where none is drawn: the end of such a strand still shows
    // this far behind the nearest strand, as a part of its own length. 0 lets everything show.
    float coat = 0.25f;
    // How wide the locks of kLocks are, against the length of their strands: see findHairLocks().
    float lockSize = 0.018f;
    // Whether lines have the color of their strands in place of that of their style, and how much of its light: as light
    // as the strands they would not be seen over a picture of them.
    bool hasStrandColor = false;
    float shade = 0.3f;
};

inline bool isLongHair(StrandLook::Draw draw) { return draw == StrandLook::Draw::kFlow || draw == StrandLook::Draw::kLocks; }

// The colors of strands, linear: so many of each, evenly along its length, or a single one for all.
struct StrandColors
{
    size_t each = 1;
    std::vector<pxr::GfVec3f> colors;
    // `along`: from 0 where the strand starts to 1. There has to be a color.
    pxr::GfVec3f at(size_t strand, double along) const;
};

// With `kAuto`, prims with more strands than this have a choice drawn.
inline constexpr size_t kMostWires = 2000;

struct StrandPlacement
{
    std::vector<pxr::GfMatrix4d> instances;
    // They are authored lines. What styles the instances ask for, and which of these each instance does.
    std::vector<StyleBinding> styles;
    std::vector<int> instanceStyles;
    int primId = -1;
    pxr::TfToken renderTag;
    StrandLook look;
    std::shared_ptr<const HairGuides> guides;  // for kFlow. Without them it has its border only
    std::shared_ptr<const HairLocks> locks;    // for kLocks, and the same without them
    // For lines in the color of the strands: what the curves themselves say, or null, and whether that is what their
    // material asks them for. Else the color of the material goes before it, if that is a single one.
    std::shared_ptr<const StrandColors> colors;
    bool areColorsOfMaterial = false;
    pxr::SdfPath material;
};

}  // namespace usdcc_npr
