#include "core/curve.h"

#include <pxr/base/arch/math.h>

#include <algorithm>
#include <cmath>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

// A line that turns by more than this at a point has a corner there, however short its pieces are. A
// small circle can be as coarse as seven pieces, which turn by 51 degrees, and a hexagon turns by 60.
constexpr double kSharpest = 55.0 * M_PI / 180.0;
// The straight pieces are within the tolerance, but for rounding and for ends that were moved.
constexpr double kSlack = 1.25;
// Points this many tolerances away tell a direction: nearer ones are too uncertain.
constexpr double kReach = 10.0;
constexpr double kNear = 4.0;
constexpr double kStraightWithin = 0.1;
constexpr size_t kMostDropped = 64;
// On a curve no piece is this many times as long as both that it lies between.
constexpr double kLongSide = 3.0;
constexpr double kAlongWeight = 0.001;
constexpr int kFitSteps = 16;
// A fit that comes nearer by less than this part in a step is not going to get there.
constexpr double kLeastGain = 0.01;
// A curve that bends by less looks straight.
constexpr double kStraightest = 0.5 * M_PI / 180.0;

double cross(const GfVec2d& a, const GfVec2d& b)
{
    return a[0] * b[1] - a[1] * b[0];
}

double angle(const GfVec2d& a, const GfVec2d& b)
{
    return std::abs(std::atan2(cross(a, b), GfDot(a, b)));
}

double distanceToSegment(const GfVec2d& p, const GfVec2d& a, const GfVec2d& b)
{
    const GfVec2d along = b - a;
    const double square = along.GetLengthSq();
    const double t = square > 0.0 ? std::clamp(GfDot(p - a, along) / square, 0.0, 1.0) : 0.0;
    return (p - a - along * t).GetLength();
}

// How far an arc is from its chord when it leaves the chord at this angle.
double bulge(double chord, double angle)
{
    return 0.5 * chord * std::tan(0.5 * angle);
}

GfVec2d evaluate(const GfVec2d (&p)[4], double t)
{
    const double s = 1.0 - t;
    return p[0] * (s * s * s) + p[1] * (3.0 * s * s * t) + p[2] * (3.0 * s * t * t) + p[3] * (t * t * t);
}

// Seen along a chord, the direction at one end of an arc is that at the other end mirrored.
GfVec2d mirror(const GfVec2d& direction, const GfVec2d& chord)
{
    return chord * (2.0 * GfDot(direction, chord)) - direction;
}

}  // namespace

Bezier cutBezier(const Bezier& curve, double from, double to)
{
    Bezier part = curve;
    if (curve.straight)
    {
        const GfVec2d along = curve.p[3] - curve.p[0];
        part.p[0] = from <= 0.0 ? curve.p[0] : curve.p[0] + along * from;
        part.p[3] = to >= 1.0 ? curve.p[3] : curve.p[0] + along * to;
        part.p[1] = part.p[0];
        part.p[2] = part.p[3];
        return part;
    }
    // De Casteljau's algorithm, with another parameter for each step: that gives the inner points.
    const auto blossom = [&](double a, double b, double c) {
        GfVec2d q[4] = {curve.p[0], curve.p[1], curve.p[2], curve.p[3]};
        const double t[3] = {a, b, c};
        for (int step = 0; step < 3; ++step)
            for (int i = 0; i < 3 - step; ++i)
                q[i] = q[i] * (1.0 - t[step]) + q[i + 1] * t[step];
        return q[0];
    };
    part.p[0] = blossom(from, from, from);
    part.p[1] = blossom(from, from, to);
    part.p[2] = blossom(from, to, to);
    part.p[3] = blossom(to, to, to);
    return part;
}

SmoothLine::SmoothLine(std::vector<GfVec2d> points, std::vector<double> distances, bool closed, double tolerance)
    : _points(std::move(points)), _distances(std::move(distances)), _closed(closed), _tolerance(tolerance)
{
    _dropPoints();
    if (_points.size() < 2)
        return;
    _along.assign(_points.size(), 0.0);
    for (size_t i = 1; i < _points.size(); ++i)
        _along[i] = _along[i - 1] + (_points[i] - _points[i - 1]).GetLength();
    _tangents.resize(_points.size());
    _parameters.assign(_points.size(), 0.0);
    _findCorners();
    _makePieces();
    _mergeStraight();
}

