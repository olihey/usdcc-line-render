#include "core/curvature.h"

#include "core/mesh.h"
#include "core/surface.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstring>
#include <map>
#include <numeric>
#include <queue>
#include <utility>

PXR_NAMESPACE_USING_DIRECTIVE

namespace usdcc_npr {
namespace {

using Complex = std::complex<double>;

constexpr double kPi = 3.14159265358979323846;

// Over an edge that bends more than that, lines do not go on. A coarse ring of 12 sides bends by 30 degrees.
constexpr double kSharp = 0.64;  // the cosine of 50 degrees
// All lengths are parts of the size of what hangs together.
constexpr double kCalm = 0.12;  // over which directions are evened out
constexpr double kFlow = 0.03;  // the same once it is clear which way each of them points
// Where the two curvatures differ by 1 in the tenth part of the size, the direction is as sure as can be.
constexpr double kSure = 10.0;
constexpr double kPull = 0.05;  // how much the axis counts beside a sure direction
constexpr double kDoubt = 0.5;  // the cosine from which on a direction is clearly the one that is meant
constexpr double kBetter = 0.03;  // how much better the second way to begin has to be
// Below that nothing bends, and the lines are those of the axis.
constexpr double kFlat = 1e-3;
constexpr int kRounds = 60, kMostSteps = 2000;
// Pictures after which something that nobody asked for is forgotten.
constexpr int kKept = 3;

// Turns a vector with its normal, the shortest way.
GfVec3d turned(const GfVec3d& v, const GfVec3d& from, const GfVec3d& to)
{
    const double cosine = GfDot(from, to);
    if (cosine < -0.999)
        return v;
    const GfVec3d around = GfCross(from, to);
    return v * cosine + GfCross(around, v) + around * (GfDot(around, v) / (1.0 + cosine));
}

// Of the angle between two sides, and not so large that one thin triangle decides everything.
double cotangent(const GfVec3d& a, const GfVec3d& b)
{
    return std::clamp(GfDot(a, b) / std::max(GfCross(a, b).GetLength(), 1e-300), 0.02, 20.0);
}

// A piece of a surface without sharp edges, whose parts hang together.
class Piece
{
public:
    // `triangles` has three points for each.
    Piece(std::vector<GfVec3d> points, std::vector<GfVec3i> triangles)
        : _points(std::move(points)), _triangles(std::move(triangles))
    {
    }

    // False when it was stopped.
    bool run(const GfVec3d& axis, bool isAcross, const std::function<bool()>& cancelled, std::vector<double>* numbers)
    {
        std::vector<double> ofAxis(_points.size());
        for (size_t i = 0; i < _points.size(); ++i)
            ofAxis[i] = GfDot(_points[i], axis);
        *numbers = ofAxis;
        if (!_measure() || !_findCurvature())
            return true;
        _findNeighbours();
        if (!_evenOut(cancelled))
            return false;
        _across.resize(_points.size());
        _axis.resize(_points.size());
        double sure = 0.0;
        for (size_t i = 0; i < _points.size(); ++i)
        {
            _across[i] = std::polar(1.0, 0.5 * std::arg(_twice[i]) + (isAcross ? 0.0 : 0.5 * kPi));
            _axis[i] = Complex(GfDot(axis, _x[i]), GfDot(axis, _y[i]));
            sure += _mass[i] * std::abs(_twice[i]);
        }
        if (sure < kFlat * _area)
            return true;

        // A line has no direction, but numbers grow to one side of it. Which side that is can go on from each place to the
        // next, or it goes by the axis. The first has no seams but where the surface has a hole that the lines go around: there
        // numbers that only grow would not fit together. Then the second is better, with a place where they turn.
        double best = -1.0;
        for (const bool isSpread : {true, false})
        {
            std::vector<Complex> flow = isSpread ? _spread() : _axis;
            if (!_agree(isSpread ? 0.0 : kPull, cancelled, &flow))
                return false;
            std::vector<double> found = ofAxis;
            if (!_solve(flow, cancelled, &found))
                return false;
            const double good = _fitOf(found);
            if (good > best + (best < 0.0 ? 0.0 : kBetter))
            {
                best = good;
                *numbers = std::move(found);
            }
        }
        // Numbers say nothing about where they begin. In the mean they are those of the axis, which hardly depends on the
        // triangles that a surface is made of.
        double off = 0.0;
        for (size_t i = 0; i < _points.size(); ++i)
            off += _mass[i] * (ofAxis[i] - (*numbers)[i]);
        for (double& number : *numbers)
            number += off / _area;
        return true;
    }

private:
    struct Neighbour
    {
        int point;
        double weight;
        Complex turn;  // what a direction there is in the axes of this point
    };

