#include "core/round.h"

#include <pxr/base/arch/math.h>
#include <pxr/base/gf/vec2d.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <tuple>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

constexpr size_t kStrokesPerTask = 256;
constexpr size_t kCurvesPerTask = 32;  // of strokes too, where each curve takes longer
// A piece this many times as long as those next to it is the straight side of something with round corners.
constexpr double kLongSide = 3.0;
// A piece may leave its first point at this angle at most. With more it is a guess what it stands for.
constexpr double kSteepest = 40.0 * M_PI / 180.0;
constexpr int kMostParts = 32;

// A point or a direction in space, and where on screen it is: as homogeneous coordinates, which any sum of
// points and directions has as the same sum of theirs.
struct Placed
{
    GfVec3d space, screen;
};

Placed operator+(const Placed& a, const Placed& b) { return {a.space + b.space, a.screen + b.screen}; }
Placed operator-(const Placed& a, const Placed& b) { return {a.space - b.space, a.screen - b.screen}; }
Placed operator*(const Placed& a, double s) { return {a.space * s, a.screen * s}; }

Placed normalized(const Placed& a)
{
    const double length = a.space.GetLength();
    return length > 0.0 ? a * (1.0 / length) : a;
}

// A point of a stroke in space, or as if the screen were all there is.
Placed place(const StrokePoint& point, bool isFlat)
{
    const GfVec3d p(point.p[0], point.p[1], 1.0);
    if (isFlat)
        return {GfVec3d(p[0], p[1], 0.0), p};
    const double distance = 1.0 / point.place[3];
    return {GfVec3d(point.place[0], point.place[1], point.place[2]) * distance, p * distance};
}

GfVec2d onScreen(const Placed& p) { return GfVec2d(p.screen[0], p.screen[1]) / p.screen[2]; }

// The circle that leaves `from` in a direction and passes through `to`.
class Arc
{
public:
    Arc(const Placed& from, const Placed& to, const Placed& direction) : _from(from), _direction(direction)
    {
        const Placed chord = to - from;
        _length = chord.space.GetLength();
        const double along = GfDot(chord.space, direction.space);
        const Placed aside = chord - direction * along;
        _angle = std::atan2(aside.space.GetLength(), along);
        _aside = normalized(aside);
    }

    // Between the direction it starts in and the chord: half of what it turns by.
    double angle() const { return _angle; }

    Placed at(double t) const
    {
        const double turned = _angle * t;
        const double reach = _angle > 1e-6 ? _length * std::sin(turned) / std::sin(_angle) : _length * t;
        return _from + (_direction * std::cos(turned) + _aside * std::sin(turned)) * reach;
    }

private:
    Placed _from, _direction, _aside;
    double _length, _angle;
};

// The curve that takes the place of a piece: from either end the circle that has the right direction there, and
// between them it goes over from the one to the other.
struct Curve
{
    Arc forward, backward;
    bool isFirst, isLast;  // whether the direction at the start and at the end is known

    // From 0 to 1, and a little beyond.
    Placed at(double t) const
    {
        if (!isLast)
            return forward.at(t);
        if (!isFirst)
            return backward.at(1.0 - t);
        return forward.at(t) * (1.0 - t) + backward.at(1.0 - t) * t;
    }
};

// One stroke. Where it changes at all, it goes without the points that tell nothing about its curves.
class Rounder
{
public:
    Rounder() = default;
    // Leaves a line as it is if its curves would be less than `least` pixels from it.
    Rounder(const Strokes& in, const Stroke& stroke, double least)
        : _points(in.points.begin() + std::ptrdiff_t(stroke.begin), in.points.begin() + std::ptrdiff_t(stroke.end)),
          _closed(stroke.closed),
          _isPart{!stroke.closed && stroke.ends[0] != kEndPoint, !stroke.closed && stroke.ends[1] != kEndPoint}
    {
        _hasCurves = _isCoarse(least);
        if (_hasCurves)
            _dropPoints();
        _pieces = _points.size() - 1;
        if (_hasCurves)
        {
            _judgeTurns();
            _evenOutline();
            for (size_t i = 0; i < _pieces; ++i)
                _curves.push_back(_findCurve(i));
        }
        _from.assign(_pieces, 0.0);
        _to.assign(_pieces, 1.0);
        _last = _pieces;
    }