// Drops points so close to each other that their direction means nothing, unless they are at a corner.
// And those where the line goes back a little on itself, as where two pieces overlap that were joined, or
// goes on straight. Such a point is where something cut a piece, and not a point of the curve.
void SmoothLine::_dropPoints()
{
    size_t kept = 0;
    const auto goesBack = [&](size_t i) {
        const GfVec2d in = _points[i] - _points[kept], out = _points[i + 1] - _points[i];
        return GfDot(in, out) < 0.0 && std::min(in.GetLength(), out.GetLength()) < kNear * _tolerance &&
               (distanceToSegment(_points[i], _points[kept], _points[i + 1]) <= 0.5 * _tolerance ||
                (i + 2 < _points.size() &&
                 distanceToSegment(_points[i], _points[i + 1], _points[i + 2]) <= 0.5 * _tolerance));
    };
    size_t start = 0;  // where the last point that was kept came from
    const auto goesOnStraight = [&](size_t i) {
        for (size_t p = start + 1; p <= i; ++p)
            if (distanceToSegment(_points[p], _points[kept], _points[i + 1]) > kStraightWithin * _tolerance)
                return false;
        return i - start < kMostDropped;
    };
    size_t needed = 0;
    for (size_t i = 1; i < _points.size(); ++i)
    {
        const double length = (_points[i] - _points[kept]).GetLength();
        const bool isLast = i + 1 == _points.size();
        if (length == 0.0 && !isLast)
            continue;
        if (!isLast && i != needed && length < _tolerance &&
            distanceToSegment(_points[i], _points[kept], _points[i + 1]) <= 0.5 * _tolerance)
            continue;
        if (!isLast && i != needed && goesBack(i))
        {
            // It lies on what follows, so that has to stay.
            needed = i + 1;
            continue;
        }
        if (!isLast && goesOnStraight(i))
            continue;
        if (isLast && length == 0.0)
        {
            // The line ends at the last point's distance all the same.
            _distances[kept] = kept > 0 ? _distances[i] : _distances[kept];
            break;
        }
        // The end stays, so it is the point before it that goes.
        if (!isLast || length >= _tolerance || kept == 0 ||
            distanceToSegment(_points[kept], _points[kept - 1], _points[i]) > 0.5 * _tolerance)
            ++kept;
        _points[kept] = _points[i];
        _distances[kept] = _distances[i];
        start = i;
    }
    _points.resize(std::min(kept + 1, _points.size()));
    _distances.resize(_points.size());
    _closed = _closed && _points.size() > 3;
}

GfVec2d SmoothLine::_direction(size_t from, size_t to) const
{
    return (_points[to] - _points[from]).GetNormalized();
}

// How much the line turns at a point. Next to a very short piece that says little, so points further
// away have a say too.
double SmoothLine::_turn(size_t point) const
{
    const size_t last = _chords();
    const auto step = [&](size_t i, bool ahead) {
        if (ahead)
            return i == last ? size_t(1) : i + 1;
        return i == 0 ? last - 1 : i - 1;
    };
    const auto canStep = [&](size_t i, bool ahead) { return _closed || i != (ahead ? last : 0); };
    size_t before = step(point, false), after = step(point, true);
    const double nearby = angle(_points[point] - _points[before], _points[after] - _points[point]);
    if (nearby > 0.5 * M_PI)
        return nearby;
    const double reach = kNear * _tolerance;
    for (const bool ahead : {false, true})
    {
        size_t& at = ahead ? after : before;
        for (size_t i = 0; i < last && canStep(at, ahead); ++i)
        {
            if ((_points[at] - _points[point]).GetLength() >= reach)
                break;
            at = step(at, ahead);
        }
    }
    return std::min(nearby, angle(_points[point] - _points[before], _points[after] - _points[point]));
}