    bool _measure()
    {
        GfRange3d bounds;
        for (const GfVec3d& p : _points)
            bounds.UnionWith(p);
        _size = bounds.GetSize().GetLength();
        if (!(_size > 0.0) || !std::isfinite(_size))
            return false;
        _mass.assign(_points.size(), 0.0);
        std::vector<GfVec3d> normals(_points.size(), GfVec3d(0.0));
        std::vector<GfVec3i> kept;
        for (const GfVec3i& t : _triangles)
        {
            const GfVec3d &a = _points[size_t(t[0])], &b = _points[size_t(t[1])], &c = _points[size_t(t[2])];
            const GfVec3d n = GfCross(b - a, c - a);
            const double area = 0.5 * n.GetLength();
            if (!(area > 1e-14 * _size * _size))
                continue;
            kept.push_back(t);
            _normals.push_back(n.GetNormalized());
            _areas.push_back(area);
            _area += area;
            const GfVec3d p[3] = {a, b, c};
            for (int k = 0; k < 3; ++k)
            {
                const GfVec3d one = (p[(k + 1) % 3] - p[k]).GetNormalized();
                const GfVec3d other = (p[(k + 2) % 3] - p[k]).GetNormalized();
                normals[size_t(t[k])] += _normals.back() * std::acos(std::clamp(GfDot(one, other), -1.0, 1.0));
                _mass[size_t(t[k])] += area / 3.0;
            }
        }
        _triangles = std::move(kept);
        if (_triangles.empty())
            return false;
        _n.resize(_points.size());
        _x.resize(_points.size());
        _y.resize(_points.size());
        for (size_t i = 0; i < _points.size(); ++i)
        {
            const double length = normals[i].GetLength();
            _n[i] = length > 0.0 ? normals[i] / length : GfVec3d(0, 0, 1);
            const GfVec3d any = std::abs(_n[i][0]) < 0.7 ? GfVec3d(1, 0, 0) : GfVec3d(0, 1, 0);
            _x[i] = (any - _n[i] * GfDot(any, _n[i])).GetNormalized();
            _y[i] = GfCross(_n[i], _x[i]);
        }
        return true;
    }

    // How each point bends, from how the normals of each triangle change along its sides, as in Rusinkiewicz, "Estimating
    // Curvatures and Their Derivatives on Triangle Meshes", 2004. False if nothing bends.
    bool _findCurvature()
    {
        std::vector<GfVec3d> bends(_points.size(), GfVec3d(0.0));
        for (size_t f = 0; f < _triangles.size(); ++f)
        {
            const GfVec3i& t = _triangles[f];
            const GfVec3d &normal = _normals[f], x = (_points[size_t(t[1])] - _points[size_t(t[0])]).GetNormalized(),
                          y = GfCross(normal, x);
            // The three numbers of a symmetric matrix that fit six equations best.
            GfMatrix3d matrix(0.0);
            GfVec3d right(0.0);
            for (int k = 0; k < 3; ++k)
            {
                const size_t i = size_t(t[k]), j = size_t(t[(k + 1) % 3]);
                const GfVec3d side = _points[j] - _points[i], change = _n[j] - _n[i];
                const double u = GfDot(side, x), v = GfDot(side, y);
                const GfVec3d rows[2] = {GfVec3d(u, v, 0), GfVec3d(0, u, v)};
                const double values[2] = {GfDot(change, x), GfDot(change, y)};
                for (int r = 0; r < 2; ++r)
                {
                    for (int a = 0; a < 3; ++a)
                        for (int b = 0; b < 3; ++b)
                            matrix[a][b] += rows[r][a] * rows[r][b];
                    right += rows[r] * values[r];
                }
            }
            double determinant = 0.0;
            const GfMatrix3d inverse = matrix.GetInverse(&determinant, 0.0);
            if (!(std::abs(determinant) > 0.0))
                continue;
            const GfVec3d bend = right * inverse;
            if (!std::isfinite(bend.GetLength()))
                continue;
            for (int k = 0; k < 3; ++k)
            {
                const size_t i = size_t(t[k]);
                const GfVec3d ownX = turned(x, normal, _n[i]), ownY = turned(y, normal, _n[i]);
                const double a = GfDot(_x[i], ownX), b = GfDot(_x[i], ownY), c = GfDot(_y[i], ownX), d = GfDot(_y[i], ownY);
                const auto along = [&](double u1, double v1, double u2, double v2) {
                    return bend[0] * u1 * u2 + bend[1] * (u1 * v2 + v1 * u2) + bend[2] * v1 * v2;
                };
                bends[i] += GfVec3d(along(a, b, a, b), along(a, b, c, d), along(c, d, c, d)) * (_areas[f] / 3.0);
            }
        }
        // Twice the angle, as a direction and its opposite are the same. As long as it is sure.
        _first.assign(_points.size(), 0.0);
        double most = 0.0;
        for (size_t i = 0; i < _points.size(); ++i)
        {
            if (!(_mass[i] > 0.0))
                continue;
            const GfVec3d bend = bends[i] / _mass[i];
            const double half = std::hypot(0.5 * (bend[0] - bend[2]), bend[1]), mean = 0.5 * (bend[0] + bend[2]);
            double angle = std::atan2(2.0 * bend[1], bend[0] - bend[2]);
            // The one that bends the most, which in a groove is the one below zero.
            if (mean < 0.0)
                angle += kPi;
            // On a saddle both bend as much.
            const double sure = std::min(2.0 * half * _size / kSure, 1.0) *
                                std::min(std::abs(mean) / (0.25 * half + 1e-300), 1.0);
            _first[i] = std::polar(sure, angle);
            most = std::max(most, sure);
        }
        return most > kFlat;
    }

