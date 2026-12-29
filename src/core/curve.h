// Smooth curves in place of the straight pieces that stand for them.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/gf/vec2d.h>

#include <cstddef>
#include <vector>

namespace usdcc_npr {

// A cubic Bézier curve, or a straight line from the first point to the last.
struct Bezier
{
    pxr::GfVec2d p[4];
    bool straight;
};

// The part of a curve between two of its parameters.
Bezier cutBezier(const Bezier& curve, double from, double to);

// A run of straight pieces as lines and curves that go on into each other without a corner. What is a
// corner and what is a curve follows from `tolerance`, which is how far the straight pieces may be from
// the curve they stand for: where a smooth curve through the points would be further away than that, the
// points are those of a polygon, and it stays one. Neither is further than twice the tolerance from the
// other, and mostly much less.
class SmoothLine
{
public:
    // `distances` never fall, and are what cut() and at() count in. A closed line repeats its first
    // point at the end.
    SmoothLine(std::vector<pxr::GfVec2d> points, std::vector<double> distances, bool closed, double tolerance);

    // Each starts where the one before it ends. None for a line without a length.
    const std::vector<Bezier>& pieces() const { return _pieces; }

    // The part between two distances.
    std::vector<Bezier> cut(double from, double to) const;
    pxr::GfVec2d at(double distance) const;

private:
    struct Range
    {
        size_t first, last;  // points
    };

    void _dropPoints();
    void _findCorners();
    void _makePieces();
    void _smooth(size_t first, size_t last);
    void _fit(size_t first, size_t last);
    bool _tryFit(size_t first, size_t last);
    void _add(const Bezier& curve, size_t first, size_t last);
    void _mergeStraight();

    size_t _chords() const { return _points.size() - 1; }
    pxr::GfVec2d _direction(size_t from, size_t to) const;
    double _turn(size_t point) const;
    bool _isNearLine(size_t first, size_t last) const;
    double _parameter(size_t piece, double distance) const;

    std::vector<pxr::GfVec2d> _points;
    std::vector<double> _distances;
    bool _closed;
    double _tolerance;

    std::vector<double> _along;     // the length of the straight pieces up to each point
    std::vector<char> _isCorner;    // of a closed line's two ends the first one counts
    std::vector<char> _isStraight;  // the pieces that no curve may bend
    std::vector<pxr::GfVec2d> _tangents;
    std::vector<double> _parameters;  // of the points within their piece
    std::vector<Bezier> _pieces;
    std::vector<Range> _ranges;  // of each piece
};

}  // namespace usdcc_npr