// Tells corners from points on a curve, and finds the straight pieces that a curve runs into, such as the
// sides of a rounded plate.
void SmoothLine::_findCorners()
{
    const size_t chords = _chords();
    _isCorner.assign(chords + 1, 0);
    _isStraight.assign(chords, 0);
    if (!_closed)
        _isCorner[0] = _isCorner[chords] = 1;
    const double limit = kSlack * _tolerance;
    std::vector<double> turns(chords, 0.0);
    std::vector<size_t> open;
    for (size_t i = _closed ? 0 : 1; i < chords; ++i)
    {
        turns[i] = _turn(i);
        open.push_back(i);
    }
    // A long piece between two much shorter ones, or between one and a corner, is the side of something
    // with a rounded end. The curve would bend it within the tolerance, but one sees that when it is
    // enlarged.
    const auto lengthOf = [&](size_t chord) { return _along[chord + 1] - _along[chord]; };
    for (size_t i = 0; i < chords; ++i)
    {
        bool isSide = true, isRounded = false;
        for (const bool ahead : {false, true})
        {
            const size_t point = ahead ? (_closed ? (i + 1) % chords : i + 1) : i;
            if (point == chords || (point == 0 && !_closed) || turns[point] > kSharpest)
                continue;
            const double other = lengthOf(ahead ? point : (point == 0 ? chords - 1 : point - 1));
            const bool isShort = kLongSide * other < lengthOf(i) && bulge(other, turns[point]) <= limit;
            isSide = isSide && isShort;
            isRounded = isRounded || isShort;
        }
        _isStraight[i] = isSide && isRounded;
    }
    while (!open.empty())
    {
        const size_t point = open.back();
        open.pop_back();
        if (_isCorner[point])
            continue;
        const size_t before = point == 0 ? chords - 1 : point - 1, after = point;
        const double lengths[2] = {_along[before + 1] - _along[before], _along[after + 1] - _along[after]};
        const double turn = turns[point];
        bool isCorner = turn > kSharpest || (_isStraight[before] && _isStraight[after]);
        // On a circle each piece has a part of the turn by its length.
        const double longest = std::max(lengths[0], lengths[1]);
        if (!isCorner && !_isStraight[before] && !_isStraight[after] &&
            bulge(longest, turn * longest / (lengths[0] + lengths[1])) > limit)
        {
            // The longer one can't bend that much. The other one may do so alone.
            const size_t longer = lengths[0] > lengths[1] ? before : after;
            if (bulge(std::min(lengths[0], lengths[1]), turn) > limit)
                isCorner = true;
            else
            {
                _isStraight[longer] = 1;
                const size_t end = longer == before ? before : after + 1;
                const size_t other = _closed ? end % chords : end;
                if (!_isCorner[other])
                    open.push_back(other);
            }
        }
        else if (!isCorner && (_isStraight[before] || _isStraight[after]))
            isCorner = bulge(_isStraight[before] ? lengths[1] : lengths[0], turn) > limit;
        _isCorner[point] = isCorner;
    }
    if (_closed)
        _isCorner[chords] = _isCorner[0];
}

void SmoothLine::_makePieces()
{
    const size_t chords = _chords();
    for (size_t first = 0; first < chords;)
    {
        size_t last = first + 1;
        if (!_isStraight[first])
            while (last < chords && !_isCorner[last] && !_isStraight[last])
                ++last;
        if (_isStraight[first])
            _add({{_points[first], _points[first], _points[last], _points[last]}, true}, first, last);
        else
            _smooth(first, last);
        first = last;
    }
}

bool SmoothLine::_isNearLine(size_t first, size_t last) const
{
    for (size_t i = first + 1; i < last; ++i)
        if (distanceToSegment(_points[i], _points[first], _points[last]) > 0.5 * _tolerance)
            return false;
    return true;
}