    void _findNeighbours()
    {
        struct Side
        {
            int from, to;
            double weight;
        };
        std::vector<Side> sides;
        sides.reserve(6 * _triangles.size());
        for (const GfVec3i& t : _triangles)
            for (int k = 0; k < 3; ++k)
            {
                const int i = t[(k + 1) % 3], j = t[(k + 2) % 3];
                const GfVec3d& p = _points[size_t(t[k])];
                const double weight = 0.5 * cotangent(_points[size_t(i)] - p, _points[size_t(j)] - p);
                sides.push_back({i, j, weight});
                sides.push_back({j, i, weight});
            }
        std::stable_sort(sides.begin(), sides.end(),
                         [](const Side& a, const Side& b) { return std::tie(a.from, a.to) < std::tie(b.from, b.to); });
        _begins.assign(_points.size() + 1, 0);
        _sums.assign(_points.size(), 0.0);
        for (size_t k = 0; k < sides.size();)
        {
            const size_t i = size_t(sides[k].from), j = size_t(sides[k].to);
            double weight = 0.0;
            for (const int to = sides[k].to; k < sides.size() && size_t(sides[k].from) == i && sides[k].to == to; ++k)
                weight += sides[k].weight;
            const GfVec3d x = turned(_x[j], _n[j], _n[i]);
            const Complex turn(GfDot(x, _x[i]), GfDot(x, _y[i]));
            const double length = std::abs(turn);
            _neighbours.push_back({int(j), weight, length > 0.0 ? turn / length : Complex(1.0)});
            _sums[i] += weight;
            ++_begins[i + 1];
        }
        std::partial_sum(_begins.begin(), _begins.end(), _begins.begin());
    }