    size_t pieces() const { return _pieces; }
    const std::vector<StrokePoint>& points() const { return _points; }
    bool isEnd(size_t point) const { return !_closed && (point == 0 || point == _pieces); }
    Round roundAt(size_t point) const
    {
        return isEnd(point) ? kRoundNot : _points[point == _pieces ? 0 : point].round;
    }
    bool hasCurves() const { return _hasCurves; }
    // Nothing for a piece that stays straight.
    const std::optional<Curve>& curveOf(size_t piece) const
    {
        static const std::optional<Curve> kNone;
        return _hasCurves ? _curves[piece] : kNone;
    }

    // Moves a point to elsewhere on screen, and has the curve before or after it end there.
    void move(size_t point, const GfVec2d& to) { _moved.push_back({point, GfVec2f(to)}); }
    void cut(size_t piece, bool atStart, double t) { (atStart ? _from : _to)[piece] = t; }
    bool isMoved(size_t point) const
    {
        return std::any_of(_moved.begin(), _moved.end(), [&](const auto& moved) { return moved.first == point; });
    }
    // Has the stroke start or end within a piece, or beyond it.
    void endAt(size_t piece, bool atStart, double t, const GfVec2d& to)
    {
        (atStart ? _first : _last) = piece + (atStart ? 0 : 1);
        cut(piece, atStart, t);
        move(piece + (atStart ? 0 : 1), to);
    }
    size_t first() const { return _first; }
    size_t last() const { return _last; }

    // Where a piece is on screen, from 0 to 1 and a little beyond.
    GfVec2d at(const std::optional<Curve>& curve, size_t piece, double t) const
    {
        const GfVec2d a(_points[piece].p), b(_points[piece + 1].p);
        return curve ? onScreen(curve->at(t)) : a + (b - a) * t;
    }

    bool isChanged() const { return _hasCurves || !_moved.empty(); }
    void run(double tolerance, std::vector<StrokePoint>* out) const
    {
        std::vector<StrokePoint> ends = _points;
        for (const auto& [point, to] : _moved)
        {
            ends[point].p = to;
            if (_closed && (point == 0 || point == _pieces))
                ends[0].p = ends[_pieces].p = to;
        }
        double distance = _points[0].distance;
        const auto add = [&](StrokePoint point) {
            if (!out->empty())
                distance += (point.p - out->back().p).GetLength();
            point.distance = float(distance);
            out->push_back(point);
        };
        add(ends[_first]);
        for (size_t i = _first; i < _last; ++i)
        {
            if (const std::optional<Curve>& curve = curveOf(i))
                _addBetween(i, *curve, tolerance, add);
            add(ends[i + 1]);
        }
    }

private:
    // Whether a curve leaves some piece by so many pixels: about an eighth of its length for each radian of its
    // turns, or a sixth to be sure.
    bool _isCoarse(double least) const
    {
        const auto isTurn = [&](size_t i) {
            return _points[i].round != kRoundNot && _points[i].round != kRoundStraight;
        };
        // The first piece again after the last one of a closed line.
        const size_t count = _points.size() + (_closed ? 1 : 0);
        GfVec2f in(0.0f);
        size_t last = 0;
        for (size_t i = 1; i < count; ++i)
        {
            const size_t at = i % (_points.size() - 1 + (_closed ? 0 : 1));
            if (_points[at].round == kRoundStraight && i + 1 < count)
                continue;
            const GfVec2f out = _points[at].p - _points[last].p;
            if (in != GfVec2f(0.0f) && isTurn(last) && !_turnsBack(last, in, out))
            {
                const double a = in.GetLength(), b = out.GetLength();
                const double across = std::abs(double(in[0]) * out[1] - double(in[1]) * out[0]);
                if (std::max(a, b) * (GfDot(in, out) > 0.0f ? across : a * b) > 6.0 * least * a * b)
                    return true;
            }
            in = out;
            last = at;
        }
        return false;
    }

    // Whether an outline doubles back, as it does in steps where it goes over a fold. An edge does so only as the
    // round line it is, seen from its side.
    bool _turnsBack(size_t point, const GfVec2f& in, const GfVec2f& out) const
    {
        return _points[point].round == kRoundOutline && GfDot(in, out) <= 0.0f;
    }