// The points from one corner or straight piece to the next.
void SmoothLine::_smooth(size_t first, size_t last)
{
    const size_t chords = _chords();
    const double reach = kReach * _tolerance;
    const bool isRing = _closed && first == 0 && last == chords && !_isCorner[0];
    // What it runs into without a corner.
    const auto neighbor = [&](size_t point, bool ahead) -> GfVec2d {
        if (_isCorner[point])
            return GfVec2d(0.0);
        const size_t chord = ahead ? (point == chords ? 0 : point) : (point == 0 ? chords - 1 : point - 1);
        if (_isStraight[chord])
            return _direction(chord, chord + 1);
        // The start of a closed line, amid a curve.
        const GfVec2d in = _direction(chords - 1, chords), out = _direction(0, 1);
        const double before = _along[chords] - _along[chords - 1], after = _along[1];
        return (in * after + out * before).GetNormalized();
    };
    const GfVec2d start = neighbor(first, false), end = neighbor(last, true);
    const bool isFree = start == GfVec2d(0.0) && end == GfVec2d(0.0);
    if (isFree && !isRing && _points[first] != _points[last] && _isNearLine(first, last))
        return _add({{_points[first], _points[first], _points[last], _points[last]}, true}, first, last);

    // The direction of the circle through a point and two others.
    for (size_t i = first + 1; i < last; ++i)
    {
        size_t before = i - 1, after = i + 1;
        while (before > first && (_points[i] - _points[before]).GetLength() < reach)
            --before;
        while (after < last && (_points[i] - _points[after]).GetLength() < reach)
            ++after;
        const GfVec2d in = _points[i] - _points[before], out = _points[after] - _points[i];
        const double a = in.GetLength(), b = out.GetLength();
        GfVec2d tangent = in * (b / std::max(a, 1e-30)) + out * (a / std::max(b, 1e-30));
        if (tangent.GetLength() < 1e-9 * (a + b))
            tangent = out;
        _tangents[i] = tangent.GetNormalized();
    }
    size_t afterStart = first + 1;
    while (afterStart + 1 < last && (_points[afterStart] - _points[first]).GetLength() < reach)
        ++afterStart;
    size_t beforeEnd = last - 1;
    while (beforeEnd > first + 1 && (_points[last] - _points[beforeEnd]).GetLength() < reach)
        --beforeEnd;
    const GfVec2d in = _direction(first, afterStart), out = _direction(beforeEnd, last);
    if (last == first + 1)
    {
        _tangents[first] = start != GfVec2d(0.0) ? start : end != GfVec2d(0.0) ? mirror(end, in) : in;
        _tangents[last] = end != GfVec2d(0.0) ? end : mirror(_tangents[first], in);
    }
    else
    {
        // Both before either is set: a piece of the line may be the first and the last one.
        const GfVec2d atStart = start != GfVec2d(0.0) ? start : mirror(_tangents[afterStart], in);
        const GfVec2d atEnd = end != GfVec2d(0.0) ? end : mirror(_tangents[beforeEnd], out);
        _tangents[first] = atStart;
        _tangents[last] = atEnd;
    }
    // What follows sets its own direction at the last point.
    _fit(first, last);
}

void SmoothLine::_fit(size_t first, size_t last)
{
    if (_tryFit(first, last))
        return;
    // In the middle, not by length but by how much it bends.
    std::vector<double> bends(last - first + 1, 0.0);
    for (size_t i = first; i < last; ++i)
        bends[i - first + 1] = bends[i - first] + angle(_tangents[i], _tangents[i + 1]) + 1e-9;
    const auto middle = std::lower_bound(bends.begin(), bends.end(), 0.5 * bends.back());
    const size_t split = std::clamp(first + size_t(middle - bends.begin()), first + 1, last - 1);
    _fit(first, split);
    _fit(split, last);
}