    // Directions that are as `right` wants them where `own` is large, and even where it is not: those around a point
    // count by `reach`. `turns` is how often a direction's angle is taken. By conjugate gradients, as anything that goes
    // from neighbour to neighbour gets less far the finer a mesh is, and the lines must not go by that.
    bool _even(const std::vector<double>& own, const std::vector<Complex>& right, double reach, int turns, double enough,
               const std::function<bool()>& cancelled, std::vector<Complex>* directions) const
    {
        const size_t count = _points.size();
        const auto apply = [&](const std::vector<Complex>& in, std::vector<Complex>* out) {
            for (size_t i = 0; i < count; ++i)
            {
                Complex sum = (own[i] + reach * _sums[i]) * in[i];
                for (size_t k = _begins[i]; k < _begins[i + 1]; ++k)
                {
                    const Neighbour& other = _neighbours[k];
                    const Complex turn = turns == 2 ? other.turn * other.turn : other.turn;
                    sum -= reach * other.weight * turn * in[size_t(other.point)];
                }
                (*out)[i] = sum;
            }
        };
        const auto eased = [&](size_t i, const Complex& value) {
            const double weight = own[i] + reach * _sums[i];
            return weight > 0.0 ? value / weight : Complex(0.0);
        };
        std::vector<Complex> rest(count), way(count), image(count);
        apply(*directions, &image);
        double left = 0.0, whole = 0.0;
        for (size_t i = 0; i < count; ++i)
        {
            rest[i] = right[i] - image[i];
            way[i] = eased(i, rest[i]);
            left += (std::conj(rest[i]) * way[i]).real();
            whole += (std::conj(right[i]) * eased(i, right[i])).real();
        }
        for (int step = 0; step < kMostSteps && left > enough * whole; ++step)
        {
            if (cancelled && cancelled())
                return false;
            apply(way, &image);
            double along = 0.0;
            for (size_t i = 0; i < count; ++i)
                along += (std::conj(way[i]) * image[i]).real();
            if (!(along > 0.0))
                break;
            const double length = left / along;
            double now = 0.0;
            for (size_t i = 0; i < count; ++i)
            {
                (*directions)[i] += length * way[i];
                rest[i] -= length * image[i];
                now += (std::conj(rest[i]) * eased(i, rest[i])).real();
            }
            const double more = now / left;
            left = now;
            for (size_t i = 0; i < count; ++i)
                way[i] = eased(i, rest[i]) + more * way[i];
        }
        return true;
    }

    // What is sure decides for what is not, and noise goes.
    bool _evenOut(const std::function<bool()>& cancelled)
    {
        std::vector<double> own(_points.size());
        std::vector<Complex> right(_points.size());
        for (size_t i = 0; i < _points.size(); ++i)
        {
            own[i] = _mass[i] * (std::abs(_first[i]) + 1e-6);
            right[i] = _mass[i] * _first[i];
        }
        _twice = _first;
        return _even(own, right, kCalm * _size * kCalm * _size, 2, 1e-8, cancelled, &_twice);
    }

    // A side for each direction: from the surest place on, each as the neighbour that it is most like.
    std::vector<Complex> _spread() const
    {
        std::vector<Complex> flow(_points.size()), wanted(_points.size());
        std::vector<double> likes(_points.size(), -1.0);
        std::vector<char> isDone(_points.size(), 0);
        size_t first = 0;
        double most = -1.0;
        for (size_t i = 0; i < _points.size(); ++i)
            if (const double sure = std::abs(_twice[i]) * std::abs(_axis[i]); sure > most)
            {
                most = sure;
                first = i;
            }
        wanted[first] = _axis[first];
        std::priority_queue<std::pair<double, size_t>> next;
        next.push({1.0, first});
        while (!next.empty())
        {
            const size_t i = next.top().second;
            next.pop();
            if (isDone[i])
                continue;
            isDone[i] = 1;
            flow[i] = (_across[i] * std::conj(wanted[i])).real() < 0.0 ? -_across[i] : _across[i];
            for (size_t k = _begins[i]; k < _begins[i + 1]; ++k)
            {
                const size_t j = size_t(_neighbours[k].point);
                if (isDone[j])
                    continue;
                const Complex there = flow[i] * std::conj(_neighbours[k].turn);
                const double like = std::abs(_twice[j]) * std::abs((_across[j] * std::conj(there)).real());
                if (like > likes[j])
                {
                    likes[j] = like;
                    wanted[j] = there;
                    next.push({like, j});
                }
            }
        }
        // And all of them to the side of the axis.
        double sum = 0.0;
        for (size_t i = 0; i < _points.size(); ++i)
            sum += _mass[i] * (flow[i] * std::conj(_axis[i])).real();
        if (sum < 0.0)
            for (Complex& one : flow)
                one = -one;
        return flow;
    }

    // Each direction takes the side that the ones around it have, until all agree as far as they can.
    bool _agree(double pull, const std::function<bool()>& cancelled, std::vector<Complex>* flow) const
    {
        std::vector<double> own(_points.size());
        std::vector<Complex> right(_points.size());
        for (size_t i = 0; i < _points.size(); ++i)
            own[i] = _mass[i] * (std::abs(_twice[i]) + pull + 1e-9);
        for (int round = 0; round < kRounds; ++round)
        {
            for (size_t i = 0; i < _points.size(); ++i)
            {
                const Complex here = (*flow)[i];
                const double cosine = (here * std::conj(_across[i])).real() / std::max(std::abs(here), 1e-12);
                const double side = std::clamp(cosine / kDoubt, -1.0, 1.0);
                right[i] = _mass[i] * (std::abs(_twice[i]) * side * _across[i] + pull * _axis[i]);
            }
            const std::vector<Complex> before = *flow;
            if (!_even(own, right, kFlow * _size * kFlow * _size, 1, 1e-6, cancelled, flow))
                return false;
            double changed = 0.0;
            for (size_t i = 0; i < _points.size(); ++i)
                changed += _mass[i] * std::norm((*flow)[i] - before[i]);
            if (changed < 1e-5 * _area)
                break;
        }
        return true;
    }