    std::optional<Curve> _findCurve(size_t piece) const
    {
        const StrokePoint &a = _points[piece], &b = _points[piece + 1];
        const Round first = roundAt(piece), last = roundAt(piece + 1);
        const bool isFirst = first != kRoundNot, isLast = last != kRoundNot;
        const bool isFlat = first == kRoundOutline || last == kRoundOutline;
        if ((!isFirst && !isLast) || a.p == b.p || _isSide(piece, isFlat))
            return {};
        const Placed p = place(a, isFlat), q = place(b, isFlat);
        const Curve curve{Arc(p, q, isFirst ? _directionAt(piece, isFlat) : normalized(q - p)),
                          Arc(q, p, isLast ? _directionAt(piece + 1, isFlat) * -1.0 : normalized(p - q)), isFirst,
                          isLast};
        if ((isFirst && curve.forward.angle() > kSteepest) || (isLast && curve.backward.angle() > kSteepest))
            return {};
        return curve;
    }

    size_t _before(size_t point) const { return point == 0 ? _pieces - 1 : point - 1; }
    size_t _after(size_t point) const { return point == _pieces ? 1 : point + 1; }

    void _dropPoints()
    {
        std::vector<StrokePoint> kept;
        const auto lengthOf = [&](size_t i) { return (_points[i + 1].p - _points[i].p).GetLength(); };
        for (size_t i = 0; i < _points.size(); ++i)
        {
            const bool isInside = i > 0 && i + 1 < _points.size();
            if (isInside && _points[i].round == kRoundStraight)
                continue;
            // An outline has short pieces where it goes over from one ring of faces to the next. They go
            // anywhere, so one point has to do.
            if (isInside && i + 2 < _points.size() && _points[i].round == kRoundOutline &&
                _points[i + 1].round == kRoundOutline &&
                kLongSide * lengthOf(i) < std::min(lengthOf(i - 1), lengthOf(i + 1)))
            {
                kept.push_back(mix(_points[i], _points[i + 1], 0.5));
                kept.back().round = kRoundOutline;
                ++i;
                continue;
            }
            kept.push_back(_points[i]);
        }
        _points = std::move(kept);
        if (_points.size() < 4)
            _closed = false;

        std::vector<size_t> corners;
        const size_t last = _points.size() - 1;
        for (size_t i = _closed ? 0 : 1; i < last; ++i)
            if (_turnsBack(i, _points[i].p - _points[i == 0 ? last - 1 : i - 1].p, _points[i + 1].p - _points[i].p))
                corners.push_back(i);
        for (const size_t corner : corners)
            _points[corner].round = kRoundNot;
    }

    // Decides what is only Maybe round: at least so many turns in a row have to go the same way.
    void _judgeTurns()
    {
        constexpr size_t kLeastTurns = 3;
        const auto isMaybe = [&](size_t i) { return !isEnd(i) && _points[i].round == kRoundMaybe; };
        const auto axisAt = [&](size_t i) {
            const GfVec3d p = place(_points[i], false).space;
            return GfCross(p - place(_points[_before(i)], false).space, place(_points[_after(i)], false).space - p);
        };
        std::vector<char> isRound(_points.size(), 0);
        for (size_t i = 0; i < _pieces; ++i)
        {
            size_t count = 0;
            for (size_t k = i; count < kLeastTurns && isMaybe(k); k = k + 1 == _pieces && _closed ? 0 : k + 1)
            {
                if (count > 0 && GfDot(axisAt(_before(k)), axisAt(k)) <= 0.0)
                    break;
                ++count;
            }
            for (size_t k = i; count == kLeastTurns && k < i + kLeastTurns; ++k)
                isRound[k % _pieces] = 1;
        }
        for (size_t i = 0; i < _points.size(); ++i)
            if (_points[i].round == kRoundMaybe || _points[i].round == kRoundStraight)
                _points[i].round = isRound[i % _pieces] ? kRoundEdge : kRoundNot;
    }