// One curve for some points, with the directions at both ends given: its two inner points lie on those
// directions, as far out as makes the squares of all distances least. After P. J. Schneider, "An
// algorithm for automatically fitting digitized curves", Graphics Gems, 1990.
bool SmoothLine::_tryFit(size_t first, size_t last)
{
    const GfVec2d a = _points[first], b = _points[last], in = _tangents[first], out = -_tangents[last];
    const double length = _along[last] - _along[first];
    Bezier curve{{a, a + in * (length / 3.0), b + out * (length / 3.0), b}, false};
    // How far from a straight piece the curve may pass that replaces it.
    const double furthest = kSlack * _tolerance;
    if (last == first + 1)
    {
        for (const double t : {0.25, 0.5, 0.75})
            curve.straight = curve.straight || distanceToSegment(evaluate(curve.p, t), a, b) > furthest;
        _add(curve, first, last);
        return true;
    }

    // The points, and between each two of them one where a curve would pass.
    struct Target
    {
        GfVec2d p;
        double t;
        GfVec2d normal;  // of the curve there, once there is one
    };
    std::vector<Target> targets;
    targets.reserve(2 * (last - first));
    for (size_t i = first; i < last; ++i)
    {
        const double chord = _along[i + 1] - _along[i];
        if (i > first)
            targets.push_back({_points[i], (_along[i] - _along[first]) / length, GfVec2d(0.0)});
        GfVec2d off = (_tangents[i] - _tangents[i + 1]) * (chord / 8.0);
        off *= std::min(1.0, furthest / std::max(off.GetLength(), 1e-30));
        targets.push_back({(_points[i] + _points[i + 1]) * 0.5 + off,
                           (_along[i] + 0.5 * chord - _along[first]) / length, GfVec2d(0.0)});
    }

    const double limit = 0.5 * _tolerance;
    double before = INFINITY;
    for (int step = 0;; ++step)
    {
        double aa = 0.0, ab = 0.0, bb = 0.0, ap = 0.0, bp = 0.0;
        for (const Target& target : targets)
        {
            const double t = target.t, s = 1.0 - t;
            const double u = 3.0 * s * s * t, v = 3.0 * s * t * t;
            const GfVec2d rest = target.p - a * (s * s * s + u) - b * (v + t * t * t);
            // Where a point is along the curve hardly matters, as its parameter follows. With that as
            // strict as the distance beside the curve it would take a great many steps.
            const bool isKnown = target.normal != GfVec2d(0.0);
            const double any = isKnown ? kAlongWeight : 1.0;
            const double inside = GfDot(target.normal, in), outside = GfDot(target.normal, out);
            const double beside = GfDot(target.normal, rest);
            aa += u * u * (inside * inside + any);
            ab += u * v * (inside * outside + any * GfDot(in, out));
            bb += v * v * (outside * outside + any);
            ap += u * (inside * beside + any * GfDot(in, rest));
            bp += v * (outside * beside + any * GfDot(out, rest));
        }
        const double determinant = aa * bb - ab * ab;
        double alpha = 0.0, beta = 0.0;
        if (determinant > 1e-9 * aa * bb)
        {
            alpha = (ap * bb - bp * ab) / determinant;
            beta = (aa * bp - ab * ap) / determinant;
        }
        // An inner point behind its end or far off would make a loop.
        const double shortest = 0.01 * length;
        if (alpha < shortest || beta < shortest || alpha > length || beta > length)
            alpha = beta = length / 3.0;
        curve.p[1] = a + in * alpha;
        curve.p[2] = b + out * beta;

        // The nearest place on the curve to each point, by one step of Newton's method.
        const GfVec2d d[3] = {(curve.p[1] - curve.p[0]) * 3.0, (curve.p[2] - curve.p[1]) * 3.0,
                              (curve.p[3] - curve.p[2]) * 3.0};
        double least = 0.0, worst = 0.0;
        for (Target& target : targets)
        {
            const double t = target.t, s = 1.0 - t;
            const GfVec2d off = evaluate(curve.p, t) - target.p;
            const GfVec2d speed = d[0] * (s * s) + d[1] * (2.0 * s * t) + d[2] * (t * t);
            const GfVec2d change = (d[1] - d[0]) * (2.0 * s) + (d[2] - d[1]) * (2.0 * t);
            const double slope = speed.GetLengthSq() + GfDot(off, change);
            if (slope > 0.0)
                target.t = t - GfDot(off, speed) / slope;
            // In their order still.
            target.t = least = std::clamp(target.t, least, 1.0);
            target.normal = GfVec2d(-speed[1], speed[0]).GetNormalized();
            worst = std::max(worst, (evaluate(curve.p, target.t) - target.p).GetLength());
        }
        if (worst <= limit)
            break;
        // The first steps may go astray before they settle.
        if (step == kFitSteps || (step > 3 && worst > (1.0 - kLeastGain) * before))
            return false;
        before = worst;
    }
    // It may still swing out between them.
    for (size_t i = 0; i <= targets.size(); ++i)
    {
        const double from = i == 0 ? 0.0 : targets[i - 1].t, to = i == targets.size() ? 1.0 : targets[i].t;
        const size_t chord = first + i / 2;
        if (distanceToSegment(evaluate(curve.p, 0.5 * (from + to)), _points[chord], _points[chord + 1]) >
            furthest + limit)
            return false;
    }
    for (size_t i = first + 1; i < last; ++i)
        _parameters[i] = targets[2 * (i - first) - 1].t;
    _add(curve, first, last);
    return true;
}