    // Numbers that change along the flow by as much as a place moves, as well as they can.
    bool _solve(const std::vector<Complex>& flow, const std::function<bool()>& cancelled, std::vector<double>* numbers) const
    {
        const size_t count = _points.size();
        std::vector<double> right(count, 0.0);
        std::vector<GfVec3d> ways(count);
        for (size_t i = 0; i < count; ++i)
        {
            // Around a place where directions meet there is none, and the numbers are as flat as that.
            const Complex way = flow[i] / std::max(std::abs(flow[i]), 0.15);
            ways[i] = _x[i] * way.real() + _y[i] * way.imag();
        }
        for (size_t f = 0; f < _triangles.size(); ++f)
        {
            const GfVec3i& t = _triangles[f];
            GfVec3d way(0.0);
            for (int k = 0; k < 3; ++k)
                way += turned(ways[size_t(t[k])], _n[size_t(t[k])], _normals[f]) / 3.0;
            for (int k = 0; k < 3; ++k)
            {
                const size_t i = size_t(t[(k + 1) % 3]), j = size_t(t[(k + 2) % 3]);
                const GfVec3d& p = _points[size_t(t[k])];
                const double flux = 0.5 * cotangent(_points[i] - p, _points[j] - p) * GfDot(way, _points[j] - _points[i]);
                right[j] += flux;
                right[i] -= flux;
            }
        }
        // By conjugate gradients.
        const auto apply = [&](const std::vector<double>& in, std::vector<double>* out) {
            for (size_t i = 0; i < count; ++i)
            {
                double sum = _sums[i] * in[i];
                for (size_t k = _begins[i]; k < _begins[i + 1]; ++k)
                    sum -= _neighbours[k].weight * in[size_t(_neighbours[k].point)];
                (*out)[i] = sum;
            }
        };
        const auto eased = [&](size_t i, double value) { return _sums[i] > 0.0 ? value / _sums[i] : 0.0; };
        std::vector<double> rest(count), way(count), image(count);
        apply(*numbers, &image);
        double left = 0.0;
        for (size_t i = 0; i < count; ++i)
        {
            rest[i] = right[i] - image[i];
            way[i] = eased(i, rest[i]);
            left += rest[i] * way[i];
        }
        const double enough = 1e-10 * left;
        for (int step = 0; step < kMostSteps && left > enough && left > 0.0; ++step)
        {
            if (cancelled && cancelled())
                return false;
            apply(way, &image);
            double along = 0.0;
            for (size_t i = 0; i < count; ++i)
                along += way[i] * image[i];
            if (!(along > 0.0))
                break;
            const double length = left / along;
            double now = 0.0;
            for (size_t i = 0; i < count; ++i)
            {
                (*numbers)[i] += length * way[i];
                rest[i] -= length * image[i];
                now += rest[i] * eased(i, rest[i]);
            }
            const double more = now / left;
            left = now;
            for (size_t i = 0; i < count; ++i)
                way[i] = eased(i, rest[i]) + more * way[i];
        }
        return true;
    }

    // From 0 to 1: how well the lines go along the curvature, where that is sure, and how even they are.
    double _fitOf(const std::vector<double>& numbers) const
    {
        double good = 0.0, all = 0.0;
        for (size_t f = 0; f < _triangles.size(); ++f)
        {
            const GfVec3i& t = _triangles[f];
            GfVec3d slope(0.0);
            for (int k = 0; k < 3; ++k)
                slope += GfCross(_normals[f], _points[size_t(t[(k + 2) % 3])] - _points[size_t(t[(k + 1) % 3])]) *
                         (numbers[size_t(t[k])] / (2.0 * _areas[f]));
            const double steep = std::max(slope.GetLength(), 1.0);
            for (int k = 0; k < 3; ++k)
            {
                const size_t i = size_t(t[k]);
                const GfVec3d way = turned(_x[i] * _across[i].real() + _y[i] * _across[i].imag(), _n[i], _normals[f]);
                const double weight = _areas[f] * std::abs(_twice[i]);
                good += weight * std::abs(GfDot(way, slope)) / (steep * steep);
                all += weight;
            }
        }
        return all > 0.0 ? good / all : 0.0;
    }