    // The points of an outline are those of the mesh, which are beside the place where the surface turns away: so
    // it bends a little too much at one and too little at the next. Moves them until it bends evenly.
    void _evenOutline()
    {
        constexpr int kSteps = 8;
        constexpr double kPart = 0.25;      // of what is missing, for each step
        constexpr double kFurthest = 0.05;  // parts of the pieces beside a point that it moves by
        const size_t count = _closed ? _pieces : _points.size();
        const auto isOutline = [&](size_t i) { return roundAt(i) == kRoundOutline; };
        std::vector<GfVec2d> places, starts;
        for (size_t i = 0; i < count; ++i)
            places.push_back(GfVec2d(_points[i].p));
        starts = places;
        std::vector<double> bends(count, 0.0);
        const auto next = [&](size_t i) { return i + 1 == count ? 0 : i + 1; };
        const auto last = [&](size_t i) { return i == 0 ? count - 1 : i - 1; };
        for (int step = 0; step < kSteps; ++step)
        {
            // How much it turns at each point for each pixel along it.
            for (size_t i = 0; i < count; ++i)
                if (isOutline(i))
                {
                    const GfVec2d in = places[i] - places[last(i)], out = places[next(i)] - places[i];
                    const double length = 0.5 * (in.GetLength() + out.GetLength());
                    const double turn = std::atan2(in[0] * out[1] - in[1] * out[0], GfDot(in, out));
                    bends[i] = length > 0.0 ? turn / length : 0.0;
                }
            std::vector<GfVec2d> moved = places;
            for (size_t i = 0; i < count; ++i)
            {
                if (!isOutline(i))
                    continue;
                const double before = isOutline(last(i)) ? bends[last(i)] : bends[i];
                const double after = isOutline(next(i)) ? bends[next(i)] : bends[i];
                const double a = (places[i] - places[last(i)]).GetLength();
                const double b = (places[next(i)] - places[i]).GetLength();
                const GfVec2d along = (places[next(i)] - places[last(i)]).GetNormalized();
                if (a == 0.0 || b == 0.0)
                    continue;
                // To the outer side of the bend it turns more, by 1 / a + 1 / b for each pixel.
                const double missing = 0.25 * (before + after) - 0.5 * bends[i];
                const double by = kPart * missing * 0.5 * a * b;
                const GfVec2d off = places[i] + GfVec2d(along[1], -along[0]) * by - starts[i];
                const double most = kFurthest * std::min(a, b), length = off.GetLength();
                moved[i] = starts[i] + (length > most ? off * (most / length) : off);
            }
            places = std::move(moved);
        }
        for (size_t i = 0; i < count; ++i)
            if (isOutline(i))
                _points[i].p = GfVec2f(places[i]);
        if (_closed)
            _points[_pieces].p = _points[0].p;
    }

    double _lengthOf(size_t piece, bool isFlat) const
    {
        return (place(_points[piece + 1], isFlat).space - place(_points[piece], isFlat).space).GetLength();
    }

    // Whether nobody knows how long a piece is.
    bool _isOnlyPart(size_t piece) const
    {
        return (_isPart[0] && piece == 0) || (_isPart[1] && piece + 1 == _pieces);
    }

    // Whether a piece is much longer than those it goes on into.
    bool _isSide(size_t piece, bool isFlat) const
    {
        const double length = _lengthOf(piece, isFlat);
        bool isAny = false;
        for (const bool atEnd : {false, true})
        {
            const size_t point = piece + atEnd;
            if (roundAt(point) == kRoundNot)
                continue;
            const size_t next = atEnd ? (point == _pieces ? 0 : point) : _before(point);
            if (_isOnlyPart(next))
                return false;
            if (kLongSide * _lengthOf(next, isFlat) >= length)
                return false;
            isAny = true;
        }
        return isAny;
    }

    // The way a curve takes through a point.
    Placed _directionAt(size_t point, bool isFlat) const
    {
        const size_t before = _before(point), after = point == _pieces ? 0 : point;
        const Placed p = place(_points[point], isFlat);
        const Placed in = p - place(_points[before], isFlat), out = place(_points[_after(point)], isFlat) - p;
        if (_isSide(before, isFlat))
            return normalized(in);
        if (_isSide(after, isFlat))
            return normalized(out);
        // That of the circle through it and both next to it. A piece that does not go on to turn the same way
        // is where the circle ends, and keeps more of its own direction.
        // One that can only be seen in part is as long as the other one, for all that is known.
        const bool isKnown = !_isOnlyPart(before) && !_isOnlyPart(after);
        const double lengthIn = isKnown ? in.space.GetLength() : 1.0;
        const double lengthOut = isKnown ? out.space.GetLength() : 1.0;
        const double shareIn = lengthIn * _bendOf(point, _before(point), isFlat);
        const double shareOut = lengthOut * _bendOf(point, _after(point), isFlat);
        if (shareIn + shareOut == 0.0)
            return normalized(normalized(in) + normalized(out));
        return normalized(normalized(in) * shareOut + normalized(out) * shareIn);
    }