void SmoothLine::_add(const Bezier& curve, size_t first, size_t last)
{
    Bezier piece = curve;
    const GfVec2d along = piece.p[3] - piece.p[0];
    if (!piece.straight && along != GfVec2d(0.0) &&
        distanceToSegment(piece.p[1], piece.p[0], piece.p[3]) <= 0.5 * _tolerance &&
        distanceToSegment(piece.p[2], piece.p[0], piece.p[3]) <= 0.5 * _tolerance &&
        angle(piece.p[1] - piece.p[0], along) < kStraightest && angle(piece.p[3] - piece.p[2], along) < kStraightest)
    {
        piece.straight = true;
        piece.p[1] = piece.p[0];
        piece.p[2] = piece.p[3];
    }
    if (piece.straight)
        for (size_t i = first + 1; i < last; ++i)
            _parameters[i] = (_along[i] - _along[first]) / (_along[last] - _along[first]);
    _pieces.push_back(piece);
    _ranges.push_back({first, last});
}

// One line for those that go on straight.
void SmoothLine::_mergeStraight()
{
    size_t kept = 0;
    for (size_t i = 1; i < _pieces.size(); ++i)
    {
        const size_t first = _ranges[kept].first, last = _ranges[i].last;
        const GfVec2d along = _points[last] - _points[first];
        if (_pieces[kept].straight && _pieces[i].straight &&
            GfDot(_pieces[kept].p[3] - _pieces[kept].p[0], along) > 0.0 &&
            GfDot(_pieces[i].p[3] - _pieces[i].p[0], along) > 0.0 && _isNearLine(first, last))
        {
            _ranges[kept].last = last;
            _pieces[kept].p[2] = _pieces[kept].p[3] = _points[last];
            for (size_t p = first + 1; p < last; ++p)
                _parameters[p] = (_along[p] - _along[first]) / (_along[last] - _along[first]);
            continue;
        }
        ++kept;
        _pieces[kept] = _pieces[i];
        _ranges[kept] = _ranges[i];
    }
    _pieces.resize(kept + 1);
    _ranges.resize(kept + 1);
}

double SmoothLine::_parameter(size_t piece, double distance) const
{
    const Range& range = _ranges[piece];
    const auto begin = _distances.begin() + std::ptrdiff_t(range.first);
    const auto end = _distances.begin() + std::ptrdiff_t(range.last);
    // The straight piece that the distance is on.
    const size_t next = size_t(std::upper_bound(begin + 1, end, distance) - _distances.begin());
    const double from = next - 1 == range.first ? 0.0 : _parameters[next - 1];
    const double to = next == range.last ? 1.0 : _parameters[next];
    const double length = _distances[next] - _distances[next - 1];
    const double part = length > 0.0 ? (distance - _distances[next - 1]) / length : 0.0;
    return from + (to - from) * std::clamp(part, 0.0, 1.0);
}

std::vector<Bezier> SmoothLine::cut(double from, double to) const
{
    std::vector<Bezier> parts;
    for (size_t i = 0; i < _pieces.size(); ++i)
    {
        const double begin = _distances[_ranges[i].first], end = _distances[_ranges[i].last];
        if (end <= from || begin >= to)
            continue;
        const double a = from <= begin ? 0.0 : _parameter(i, from), b = to >= end ? 1.0 : _parameter(i, to);
        if (a < b)
            parts.push_back(a <= 0.0 && b >= 1.0 ? _pieces[i] : cutBezier(_pieces[i], a, b));
    }
    return parts;
}

GfVec2d SmoothLine::at(double distance) const
{
    for (size_t i = 0; i < _pieces.size(); ++i)
        if (distance <= _distances[_ranges[i].last] || i + 1 == _pieces.size())
        {
            const double t = _parameter(i, distance);
            return _pieces[i].straight ? _pieces[i].p[0] + (_pieces[i].p[3] - _pieces[i].p[0]) * t
                                       : evaluate(_pieces[i].p, t);
        }
    return _points.empty() ? GfVec2d(0.0) : _points[0];
}

}  // namespace usdcc_npr