    std::vector<GfVec3d> _points;
    std::vector<GfVec3i> _triangles;
    double _size = 0.0, _area = 0.0;
    std::vector<GfVec3d> _normals;  // of the triangles
    std::vector<double> _areas;
    std::vector<double> _mass;           // the part of the area that belongs to each point
    std::vector<GfVec3d> _n, _x, _y;     // the normal of each point, and two axes beside it
    std::vector<Neighbour> _neighbours;  // those of the first point, then those of the next one
    std::vector<size_t> _begins;
    std::vector<double> _sums;  // of the weights of each
    std::vector<Complex> _first, _twice;  // the way that it bends the most, by twice its angle: as found, and evened out
    std::vector<Complex> _across;  // across the lines
    std::vector<Complex> _axis;
};

// The first of those that are one with something.
int firstOf(std::vector<int>& first, int i)
{
    while (first[size_t(i)] != i)
        i = first[size_t(i)] = first[size_t(first[size_t(i)])];
    return i;
}

void unite(std::vector<int>& first, int a, int b)
{
    a = firstOf(first, a);
    b = firstOf(first, b);
    first[size_t(std::max(a, b))] = std::min(a, b);
}

}  // namespace

std::vector<double> numbersAlongCurvature(const std::vector<GfVec3d>& corners, const GfVec3d& axis, bool isAcross,
                                          bool hasSharpEdges, const std::function<bool()>& cancelled)
{
    const size_t count = corners.size() / 3;
    std::vector<double> numbers(3 * count);
    for (size_t i = 0; i < numbers.size(); ++i)
        numbers[i] = GfDot(corners[i], axis);

    // What is at one place.
    std::vector<int> order(3 * count), place(3 * count);
    std::iota(order.begin(), order.end(), 0);
    const auto isBefore = [&](int a, int b) {
        const GfVec3d &p = corners[size_t(a)], &q = corners[size_t(b)];
        return std::tie(p[0], p[1], p[2], a) < std::tie(q[0], q[1], q[2], b);
    };
    const bool isFinite = std::all_of(corners.begin(), corners.end(),
                                      [](const GfVec3d& p) { return std::isfinite(p.GetLength()); });
    if (!isFinite || count == 0)
        return numbers;
    std::sort(order.begin(), order.end(), isBefore);
    for (size_t k = 0; k < order.size(); ++k)
    {
        const bool isSame = k > 0 && corners[size_t(order[k])] == corners[size_t(order[k - 1])];
        place[size_t(order[k])] = isSame ? place[size_t(order[k - 1])] : order[k];
    }

    // The corners on both sides of an edge that is not sharp are one point.
    struct Side
    {
        int low, high;      // places
        int ofLow, ofHigh;  // corners
    };
    std::vector<Side> sides;
    sides.reserve(3 * count);
    std::vector<GfVec3d> normals(count);
    std::vector<char> isFlat(count, 0);
    for (size_t t = 0; t < count; ++t)
    {
        const GfVec3d n = GfCross(corners[3 * t + 1] - corners[3 * t], corners[3 * t + 2] - corners[3 * t]);
        const double length = n.GetLength();
        isFlat[t] = !(length > 0.0);
        normals[t] = isFlat[t] ? GfVec3d(0.0) : n / length;
        for (int k = 0; k < 3; ++k)
        {
            const int a = int(3 * t) + k, b = int(3 * t) + (k + 1) % 3;
            if (place[size_t(a)] == place[size_t(b)])
                continue;
            const bool isUp = place[size_t(a)] < place[size_t(b)];
            const int low = isUp ? a : b, high = isUp ? b : a;
            sides.push_back({place[size_t(low)], place[size_t(high)], low, high});
        }
    }
    std::sort(sides.begin(), sides.end(),
              [](const Side& a, const Side& b) { return std::tie(a.low, a.high, a.ofLow) < std::tie(b.low, b.high, b.ofLow); });
    std::vector<int> point(3 * count), part(3 * count);
    std::iota(point.begin(), point.end(), 0);
    for (size_t k = 1; k < sides.size(); ++k)
        // All that share an edge come after each other.
        for (size_t other = k; other-- > 0 && k - other < 8 && sides[other].low == sides[k].low &&
                               sides[other].high == sides[k].high;)
        {
            const size_t one = size_t(sides[k].ofLow / 3), two = size_t(sides[other].ofLow / 3);
            if (hasSharpEdges && !isFlat[one] && !isFlat[two] && GfDot(normals[one], normals[two]) < kSharp)
                continue;
            unite(point, sides[k].ofLow, sides[other].ofLow);
            unite(point, sides[k].ofHigh, sides[other].ofHigh);
        }
    for (size_t i = 0; i < point.size(); ++i)
        point[i] = firstOf(point, int(i));
    part = point;
    for (size_t t = 0; t < count; ++t)
    {
        unite(part, part[3 * t], part[3 * t + 1]);
        unite(part, part[3 * t], part[3 * t + 2]);
    }

    // Each part by itself.
    std::map<int, std::vector<int>> parts;
    for (size_t t = 0; t < count; ++t)
        parts[firstOf(part, int(3 * t))].push_back(int(t));
    std::vector<const std::vector<int>*> list;
    for (const auto& one : parts)
        list.push_back(&one.second);
    std::atomic<bool> isStopped{false};
    WorkParallelForN(list.size(), [&](size_t begin, size_t end) {
        for (size_t k = begin; k < end && !isStopped; ++k)
        {
            std::map<int, int> indices;
            std::vector<GfVec3d> points;
            std::vector<GfVec3i> triangles;
            for (const int t : *list[k])
            {
                GfVec3i triangle;
                for (int i = 0; i < 3; ++i)
                {
                    const int first = point[size_t(3 * t + i)];
                    const auto [found, isNew] = indices.emplace(first, int(points.size()));
                    if (isNew)
                        points.push_back(corners[size_t(first)]);
                    triangle[i] = found->second;
                }
                triangles.push_back(triangle);
            }
            std::vector<double> found;
            if (!Piece(std::move(points), triangles).run(axis, isAcross, cancelled, &found))
            {
                isStopped = true;
                break;
            }
            for (size_t n = 0; n < triangles.size(); ++n)
                for (int i = 0; i < 3; ++i)
                    numbers[size_t(3 * (*list[k])[n] + i)] = found[size_t(triangles[n][i])];
        }
    });
    if (isStopped)
        return {};
    return numbers;
}

namespace {

uint64_t hashOf(const std::vector<GfVec3f>& places)
{
    uint64_t hash = 0xcbf29ce484222325ull ^ places.size();
    for (const GfVec3f& place : places)
        for (int k = 0; k < 3; ++k)
        {
            const float value = place[k] + 0.0f;  // no -0, which has other bits
            uint32_t bits;
            std::memcpy(&bits, &value, sizeof(bits));
            hash = (hash ^ bits) * 0x9e3779b97f4a7c15ull;
            hash ^= hash >> 29;
        }
    return hash;
}

// Where the corners of the triangles are at rest.
std::vector<GfVec3f> cornersOf(const Mesh& mesh)
{
    if (!mesh.restCorners().empty())
        return mesh.restCorners();
    std::vector<GfVec3f> corners;
    corners.reserve(3 * mesh.triangles().size());
    for (const GfVec3i& triangle : mesh.triangles())
        for (int k = 0; k < 3; ++k)
            corners.push_back(mesh.points()[size_t(triangle[k])]);
    return corners;
}

std::vector<GfVec3f> cornersOf(const MeshInput& cage, bool hasRest)
{
    const GfVec3f* const places = hasRest ? cage.rest.cdata() : cage.points.cdata();
    std::vector<GfVec3f> corners;
    corners.reserve(3 * cage.triangles.size());
    for (const GfVec3i& triangle : cage.triangles)
        for (int k = 0; k < 3; ++k)
            corners.push_back(places[size_t(triangle[k])]);
    return corners;
}

// Those of a shape that is turned around an axis: rings, and along it the planes that are most like those of `axis`. On its
// flat ends the rings would be nothing. A ball has none, and -1 as `around`.
std::vector<double> numbersAround(const std::vector<GfVec3f>& corners, const GfMatrix3d& stretch, int around,
                                  const GfVec3d& axis, bool isAcross)
{
    GfVec3d own = axis;
    if (around >= 0)
    {
        own = GfVec3d(0.0);
        own[around] = 1.0;
        own = (own * stretch).GetNormalized();
    }
    GfVec3d along = axis - own * GfDot(axis, own);
    if (along.GetLength() < 0.1)
        along = GfCross(own, std::abs(own[0]) < 0.7 ? GfVec3d(1, 0, 0) : GfVec3d(0, 1, 0));
    along.Normalize();
    const GfVec3d ring = GfDot(axis, own) < 0.0 ? -own : own;
    std::vector<double> numbers(corners.size());
    for (size_t t = 0; t + 2 < corners.size(); t += 3)
    {
        const bool isEnd = around < 0 || (corners[t][around] == corners[t + 1][around] &&
                                          corners[t][around] == corners[t + 2][around]);
        for (size_t k = t; k < t + 3; ++k)
            numbers[k] = GfDot(GfVec3d(corners[k]) * stretch, isEnd ? axis : isAcross ? along : ring);
    }
    return numbers;
}

}  // namespace

std::shared_ptr<const std::vector<double>> CurvatureCache::find(const Mesh& mesh, const GfMatrix3d& toOwn,
                                                                const GfVec3d& axis, bool isAcross,
                                                                const std::function<bool()>& cancelled, double* scale)
{
    *scale = std::cbrt(std::abs(toOwn.GetDeterminant()));
    if (!(*scale > 0.0) || !std::isfinite(*scale))
        *scale = 1.0;
    const GfMatrix3d stretch = toOwn * (1.0 / *scale);
    std::array<int, 12> look;
    for (int i = 0; i < 9; ++i)
        look[size_t(i)] = int(std::lround(std::clamp(stretch[i / 3][i % 3], -1e5, 1e5) * 1e4));
    for (int i = 0; i < 3; ++i)
        look[size_t(9 + i)] = int(std::lround(axis[i] * 1e6));

    Entry& ofMesh = _ofMeshes[Key(mesh.version(), look, isAcross)];
    ofMesh.unused = 0;
    if (ofMesh.numbers)
    {
        if (ofMesh.shape)
            _ofShapes.at(*ofMesh.shape).unused = 0;
        return ofMesh.numbers;
    }
    const size_t count = 3 * mesh.triangles().size();
    const Surface* const surface = mesh.surface();
    const MeshInput* const cage = surface ? surface->cage() : nullptr;
    const bool hasRest = cage && cage->rest.size() == cage->points.size() && !mesh.restCorners().empty();
    const std::vector<GfVec3f> places = cage ? cornersOf(*cage, hasRest) : cornersOf(mesh);
    if (surface && !cage)
    {
        ofMesh.numbers = std::make_shared<const std::vector<double>>(
            numbersAround(places, stretch, surface->turnsAround(), axis, isAcross));
        return ofMesh.numbers;
    }

    ofMesh.shape = Key(hashOf(places) + (cage ? 1 : 0), look, isAcross);
    Entry& ofShape = _ofShapes[*ofMesh.shape];
    ofShape.unused = 0;
    if (!ofShape.numbers)
    {
        std::vector<GfVec3d> corners(places.size());
        for (size_t i = 0; i < places.size(); ++i)
            corners[i] = GfVec3d(places[i]) * stretch;
        // An edge of a cage is round on the surface.
        std::vector<double> found = numbersAlongCurvature(corners, axis, isAcross, !cage, cancelled);
        if (found.size() != corners.size())
            return nullptr;
        ofShape.numbers = std::make_shared<const std::vector<double>>(std::move(found));
    }
    if (!cage)
    {
        ofMesh.numbers = ofShape.numbers;
        return ofMesh.numbers;
    }
    std::vector<float> ofCage(cage->points.size(), 0.0f);
    for (size_t i = 0; i < places.size(); ++i)
        ofCage[size_t(cage->triangles.AsConst()[i / 3][int(i % 3)])] = float((*ofShape.numbers)[i]);
    const std::vector<float> carried = mesh.carried(ofCage);
    std::vector<double> numbers(carried.begin(), carried.end());
    numbers.resize(count, 0.0);
    ofMesh.numbers = std::make_shared<const std::vector<double>>(std::move(numbers));
    return ofMesh.numbers;
}

void CurvatureCache::endPicture()
{
    for (std::map<Key, Entry>* const all : {&_ofMeshes, &_ofShapes})
        for (auto one = all->begin(); one != all->end();)
            one = ++one->second.unused > kKept ? all->erase(one) : std::next(one);
}

}  // namespace usdcc_npr