    // The axis a line turns about at a point, as long as the turn is large.
    GfVec3d _turnAt(size_t point, bool isFlat) const
    {
        const GfVec3d p = place(_points[point], isFlat).space;
        const GfVec3d in = p - place(_points[_before(point)], isFlat).space;
        const GfVec3d out = place(_points[_after(point)], isFlat).space - p;
        const GfVec3d axis = GfCross(in, out);
        return axis.GetNormalized() * std::atan2(axis.GetLength(), GfDot(in, out));
    }

    // From 0 to 1, how much the piece between two points is a part of the curve through the first one.
    double _bendOf(size_t point, size_t other, bool isFlat) const
    {
        // Of the first turn. The last turn of a round corner is half of those before it. A side that bends a little,
        // as on a pane of curved glass, has less and is no part of the corner.
        constexpr double kNone = 0.125, kFull = 0.5;
        if (roundAt(other) == kRoundNot)
            return 1.0;
        const GfVec3d turn = _turnAt(point, isFlat);
        const double most = turn.GetLengthSq();
        if (most == 0.0)
            return 1.0;
        const double ratio = GfDot(turn, _turnAt(other, isFlat)) / most;
        const double part = std::clamp((ratio - kNone) / (kFull - kNone), 0.0, 1.0);
        return part * part * (3.0 - 2.0 * part);
    }

    template <class Add>
    void _addBetween(size_t piece, const Curve& curve, double tolerance, const Add& add) const
    {
        const StrokePoint &a = _points[piece], &b = _points[piece + 1];
        const bool isFlat = roundAt(piece) == kRoundOutline || roundAt(piece + 1) == kRoundOutline;
        const GfVec2d from(a.p), along = GfVec2d(b.p) - from;
        double furthest = 0.0;
        for (const double t : {0.25, 0.5, 0.75})
        {
            const GfVec2d off = onScreen(curve.at(t)) - from;
            furthest = std::max(furthest, std::abs(off[0] * along[1] - off[1] * along[0]) / along.GetLength());
        }
        // Twice as many parts are four times as close.
        const int parts = std::clamp(int(std::ceil(std::sqrt(2.0 * furthest / tolerance))), 1, kMostParts);
        for (int i = 1; i < parts; ++i)
        {
            const double t = _from[piece] + (_to[piece] - _from[piece]) * i / parts;
            const Placed placed = curve.at(t);
            StrokePoint point = mix(a, b, t);
            point.p = GfVec2f(onScreen(placed));
            if (!isFlat)
                point.place = GfVec4d(placed.space[0], placed.space[1], placed.space[2], 1.0) / placed.screen[2];
            add(point);
        }
    }

    std::vector<StrokePoint> _points;
    size_t _pieces = 0;
    bool _closed = false, _hasCurves = false;
    bool _isPart[2] = {false, false};  // whether the first and the last piece go on where nothing is drawn
    std::vector<std::optional<Curve>> _curves;
    size_t _first = 0, _last = 0;  // the points that are left
    std::vector<double> _from, _to;  // the part of its curve that is left of each piece
    std::vector<std::pair<size_t, GfVec2f>> _moved;
};

// A curve along an edge that starts at a point of the picture, or ends there.
struct Rim
{
    GfVec2f p;
    size_t stroke, piece;
    bool atStart;
};

bool isBefore(const Rim& x, const Rim& y)
{
    return std::tie(x.p[0], x.p[1], x.stroke, x.piece, x.atStart) <
           std::tie(y.p[0], y.p[1], y.stroke, y.piece, y.atStart);
}

// What changes about a stroke as a straight outline touches its rim, or it is that outline.
struct Touch
{
    size_t stroke, point;
    GfVec2d to;
    // Where the rim ends now. An outline has none.
    std::optional<Rim> rim;
    double t = 0.0;
};

