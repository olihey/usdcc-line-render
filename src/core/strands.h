// Curves that are drawn as lines: wires, and the strands of hair and fur. Whoever has a `BasisCurves` prim fills one in.
#pragma once

#include "core/style.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/range3d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/tf/token.h>

#include <cstddef>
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

// The curves as straight pieces. It stays as it is made.
class Strands
{
public:
    // The skin that each strand stands for (see areas()) is found here, unless it is given: it only changes with how
    // many strands there are and where they start, and a groom that moves keeps that.
    explicit Strands(const StrandsInput& input, std::shared_ptr<const std::vector<float>> areas = nullptr);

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

private:
    std::vector<size_t> _firsts;
    std::vector<pxr::GfVec3f> _points;
    std::vector<float> _widths;
    bool _isClosed = false;
    std::shared_ptr<const std::vector<float>> _areas;
    pxr::GfRange3d _bounds;
};

// Which strands are drawn, and how many of them.
struct StrandLook
{
    enum class Draw
    {
        kAuto,    // all of them if they are few, and a choice if they are many
        kAll,     // every one, as a wire
        kChosen,  // more where the surface turns away from the camera and in the shadow, and hardly any in the light
        kNone,
    };
    Draw draw = Draw::kAuto;
    float spacing = 6.0f;  // pixels from one to the next where all of them are wanted, as lengths of a style are
    float shadow = 0.8f;   // how much of that is wanted where it is dark. 0 leaves the rim
    // All strands together hide those of the far side, also where none is drawn: the end of such a strand still shows
    // this far behind the nearest strand, as a part of its own length. 0 lets everything show.
    float coat = 0.25f;
};

// With `kAuto`, prims with more strands than this have a choice drawn.
inline constexpr size_t kMostWires = 2000;
// How much of the spacing is wanted at the rim, and where the surface faces the camera in the light.
inline constexpr double kStrandRim = 1.0, kStrandRest = 0.03;

struct StrandPlacement
{
    std::vector<pxr::GfMatrix4d> instances;
    // They are authored lines. What styles the instances ask for, and which of these each instance does.
    std::vector<StyleBinding> styles;
    std::vector<int> instanceStyles;
    int primId = -1;
    pxr::TfToken renderTag;
    StrandLook look;
};

}  // namespace usdcc_npr