// Finds where an end of a straight outline touches a rim that starts at the same point.
void touchRims(size_t stroke, size_t point, size_t piece, const std::vector<Rim>& rims,
               const std::vector<Rounder>& all, std::vector<Touch>* touches)
{
    constexpr float kSame = 0.05f;     // pixels, as ends that were joined have moved a little
    constexpr double kFurthest = 0.6;  // parts of a rim's piece to look for it
    constexpr double kLeast = 1e-3;    // pixels to move it by
    const std::vector<StrokePoint>& points = all[stroke].points();
    const GfVec2f at = points[point].p;
    const GfVec2d along(points[piece + 1].p - points[piece].p);
    if (along.GetLength() == 0.0)
        return;
    GfVec2d aside = GfVec2d(-along[1], along[0]).GetNormalized();

    std::vector<Rim> found;
    for (auto rim = std::lower_bound(rims.begin(), rims.end(), Rim{at - GfVec2f(kSame), 0, 0, false}, isBefore);
         rim != rims.end() && rim->p[0] <= at[0] + kSame; ++rim)
        if (std::abs(rim->p[1] - at[1]) <= kSame)
            found.push_back(*rim);
    // All of them are on the same side of the outline, or it is none of theirs.
    double sign = 0.0;
    for (const Rim& rim : found)
    {
        const std::vector<StrokePoint>& of = all[rim.stroke].points();
        const double side = GfDot(GfVec2d(of[rim.piece + (rim.atStart ? 1 : 0)].p - at), aside);
        if (side * sign < 0.0)
            return;
        sign = side;
    }
    if (sign == 0.0)
        return;
    aside *= sign > 0.0 ? -1.0 : 1.0;

    // How far along a rim, as a part of its piece, it is furthest out: it goes up and down once.
    const auto height = [&](const Rim& rim, const Curve& curve, double t) {
        return GfDot(onScreen(curve.at(rim.atStart ? t : 1.0 - t)) - GfVec2d(at), aside);
    };
    const auto findHighest = [&](const Rim& rim, const Curve& curve, double low) {
        double high = kFurthest;
        for (int i = 0; i < 20; ++i)
        {
            const double a = low + (high - low) / 3.0, b = high - (high - low) / 3.0;
            const bool isLater = height(rim, curve, a) < height(rim, curve, b);
            (isLater ? low : high) = isLater ? a : b;
        }
        return 0.5 * (low + high);
    };
    double most = kLeast;
    GfVec2d to(at);
    for (const Rim& rim : found)
    {
        // Backwards only where no other one goes that way.
        const Curve& curve = *all[rim.stroke].curveOf(rim.piece);
        const double t = findHighest(rim, curve, found.size() > 1 ? 0.0 : -kFurthest);
        if (height(rim, curve, t) <= most || std::abs(t) > 0.99 * kFurthest)
            continue;
        most = height(rim, curve, t);
        to = onScreen(curve.at(rim.atStart ? t : 1.0 - t));
    }
    if (most == kLeast)
        return;
    // A rim that has its own end here goes on to there, or ends there already.
    for (const Rim& rim : found)
    {
        const Rounder& of = all[rim.stroke];
        const size_t end = rim.piece + (rim.atStart ? 0 : 1);
        if (of.roundAt(end) != kRoundNot)
            continue;
        const double t = findHighest(rim, *of.curveOf(rim.piece), -kFurthest);
        touches->push_back({rim.stroke, end, to, rim, rim.atStart ? t : 1.0 - t});
    }
    touches->push_back({stroke, point, to, {}});
}

// Where two pieces from `a` to `b` and from `c` to `d` cross, as a part of the first one.
std::optional<double> crossing(const GfVec2d& a, const GfVec2d& b, const GfVec2d& c, const GfVec2d& d)
{
    const auto cross = [](const GfVec2d& u, const GfVec2d& v) { return u[0] * v[1] - u[1] * v[0]; };
    const GfVec2d u = b - a, v = d - c;
    const double area = cross(u, v);
    if (area == 0.0)
        return {};
    const double t = cross(c - a, v) / area, s = cross(c - a, u) / area;
    if (t < 0.0 || t > 1.0 || s < 0.0 || s > 1.0)
        return {};
    return t;
}

// All pieces that are curves now, to be found by where they were straight.
class Bows
{
public:
    Bows(const std::vector<Rounder>& all, double least)
    {
        std::vector<std::vector<Bow>> bows(all.size());
        WorkParallelForN(
            all.size(),
            [&](size_t begin, size_t end) {
                for (size_t i = begin; i < end; ++i)
                    for (size_t piece = 0; all[i].hasCurves() && piece < all[i].pieces(); ++piece)
                        if (const std::optional<Curve>& curve = all[i].curveOf(piece))
                        {
                            const Bow bow = _bowOf(all[i], i, piece, curve);
                            if (bow.height >= least)
                                bows[i].push_back(bow);
                        }
            },
            kCurvesPerTask);
        for (const std::vector<Bow>& some : bows)
            for (const Bow& bow : some)
                _add(bow);
        std::sort(_cells.begin(), _cells.end());
    }

    // Has an end that is at such a piece end at the curve instead.
    void moveEnd(size_t stroke, bool atStart, Rounder* moved) const
    {
        Rounder& line = *moved;
        const size_t point = atStart ? line.first() : line.last();
        if (line.isMoved(point))
            return;
        const GfVec2d end(line.points()[point].p);
        const std::pair<int, int> cell = _cellOf(end);
        for (auto at = std::lower_bound(_cells.begin(), _cells.end(), std::make_pair(cell, size_t(0)));
             at != _cells.end() && at->first == cell; ++at)
        {
            const Bow& bow = _bows[at->second];
            if (bow.stroke == stroke || !_isWithin(bow, end))
                continue;
            if (_moveTo(bow, point, atStart, &line))
                return;
        }
    }

private:
    static constexpr int kParts = 16;
    static constexpr double kCell = 32.0;  // pixels

    struct Bow
    {
        size_t stroke;
        double height;  // of the curve above the straight piece
        GfVec2d p[kParts + 1];
    };

    static std::pair<int, int> _cellOf(const GfVec2d& p)
    {
        return {int(std::floor(p[0] / kCell)), int(std::floor(p[1] / kCell))};
    }

    static Bow _bowOf(const Rounder& of, size_t stroke, size_t piece, const std::optional<Curve>& curve)
    {
        Bow bow;
        bow.stroke = stroke;
        bow.height = 0.0;
        for (int i = 0; i <= kParts; ++i)
            bow.p[i] = of.at(curve, piece, double(i) / kParts);
        const GfVec2d along = (bow.p[kParts] - bow.p[0]).GetNormalized();
        for (const GfVec2d& p : bow.p)
            bow.height = std::max(bow.height, std::abs(along[0] * (p - bow.p[0])[1] - along[1] * (p - bow.p[0])[0]));
        return bow;
    }

    void _add(const Bow& bow)
    {
        const GfVec2d along = (bow.p[kParts] - bow.p[0]).GetNormalized();
        // The cells the straight piece goes through, with a margin for what counts as being at it.
        const double margin = _reach(bow);
        const double length = (bow.p[kParts] - bow.p[0]).GetLength();
        const int steps = int(std::ceil(length / (0.5 * kCell)));
        std::vector<std::pair<int, int>> cells;
        for (int i = 0; i <= steps; ++i)
        {
            const GfVec2d p = bow.p[0] + along * (length * i / steps);
            const double around = 0.25 * kCell + margin;
            const std::pair<int, int> low = _cellOf(p - GfVec2d(around)), high = _cellOf(p + GfVec2d(around));
            for (int x = low.first; x <= high.first; ++x)
                for (int y = low.second; y <= high.second; ++y)
                    cells.push_back({x, y});
        }
        std::sort(cells.begin(), cells.end());
        cells.erase(std::unique(cells.begin(), cells.end()), cells.end());
        for (const std::pair<int, int>& cell : cells)
            _cells.push_back({cell, _bows.size()});
        _bows.push_back(bow);
    }

    // How far from the straight piece something is at it. Points of an outline may have moved a little.
    static double _reach(const Bow& bow) { return std::max(0.05, 0.25 * bow.height); }

    static bool _isWithin(const Bow& bow, const GfVec2d& end)
    {
        const GfVec2d along = bow.p[kParts] - bow.p[0];
        const double t = GfDot(end - bow.p[0], along) / along.GetLengthSq();
        return t > 0.0 && t < 1.0 && (end - bow.p[0] - along * t).GetLength() <= _reach(bow);
    }

    // False if the line does not cross the curve.
    static bool _moveTo(const Bow& bow, size_t point, bool atStart, Rounder* line)
    {
        // The curve may hide as much of a line as it is long. The other way a line that hardly turns away from
        // the piece would meet the curve far away, if at all.
        const double mostGone = (bow.p[kParts] - bow.p[0]).GetLength();
        const double mostAdded = std::max(4.0 * bow.height, 1.0);
        double gone = 0.0;
        for (size_t i = 0;; ++i)
        {
            // From the end back into the line, and at first also on beyond the end.
            const size_t piece = atStart ? point + i : point - 1 - i;
            const std::optional<Curve>& curve = line->curveOf(piece);
            const double length = (line->points()[piece + 1].p - line->points()[piece].p).GetLength();
            const auto at = [&](double t) { return line->at(curve, piece, atStart ? t : 1.0 - t); };
            const double beyond = i > 0 || length == 0.0 ? 0.0 : std::min(mostAdded / length, curve ? 0.5 : 1e6);
            const double within = length == 0.0 ? 1.0 : std::min(1.0, (mostGone - gone) / length);
            std::optional<double> best;
            for (const double reach : {within, -beyond})
                for (int k = 0; k < kParts; ++k)
                {
                    const double from = reach * k / kParts, to = reach * (k + 1) / kParts;
                    for (int c = 0; c < kParts; ++c)
                        if (const auto t = crossing(at(from), at(to), bow.p[c], bow.p[c + 1]))
                        {
                            const double found = from + (to - from) * *t;
                            if (!best || std::abs(found) < std::abs(*best))
                                best = found;
                        }
                }
            if (best)
            {
                line->endAt(piece, atStart, atStart ? *best : 1.0 - *best, at(*best));
                return true;
            }
            gone += length;
            if (gone >= mostGone || (atStart ? piece + 1 >= line->last() : piece <= line->first()))
                return false;
        }
    }

    std::vector<Bow> _bows;
    std::vector<std::pair<std::pair<int, int>, size_t>> _cells;
};

}  // namespace

void roundLines(double tolerance, Strokes* strokes)
{
    std::vector<Stroke>& all = strokes->strokes;
    // Less than half a tolerance is not worth it.
    const double least = 0.5 * tolerance;
    std::vector<Rounder> rounders(all.size());
    WorkParallelForN(
        all.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                rounders[i] = Rounder(*strokes, all[i], least);
        },
        kStrokesPerTask);
    if (std::none_of(rounders.begin(), rounders.end(), [](const Rounder& r) { return r.hasCurves(); }))
        return;

    std::vector<Rim> rims;
    for (size_t i = 0; i < all.size(); ++i)
        for (size_t piece = 0; rounders[i].hasCurves() && piece < rounders[i].pieces(); ++piece)
        {
            const std::vector<StrokePoint>& points = rounders[i].points();
            if (points[piece].isSoft || !rounders[i].curveOf(piece))
                continue;
            for (const bool atStart : {true, false})
                rims.push_back({points[piece + (atStart ? 0 : 1)].p, i, piece, atStart});
        }
    std::sort(rims.begin(), rims.end(), isBefore);
    std::vector<std::vector<Touch>> touches(rims.empty() ? 0 : all.size());
    WorkParallelForN(
        touches.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                for (size_t piece = 0; piece < rounders[i].pieces(); ++piece)
                    for (const bool atStart : {true, false})
                    {
                        const Rounder& line = rounders[i];
                        const size_t point = piece + (atStart ? 0 : 1);
                        const bool isCorner = line.hasCurves() ? line.roundAt(point) == kRoundNot : line.isEnd(point);
                        if (line.points()[piece].isSoft && isCorner)
                            touchRims(i, point, piece, rims, rounders, &touches[i]);
                    }
        },
        kCurvesPerTask);
    for (const std::vector<Touch>& some : touches)
        for (const Touch& touch : some)
        {
            if (touch.rim)
                rounders[touch.stroke].cut(touch.rim->piece, touch.rim->atStart, touch.t);
            rounders[touch.stroke].move(touch.point, touch.to);
        }

    const Bows bows(rounders, least);
    WorkParallelForN(
        all.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                for (const bool atStart : {true, false})
                    if (!all[i].closed)
                        bows.moveEnd(i, atStart, &rounders[i]);
        },
        kCurvesPerTask);

    std::vector<std::vector<StrokePoint>> points(all.size());
    WorkParallelForN(
        all.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                if (rounders[i].isChanged())
                    rounders[i].run(tolerance, &points[i]);
        },
        kStrokesPerTask);
    std::vector<StrokePoint> joined;
    joined.reserve(strokes->points.size());
    for (size_t i = 0; i < all.size(); ++i)
    {
        const std::vector<StrokePoint>& from = rounders[i].isChanged() ? points[i] : rounders[i].points();
        all[i].begin = joined.size();
        joined.insert(joined.end(), from.begin(), from.end());
        all[i].end = joined.size();
    }
    strokes->points = std::move(joined);
}

}  // namespace usdcc_npr
