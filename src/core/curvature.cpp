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
constexpr double kBetter = 0.03;  // how much better another way has to be
constexpr double kUneven = 2.0;  // how uneven the distances of lines may be
constexpr double kSeamless = 0.95;  // from that on no other is looked for
// Below that nothing bends, and the lines are those of the axis.
constexpr double kFlat = 1e-3;
constexpr int kRounds = 60, kMostSteps = 2000;
// Parts with more points than that have the lines of the planes, or a picture would take too long.
constexpr size_t kMostPoints = 300000;
// Of how much more a surface is bent one way than the other, in the mean: below that a part is round as a ball.
constexpr double kRound = 0.3;
// A round part goes by another one that is so many times larger, if it is as near as its own size.
constexpr double kHost = 3.0;
constexpr size_t kMostLooked = 50000000;  // triangles that are looked at for that
// Ways around a part that are tried for numbers that do not fit together on them.
constexpr size_t kMostWays = 12;
// The largest part of a period from a point of a cage to the next, or what is between them could not tell where it is.
constexpr double kMostOfPeriod = 0.125;
constexpr size_t kBlock = 4096;  // points that one thread takes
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

// Runs something for all numbers below `count`, in blocks that do not go by the machine.
template <class Do>
void forBlocks(size_t count, Do&& run)
{
    if (count <= kBlock)
    {
        run(size_t(0), count);
        return;
    }
    WorkParallelForN((count + kBlock - 1) / kBlock, [&](size_t begin, size_t end) {
        for (size_t block = begin; block < end; ++block)
            run(block * kBlock, std::min((block + 1) * kBlock, count));
    });
}

// The sum of something over all of them, which is the same each time.
template <class Of>
double sumOf(size_t count, Of&& of)
{
    std::vector<double> sums((count + kBlock - 1) / kBlock, 0.0);
    forBlocks(count, [&](size_t begin, size_t end) {
        double sum = 0.0;
        for (size_t i = begin; i < end; ++i)
            sum += of(i);
        sums[begin / kBlock] += sum;
    });
    return std::accumulate(sums.begin(), sums.end(), 0.0);
}

// Equations between neighbours: what each point has times `own`, and what its neighbours have times `weight`, is given.
// They are the same seen from both sides, but for the sign of the angle.
struct Equations
{
    std::vector<double> own;
    std::vector<size_t> begins;  // of the neighbours of each point, with the end
    std::vector<int> others;
    std::vector<Complex> weights;

    size_t count() const { return own.size(); }
    void apply(const std::vector<Complex>& in, std::vector<Complex>* out) const
    {
        forBlocks(count(), [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
            {
                Complex sum = own[i] * in[i];
                for (size_t k = begins[i]; k < begins[i + 1]; ++k)
                    sum += weights[k] * in[size_t(others[k])];
                (*out)[i] = sum;
            }
        });
    }
    Complex eased(size_t i, const Complex& value) const { return own[i] > 0.0 ? value / own[i] : Complex(0.0); }
};

// Solves them by conjugate gradients, whose steps come from ever coarser versions of the same equations. So their number
// hardly goes by how many points there are.
class Solver
{
public:
    explicit Solver(Equations equations)
    {
        _levels.push_back({std::move(equations), {}, {}, {}, {}, {}});
        while (_levels.back().equations.count() > kCoarsest && _coarsen())
        {
        }
        for (Level& level : _levels)
            for (std::vector<Complex>* const room : {&level.right, &level.found, &level.image})
                room->resize(level.equations.count());
    }

    // From what `found` has. False when it was stopped.
    bool solve(const std::vector<Complex>& right, double enough, const std::function<bool()>& cancelled,
               std::vector<Complex>* found)
    {
        const Equations& all = _levels[0].equations;
        const size_t count = all.count();
        std::vector<Complex> rest(count), eased(count), way(count), image(count);
        all.apply(*found, &image);
        forBlocks(count, [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                rest[i] = right[i] - image[i];
        });
        const auto lengthOf = [&](const std::vector<Complex>& of) {
            return sumOf(count, [&](size_t i) { return (std::conj(of[i]) * all.eased(i, of[i])).real(); });
        };
        const double most = enough * lengthOf(right);
        double left = 0.0;
        for (int step = 0; step < kMostSteps && lengthOf(rest) > most; ++step)
        {
            if (cancelled && cancelled())
                return false;
            _ease(rest, &eased);
            const double now = sumOf(count, [&](size_t i) { return (std::conj(rest[i]) * eased[i]).real(); });
            if (!(now > 0.0))
                break;
            const double more = step > 0 ? now / left : 0.0;
            left = now;
            forBlocks(count, [&](size_t begin, size_t end) {
                for (size_t i = begin; i < end; ++i)
                    way[i] = eased[i] + more * way[i];
            });
            all.apply(way, &image);
            const double along = sumOf(count, [&](size_t i) { return (std::conj(way[i]) * image[i]).real(); });
            if (!(along > 0.0))
                break;
            const double length = left / along;
            forBlocks(count, [&](size_t begin, size_t end) {
                for (size_t i = begin; i < end; ++i)
                {
                    (*found)[i] += length * way[i];
                    rest[i] -= length * image[i];
                }
            });
        }
        return true;
    }

private:
    static constexpr size_t kCoarsest = 60, kMostLevels = 20;
    static constexpr double kDamped = 0.6;  // of a step to where each point alone would be right

    struct Level
    {
        Equations equations;
        // The point of the next level that each one belongs to, and what it has for each 1 of that.
        std::vector<int> group;
        std::vector<Complex> share;
        std::vector<Complex> right, found, image;
    };

    // Makes groups of points that count the most for each other. False if that is of no more use.
    bool _coarsen()
    {
        const Equations& fine = _levels.back().equations;
        const size_t count = fine.count();
        std::vector<int> group(count, -1);
        std::vector<Complex> share(count, 1.0);
        int groups = 0;
        const auto strongest = [&](size_t i) {
            double most = 0.0;
            for (size_t k = fine.begins[i]; k < fine.begins[i + 1]; ++k)
                most = std::max(most, std::abs(fine.weights[k]));
            return most;
        };
        const auto shareOf = [&](size_t k) { return -fine.weights[k] / std::abs(fine.weights[k]); };
        // Around points whose neighbours are all free.
        for (size_t i = 0; i < count; ++i)
        {
            if (group[i] >= 0)
                continue;
            const double least = 0.25 * strongest(i);
            bool isFree = least > 0.0;
            for (size_t k = fine.begins[i]; k < fine.begins[i + 1] && isFree; ++k)
                isFree = std::abs(fine.weights[k]) < least || group[size_t(fine.others[k])] < 0;
            if (!isFree)
                continue;
            group[i] = groups++;
            for (size_t k = fine.begins[i]; k < fine.begins[i + 1]; ++k)
                if (const size_t other = size_t(fine.others[k]); std::abs(fine.weights[k]) >= least && other != i)
                {
                    group[other] = group[i];
                    // The weight there is the one here with the other sign of its angle.
                    share[other] = std::conj(shareOf(k));
                }
        }
        // The others go with the neighbour that counts the most for them.
        const std::vector<int> first = group;
        for (size_t i = 0; i < count; ++i)
        {
            if (group[i] >= 0)
                continue;
            double most = 0.0;
            for (size_t k = fine.begins[i]; k < fine.begins[i + 1]; ++k)
                if (const size_t other = size_t(fine.others[k]); first[other] >= 0 && std::abs(fine.weights[k]) > most)
                {
                    most = std::abs(fine.weights[k]);
                    group[i] = first[other];
                    share[i] = shareOf(k) * share[other];
                }
            if (group[i] < 0)
                group[i] = groups++;
        }
        if (size_t(groups) * 10 > count * 8 || _levels.size() >= kMostLevels)
            return false;

        struct Part
        {
            int from, to;
            Complex weight;
        };
        Equations coarse;
        coarse.own.assign(size_t(groups), 0.0);
        std::vector<Part> parts;
        for (size_t i = 0; i < count; ++i)
        {
            coarse.own[size_t(group[i])] += fine.own[i];
            for (size_t k = fine.begins[i]; k < fine.begins[i + 1]; ++k)
            {
                const size_t other = size_t(fine.others[k]);
                const Complex weight = std::conj(share[i]) * fine.weights[k] * share[other];
                if (group[i] == group[other])
                    coarse.own[size_t(group[i])] += weight.real();
                else
                    parts.push_back({group[i], group[other], weight});
            }
        }
        std::stable_sort(parts.begin(), parts.end(),
                         [](const Part& a, const Part& b) { return std::tie(a.from, a.to) < std::tie(b.from, b.to); });
        coarse.begins.assign(size_t(groups) + 1, 0);
        for (size_t k = 0; k < parts.size();)
        {
            Part sum = parts[k];
            for (++k; k < parts.size() && parts[k].from == sum.from && parts[k].to == sum.to; ++k)
                sum.weight += parts[k].weight;
            coarse.others.push_back(sum.to);
            coarse.weights.push_back(sum.weight);
            ++coarse.begins[size_t(sum.from) + 1];
        }
        std::partial_sum(coarse.begins.begin(), coarse.begins.end(), coarse.begins.begin());
        _levels.back().group = std::move(group);
        _levels.back().share = std::move(share);
        _levels.push_back({std::move(coarse), {}, {}, {}, {}, {}});
        return true;
    }

    // About what solves them, for how far off they are.
    void _ease(const std::vector<Complex>& rest, std::vector<Complex>* eased)
    {
        _levels[0].right = rest;
        _cycle(0);
        *eased = _levels[0].found;
    }

    void _cycle(size_t at)
    {
        Level& level = _levels[at];
        const Equations& own = level.equations;
        const size_t count = own.count();
        const auto smooth = [&] {
            own.apply(level.found, &level.image);
            forBlocks(count, [&](size_t begin, size_t end) {
                for (size_t i = begin; i < end; ++i)
                    level.found[i] += kDamped * own.eased(i, level.right[i] - level.image[i]);
            });
        };
        forBlocks(count, [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                level.found[i] = kDamped * own.eased(i, level.right[i]);
        });
        if (at + 1 == _levels.size())
        {
            for (int i = 0; i < 12; ++i)
                smooth();
            return;
        }
        smooth();
        // Coarse equations are cheap, and twice is far better than once.
        for (int i = 0; i < (at > 0 ? 2 : 1); ++i)
        {
            own.apply(level.found, &level.image);
            Level& next = _levels[at + 1];
            std::fill(next.right.begin(), next.right.end(), Complex(0.0));
            for (size_t k = 0; k < count; ++k)
                next.right[size_t(level.group[k])] += std::conj(level.share[k]) * (level.right[k] - level.image[k]);
            _cycle(at + 1);
            forBlocks(count, [&](size_t begin, size_t end) {
                for (size_t k = begin; k < end; ++k)
                    level.found[k] += level.share[k] * next.found[size_t(level.group[k])];
            });
            smooth();
            if (i == 0)
                smooth();
        }
    }

    std::vector<Level> _levels;
};

// A piece of a surface without sharp edges, whose parts hang together.
class Piece
{
public:
    // `triangles` has three points for each. Of a cage, whose numbers are refined later.
    Piece(std::vector<GfVec3d> points, std::vector<GfVec3i> triangles, bool isCage)
        : _points(std::move(points)), _triangles(std::move(triangles)), _isCage(isCage), _sources(_triangles.size())
    {
        std::iota(_sources.begin(), _sources.end(), size_t(0));
        _given = _triangles;
        for (const GfVec3d& p : _points)
            _bounds.UnionWith(p);
    }

    const GfRange3d& bounds() const { return _bounds; }
    // Whether it is bent, and about as much in all directions. Then it has the lines of the planes.
    bool isRound() const { return _isRound; }
    // For the corners of each triangle.
    const std::vector<double>& numbers() const { return _numbers; }
    // If this is not 0, numbers that are so far apart are one: a power of two.
    double period() const { return _period; }
    // Whether the numbers are those of the planes of the axis that was given.
    bool isPlain() const { return _isPlain; }

    void usePlanes(const GfVec3d& axis)
    {
        _isPlain = false;
        _period = 0.0;
        _numbers.clear();
        for (const GfVec3i& triangle : _given)
            for (int k = 0; k < 3; ++k)
                _numbers.push_back(GfDot(_points[size_t(triangle[k])], axis));
    }

    // False when it was stopped.
    bool run(const GfVec3d& axis, bool isAcross, const std::function<bool()>& cancelled)
    {
        usePlanes(axis);
        _isPlain = true;
        const size_t count = _points.size();
        if (count > kMostPoints || !_measure() || !_findCurvature() || _isRound)
            return true;
        _findNeighbours();
        if (!_evenOut(cancelled))
            return false;
        _across.resize(count);
        _axis.resize(count);
        double sure = 0.0;
        std::vector<double> ofAxis(count);
        for (size_t i = 0; i < count; ++i)
        {
            _across[i] = std::polar(1.0, 0.5 * std::arg(_twice[i]) + (isAcross ? 0.0 : 0.5 * kPi));
            _axis[i] = Complex(GfDot(axis, _x[i]), GfDot(axis, _y[i]));
            sure += _mass[i] * std::abs(_twice[i]);
            ofAxis[i] = GfDot(_points[i], axis);
        }
        if (sure < kFlat * _area)
            return true;

        // A line has no direction, but numbers grow to one side of it. Which side that is can go on from each place to the
        // next, or it goes by the axis. The first has no seams but where the surface has a hole that the lines go around:
        // there numbers that only grow do not fit together. They do if some that are a period apart are one.
        Solver solver(_equations({}, 1.0, 0));
        double best = -1.0;
        const auto offer = [&](const std::vector<double>& ofPoints, const std::vector<double>& jumps, double period) {
            std::vector<double> found;
            for (size_t f = 0; f < _triangles.size(); ++f)
                for (int k = 0; k < 3; ++k)
                    found.push_back(ofPoints[size_t(_triangles[f][k])] + (jumps.empty() ? 0.0 : jumps[3 * f + size_t(k)]));
            const double good = _fitOf(found);
            if (!(good > best + (best < 0.0 ? 0.0 : kBetter)))
                return good;
            best = good;
            _isPlain = false;
            // Numbers say nothing about where they begin. In the mean they are those of the axis, which hardly depends on
            // the triangles that a surface is made of.
            double off = 0.0;
            for (size_t i = 0; i < count; ++i)
                off += _mass[i] * (ofAxis[i] - ofPoints[i]) / _area;
            _period = period > 0.0 ? std::exp2(std::round(std::log2(period))) : 0.0;
            const double size = period > 0.0 ? _period / period : 1.0;
            for (size_t t = 0; t < _given.size(); ++t)
                for (int k = 0; k < 3; ++k)
                    _numbers[3 * t + size_t(k)] = (ofPoints[size_t(_given[t][k])] + off) * size;
            for (size_t f = 0; f < _triangles.size(); ++f)
                for (size_t k = 0; k < 3; ++k)
                    _numbers[3 * _sources[f] + k] = (found[3 * f + k] + off) * size;
            return good;
        };
        for (const bool isSpread : {true, false})
        {
            std::vector<Complex> flow = isSpread ? _spread() : _axis;
            if (!_agree(isSpread ? 0.0 : kPull, cancelled, &flow))
                return false;
            const std::vector<double> flux = _fluxOf(flow);
            std::vector<double> found = ofAxis;
            if (!_solve(flux, &solver, cancelled, &found))
                return false;
            const double good = offer(found, {}, 0.0);
            if (isSpread && good < kSeamless && !_goAround(flux, found, &solver, cancelled, offer))
                return false;
            if (best > 1.0 - kBetter)
                break;
        }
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
        _size = _bounds.GetSize().GetLength();
        if (!(_size > 0.0) || !std::isfinite(_size))
            return false;
        _mass.assign(_points.size(), 0.0);
        std::vector<GfVec3d> normals(_points.size(), GfVec3d(0.0));
        std::vector<GfVec3i> kept;
        std::vector<size_t> sources;
        for (const size_t source : _sources)
        {
            const GfVec3i& t = _triangles[source];
            const GfVec3d &a = _points[size_t(t[0])], &b = _points[size_t(t[1])], &c = _points[size_t(t[2])];
            const GfVec3d n = GfCross(b - a, c - a);
            const double area = 0.5 * n.GetLength();
            if (!(area > 1e-14 * _size * _size))
                continue;
            kept.push_back(t);
            sources.push_back(source);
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
        _sources = std::move(sources);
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
        double most = 0.0, uneven = 0.0, all = 0.0;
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
            uneven += _mass[i] * half;
            all += _mass[i] * std::max(half, std::abs(mean));
        }
        _isRound = most > kFlat && uneven < kRound * all;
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

    // For something that is near to what is wanted where `own` is large, and even where it is not: what is around a point
    // counts by `reach`. `turns` is how often a direction's angle is taken, or 0 for a plain number.
    Equations _equations(const std::vector<double>& own, double reach, int turns) const
    {
        Equations all;
        all.own.resize(_points.size());
        for (size_t i = 0; i < _points.size(); ++i)
            all.own[i] = (own.empty() ? 0.0 : own[i]) + reach * _sums[i];
        all.begins = _begins;
        for (const Neighbour& other : _neighbours)
        {
            all.others.push_back(other.point);
            const Complex turn = turns == 2 ? other.turn * other.turn : turns == 1 ? other.turn : Complex(1.0);
            all.weights.push_back(-reach * other.weight * turn);
        }
        return all;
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
        return Solver(_equations(own, kCalm * _size * kCalm * _size, 2)).solve(right, 1e-8, cancelled, &_twice);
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
        Solver solver(_equations(own, kFlow * _size * kFlow * _size, 1));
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
            if (!solver.solve(right, 1e-6, cancelled, flow))
                return false;
            double changed = 0.0;
            for (size_t i = 0; i < _points.size(); ++i)
                changed += _mass[i] * std::norm((*flow)[i] - before[i]);
            if (changed < 1e-5 * _area)
                break;
        }
        return true;
    }

    // How much numbers should change along each side of each triangle, from its corner k + 1 to k + 2, times how much that
    // counts.
    std::vector<double> _fluxOf(const std::vector<Complex>& flow) const
    {
        std::vector<GfVec3d> ways(_points.size());
        for (size_t i = 0; i < _points.size(); ++i)
        {
            // Around a place where directions meet there is none, and the numbers are as flat as that.
            const Complex way = flow[i] / std::max(std::abs(flow[i]), 0.15);
            ways[i] = _x[i] * way.real() + _y[i] * way.imag();
        }
        std::vector<double> flux(3 * _triangles.size());
        for (size_t f = 0; f < _triangles.size(); ++f)
        {
            const GfVec3i& t = _triangles[f];
            GfVec3d way(0.0);
            for (int k = 0; k < 3; ++k)
                way += turned(ways[size_t(t[k])], _n[size_t(t[k])], _normals[f]) / 3.0;
            for (int k = 0; k < 3; ++k)
                flux[3 * f + size_t(k)] = _weightOf(f, k) * GfDot(way, _points[size_t(t[(k + 2) % 3])] - _points[size_t(t[(k + 1) % 3])]);
        }
        return flux;
    }

    // How much the side across from corner k of a triangle counts.
    double _weightOf(size_t f, int k) const
    {
        const GfVec3i& t = _triangles[f];
        const GfVec3d& p = _points[size_t(t[k])];
        return 0.5 * cotangent(_points[size_t(t[(k + 1) % 3])] - p, _points[size_t(t[(k + 2) % 3])] - p);
    }

    // Numbers that change by that, as well as they can.
    bool _solve(const std::vector<double>& flux, Solver* solver, const std::function<bool()>& cancelled,
                std::vector<double>* numbers) const
    {
        std::vector<Complex> right(_points.size()), found(numbers->begin(), numbers->end());
        for (size_t f = 0; f < _triangles.size(); ++f)
            for (int k = 0; k < 3; ++k)
            {
                right[size_t(_triangles[f][(k + 2) % 3])] += flux[3 * f + size_t(k)];
                right[size_t(_triangles[f][(k + 1) % 3])] -= flux[3 * f + size_t(k)];
            }
        if (!solver->solve(right, 1e-10, cancelled, &found))
            return false;
        for (size_t i = 0; i < found.size(); ++i)
            (*numbers)[i] = found[i].real();
        return true;
    }

    // Changes along the sides of the triangles, as those of a flux, that are 0 around each triangle and 1 around some hole of the
    // surface: one for each way around that no other has. Empty if there are none, or too many, or if it is no proper surface.
    // By a tree of points and one of triangles that crosses none of its sides: what is in neither closes a way.
    std::vector<std::vector<double>> _findWays() const
    {
        struct Edge
        {
            int low, high;
            int sides[2] = {-1, -1};  // 3 times the triangle, and the corner across from it
        };
        std::vector<std::array<int, 3>> sides;
        for (size_t f = 0; f < _triangles.size(); ++f)
            for (int k = 0; k < 3; ++k)
            {
                const int a = _triangles[f][(k + 1) % 3], b = _triangles[f][(k + 2) % 3];
                sides.push_back({std::min(a, b), std::max(a, b), int(3 * f) + k});
            }
        std::sort(sides.begin(), sides.end());
        std::vector<Edge> edges;
        std::vector<int> edgeOf(sides.size());
        for (const std::array<int, 3>& side : sides)
        {
            if (edges.empty() || edges.back().low != side[0] || edges.back().high != side[1])
                edges.push_back({side[0], side[1]});
            Edge& edge = edges.back();
            edgeOf[size_t(side[2])] = int(edges.size()) - 1;
            if (edge.sides[1] >= 0)
                return {};
            edge.sides[edge.sides[0] >= 0] = side[2];
        }
        // From the first to the second point of it, or the other way.
        const auto isUp = [&](int side) { return _triangles[size_t(side / 3)][(side % 3 + 1) % 3] == edges[size_t(edgeOf[size_t(side)])].low; };
        for (const Edge& edge : edges)
            if (edge.sides[1] >= 0 && isUp(edge.sides[0]) == isUp(edge.sides[1]))
                return {};

        std::vector<std::vector<int>> around(_points.size());
        for (size_t e = 0; e < edges.size(); ++e)
        {
            around[size_t(edges[e].low)].push_back(int(e));
            around[size_t(edges[e].high)].push_back(int(e));
        }
        std::vector<char> isInTree(edges.size(), 0), isReached(_points.size(), 0);
        std::vector<int> next{_triangles[0][0]};
        isReached[size_t(next[0])] = 1;
        for (size_t k = 0; k < next.size(); ++k)
            for (const int e : around[size_t(next[k])])
                if (const int other = edges[size_t(e)].low + edges[size_t(e)].high - next[k]; !isReached[size_t(other)])
                {
                    isReached[size_t(other)] = isInTree[size_t(e)] = 1;
                    next.push_back(other);
                }

        // All that is outside is one more triangle, the last. Each has the side by which the way to the first leaves it.
        const int outside = int(_triangles.size());
        std::vector<int> leaves(_triangles.size() + 1, -1);
        std::vector<char> isSeen(_triangles.size() + 1, 0);
        std::vector<int> borders;
        for (size_t e = 0; e < edges.size(); ++e)
            if (edges[e].sides[1] < 0)
                borders.push_back(edges[e].sides[0]);
        const auto beyond = [&](int side) {
            const Edge& edge = edges[size_t(edgeOf[size_t(side)])];
            return edge.sides[0] == side ? edge.sides[1] : edge.sides[0];
        };
        next = {borders.empty() ? 0 : outside};
        isSeen[size_t(next[0])] = 1;
        const auto reach = [&](int side) {
            const size_t e = size_t(edgeOf[size_t(side)]);
            if (isInTree[e] || isSeen[size_t(side / 3)])
                return;
            isSeen[size_t(side / 3)] = isInTree[e] = 1;
            leaves[size_t(side / 3)] = side;
            next.push_back(side / 3);
        };
        for (size_t k = 0; k < next.size(); ++k)
        {
            if (next[k] == outside)
                for (const int side : borders)
                    reach(side);
            else
                for (int side = 3 * next[k]; side < 3 * next[k] + 3; ++side)
                    if (const int other = beyond(side); other >= 0)
                        reach(other);
        }

        std::vector<std::vector<double>> ways;
        for (size_t e = 0; e < edges.size(); ++e)
        {
            if (isInTree[e])
                continue;
            if (ways.size() == kMostWays)
                return {};
            std::vector<double> way(3 * _triangles.size(), 0.0);
            // Over a side from its triangle to the one beyond.
            const auto cross = [&](int side, double by) {
                way[size_t(side)] += by;
                if (const int other = beyond(side); other >= 0)
                    way[size_t(other)] -= by;
            };
            const auto follow = [&](int triangle, double by) {
                while (triangle != outside && leaves[size_t(triangle)] >= 0)
                {
                    const int side = leaves[size_t(triangle)];
                    cross(side, by);
                    const int other = beyond(side);
                    triangle = other >= 0 ? other / 3 : outside;
                }
            };
            cross(edges[e].sides[0], 1.0);
            follow(edges[e].sides[1] >= 0 ? edges[e].sides[1] / 3 : outside, 1.0);
            follow(edges[e].sides[0] / 3, -1.0);
            ways.push_back(std::move(way));
        }
        return ways;
    }

    // Offers numbers that do not fit together on a way around a hole, but are off by one period there.
    template <class Offer>
    bool _goAround(const std::vector<double>& flux, const std::vector<double>& numbers, Solver* solver,
                   const std::function<bool()>& cancelled, const Offer& offer) const
    {
        // Each way as even as it can be, which makes it have nothing in common with plain numbers.
        const std::vector<std::vector<double>> ways = _findWays();
        const size_t count = ways.size();
        std::vector<std::vector<double>> evened(count), even(count);
        for (size_t w = 0; w < count; ++w)
        {
            std::vector<double> off(flux.size());
            for (size_t f = 0; f < _triangles.size(); ++f)
                for (size_t k = 0; k < 3; ++k)
                    off[3 * f + k] = -ways[w][3 * f + k] * _weightOf(f, int(k));
            evened[w].assign(_points.size(), 0.0);
            if (!_solve(off, solver, cancelled, &evened[w]))
                return false;
            even[w] = ways[w];
            for (size_t f = 0; f < _triangles.size(); ++f)
                for (int k = 0; k < 3; ++k)
                    even[w][3 * f + size_t(k)] += evened[w][size_t(_triangles[f][(k + 2) % 3])] - evened[w][size_t(_triangles[f][(k + 1) % 3])];
        }
        // How much of each is in the flux.
        std::vector<std::vector<double>> rows(count, std::vector<double>(count + 1, 0.0));
        for (size_t f = 0; f < _triangles.size(); ++f)
            for (size_t k = 0; k < 3; ++k)
                for (size_t a = 0; a < count; ++a)
                {
                    const double own = even[a][3 * f + k];
                    for (size_t b = 0; b < count; ++b)
                        rows[a][b] += _weightOf(f, int(k)) * own * even[b][3 * f + k];
                    rows[a][count] += own * flux[3 * f + k];
                }
        for (size_t a = 0; a < count; ++a)
        {
            size_t pivot = a;
            for (size_t b = a; b < count; ++b)
                if (std::abs(rows[b][a]) > std::abs(rows[pivot][a]))
                    pivot = b;
            std::swap(rows[a], rows[pivot]);
            if (!(std::abs(rows[a][a]) > 1e-12))
                return true;
            for (size_t b = 0; b < count; ++b)
                if (const double times = rows[b][a] / rows[a][a]; b != a)
                    for (size_t c = a; c <= count; ++c)
                        rows[b][c] -= times * rows[a][c];
        }
        double period = 0.0;
        for (size_t a = 0; a < count; ++a)
        {
            rows[a][count] /= rows[a][a];
            period = std::max(period, std::abs(rows[a][count]));
        }
        // Around a hole that is smaller than that nothing is to be seen.
        if (!(period > 0.1 * _size))
            return true;
        std::vector<double> sum = numbers, along(flux.size(), 0.0);
        for (size_t a = 0; a < count; ++a)
        {
            const double times = std::round(rows[a][count] / period) * period;
            for (size_t i = 0; i < sum.size(); ++i)
                sum[i] += times * evened[a][i];
            for (size_t i = 0; i < along.size(); ++i)
                along[i] += times * ways[a][i];
        }
        // From the first corner of each triangle to the others.
        std::vector<double> jumps(flux.size(), 0.0);
        for (size_t f = 0; f < _triangles.size(); ++f)
        {
            jumps[3 * f + 1] = along[3 * f + 2];
            jumps[3 * f + 2] = -along[3 * f + 1];
            for (size_t k = 0; _isCage && k < 3; ++k)
                if (std::abs(sum[size_t(_triangles[f][int(k + 2) % 3])] - sum[size_t(_triangles[f][int(k + 1) % 3])] + along[3 * f + k]) >
                    kMostOfPeriod * period)
                    return true;
        }
        offer(sum, jumps, period);
        return true;
    }

    // From 0 to 1: how well the lines go along the curvature, where that is sure, and how even they are. `numbers` has
    // three for each triangle.
    double _fitOf(const std::vector<double>& numbers) const
    {
        double good = 0.0, all = 0.0;
        for (size_t f = 0; f < _triangles.size(); ++f)
        {
            const GfVec3i& t = _triangles[f];
            GfVec3d slope(0.0);
            for (int k = 0; k < 3; ++k)
                slope += GfCross(_normals[f], _points[size_t(t[(k + 2) % 3])] - _points[size_t(t[(k + 1) % 3])]) *
                         (numbers[3 * f + size_t(k)] / (2.0 * _areas[f]));
            // Half as far apart or twice is as good, as lines come in between. Where they turn back the numbers stand still.
            const double length = slope.GetLength(), even = std::min({1.0, kUneven * length, kUneven / std::max(length, 1e-12)});
            for (int k = 0; k < 3; ++k)
            {
                const size_t i = size_t(t[k]);
                const GfVec3d way = turned(_x[i] * _across[i].real() + _y[i] * _across[i].imag(), _n[i], _normals[f]);
                const double weight = _areas[f] * std::abs(_twice[i]);
                good += weight * even * std::abs(GfDot(way, slope)) / std::max(length, 1e-12);
                all += weight;
            }
        }
        return all > 0.0 ? good / all : 0.0;
    }

    std::vector<GfVec3d> _points;
    std::vector<GfVec3i> _triangles;
    bool _isCage = false, _isRound = false, _isPlain = false;
    std::vector<size_t> _sources;   // of the triangles that are left: which they are of those that were given
    std::vector<GfVec3i> _given;
    std::vector<double> _numbers;
    double _period = 0.0;
    GfRange3d _bounds;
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

CurvatureNumbers numbersAlongCurvature(const std::vector<GfVec3d>& corners, const GfVec3d& axis, bool isAcross,
                                       bool hasSharpEdges, const std::function<bool()>& cancelled)
{
    const size_t count = corners.size() / 3;
    CurvatureNumbers result;
    std::vector<double>& numbers = result.ofCorners;
    numbers.resize(3 * count);
    for (size_t i = 0; i < numbers.size(); ++i)
        numbers[i] = GfDot(corners[i], axis);
    result.isPlain.assign(count, 1);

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
        return result;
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
    std::vector<std::vector<size_t>> parts;
    std::vector<int> partOf(3 * count, -1), indexOf(3 * count, -1);
    for (size_t t = 0; t < count; ++t)
    {
        int& own = partOf[size_t(firstOf(part, int(3 * t)))];
        if (own < 0)
        {
            own = int(parts.size());
            parts.emplace_back();
        }
        parts[size_t(own)].push_back(t);
    }
    std::vector<std::unique_ptr<Piece>> pieces(parts.size());
    std::atomic<bool> isStopped{false};
    WorkParallelForN(parts.size(), [&](size_t begin, size_t end) {
        for (size_t k = begin; k < end && !isStopped; ++k)
        {
            std::vector<GfVec3d> points;
            std::vector<GfVec3i> triangles;
            for (const size_t t : parts[k])
            {
                GfVec3i triangle;
                for (int i = 0; i < 3; ++i)
                {
                    // No other part has the same.
                    const size_t first = size_t(point[3 * t + size_t(i)]);
                    if (indexOf[first] < 0)
                    {
                        indexOf[first] = int(points.size());
                        points.push_back(corners[first]);
                    }
                    triangle[i] = indexOf[first];
                }
                triangles.push_back(triangle);
            }
            pieces[k] = std::make_unique<Piece>(std::move(points), std::move(triangles), !hasSharpEdges);
            if (!pieces[k]->run(axis, isAcross, cancelled))
                isStopped = true;
        }
    });
    if (isStopped)
        return {};
    for (size_t k = 0; k < parts.size(); ++k)
        for (size_t n = 0; n < parts[k].size(); ++n)
        {
            std::copy_n(pieces[k]->numbers().begin() + std::ptrdiff_t(3 * n), 3, numbers.begin() + std::ptrdiff_t(3 * parts[k][n]));
            result.isPlain[parts[k][n]] = pieces[k]->isPlain();
            if (pieces[k]->period() > 0.0)
            {
                result.periods.resize(count, 0.0);
                result.periods[parts[k][n]] = pieces[k]->period();
            }
        }

    // A small round part, such as the ball of an eye, has planes along the lines of what is around it.
    size_t looked = 0;
    for (size_t k = 0; k < parts.size(); ++k)
    {
        if (!pieces[k]->isRound())
            continue;
        const GfRange3d& own = pieces[k]->bounds();
        const GfVec3d middle = own.GetMidpoint();
        const double size = own.GetSize().GetLength();
        struct Place
        {
            double away;
            GfVec3d slope;
        };
        std::vector<Place> places;
        double nearest = size;
        for (size_t host = 0; host < parts.size(); ++host)
        {
            const GfRange3d& other = pieces[host]->bounds();
            if (pieces[host]->isRound() || other.GetSize().GetLength() < kHost * size || other.GetDistanceSquared(middle) > size * size)
                continue;
            looked += parts[host].size();
            if (looked > kMostLooked)
                break;
            for (const size_t t : parts[host])
            {
                const GfVec3d* const p = &corners[3 * t];
                const double away = ((p[0] + p[1] + p[2]) / 3.0 - middle).GetLength();
                if (away > size)
                    continue;
                const GfVec3d normal = GfCross(p[1] - p[0], p[2] - p[0]);
                GfVec3d slope(0.0);
                for (size_t i = 0; i < 3; ++i)
                    slope += GfCross(normal, p[(i + 2) % 3] - p[(i + 1) % 3]) * numbers[3 * t + i];
                if (const double length = normal.GetLength(); length > 0.0)
                    places.push_back({away, slope / length});  // as much as its size
                nearest = std::min(nearest, away);
            }
        }
        GfVec3d sum(0.0), all(0.0);
        for (const Place& one : places)
            if (one.away <= nearest + 0.25 * size)
            {
                // Numbers may as well grow the other way.
                sum += GfDot(one.slope, sum) < 0.0 ? -one.slope : one.slope;
                all += GfVec3d(one.slope.GetLength());
            }
        if (sum.GetLength() > 0.3 * all[0])
        {
            pieces[k]->usePlanes(sum.GetNormalized());
            for (size_t n = 0; n < parts[k].size(); ++n)
            {
                std::copy_n(pieces[k]->numbers().begin() + std::ptrdiff_t(3 * n), 3, numbers.begin() + std::ptrdiff_t(3 * parts[k][n]));
                result.isPlain[parts[k][n]] = 0;
            }
        }
    }
    return result;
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
CurvatureNumbers numbersAround(const std::vector<GfVec3f>& corners, const GfMatrix3d& stretch, int around,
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
    CurvatureNumbers result;
    std::vector<double>& numbers = result.ofCorners;
    numbers.resize(corners.size());
    for (size_t t = 0; t + 2 < corners.size(); t += 3)
    {
        const bool isEnd = around < 0 || (corners[t][around] == corners[t + 1][around] &&
                                          corners[t][around] == corners[t + 2][around]);
        for (size_t k = t; k < t + 3; ++k)
            numbers[k] = GfDot(GfVec3d(corners[k]) * stretch, isEnd ? axis : isAcross ? along : ring);
        result.isPlain.push_back(isEnd);
    }
    return result;
}

// Numbers of a cage for a mesh that is refined from it.
//
// Numbers with a period are not refined as they are, as those at its end would be mixed with those at its beginning. So
// there are two, one from 0 to the period and one from half of that below 0 to half of it above, and how far each is
// from 0 on the shorter way, which has no jump and says which of the two has none here either.
CurvatureNumbers carriedFrom(const CurvatureNumbers& ofCage, const MeshInput& cage, const Mesh& mesh)
{
    std::vector<GfVec3f> values(cage.points.size(), GfVec3f(0.0f));
    std::vector<double> periods;  // by the face
    std::vector<char> isPlain;
    for (size_t t = 0; t < cage.triangles.size(); ++t)
    {
        const double period = ofCage.periods.empty() ? 0.0 : ofCage.periods[t];
        const size_t face = size_t(cage.triangleFaces[t]);
        periods.resize(std::max(periods.size(), face + 1), 0.0);
        periods[face] = period;
        isPlain.resize(periods.size(), 1);
        isPlain[face] = ofCage.isPlain[t];
        for (int k = 0; k < 3; ++k)
        {
            double number = ofCage.ofCorners[3 * t + size_t(k)];
            GfVec3f& value = values[size_t(cage.triangles.AsConst()[t][k])];
            if (period > 0.0)
            {
                number -= std::floor(number / period) * period;
                const double other = number < 0.5 * period ? number : number - period;
                value = GfVec3f(float(number), float(other), float(std::abs(other)));
            }
            else
                value = GfVec3f(float(number));
        }
    }
    const std::vector<GfVec3f> carried = mesh.carried(values);
    CurvatureNumbers result;
    result.ofCorners.resize(3 * mesh.triangles().size(), 0.0);
    if (!ofCage.periods.empty())
        result.periods.resize(mesh.triangles().size(), 0.0);
    for (const int face : mesh.triangleFaces())
        result.isPlain.push_back(size_t(face) < isPlain.size() ? isPlain[size_t(face)] : 1);
    for (size_t i = 0; i < std::min(carried.size(), result.ofCorners.size()); ++i)
    {
        const size_t face = size_t(mesh.triangleFaces()[i / 3]);
        const double period = face < periods.size() ? periods[face] : 0.0;
        double number = double(carried[i][0]);
        if (period > 0.0)
        {
            result.periods[i / 3] = period;
            if (double(carried[i][2]) < 0.25 * period)
                number = double(carried[i][1]);
            // On the same side as the first corner.
            if (i % 3 > 0)
                number -= std::round((number - result.ofCorners[i - i % 3]) / period) * period;
        }
        result.ofCorners[i] = number;
    }
    return result;
}

double sizeOf(const GfMatrix3d& toOwn)
{
    const double size = std::cbrt(std::abs(toOwn.GetDeterminant()));
    return size > 0.0 && std::isfinite(size) ? size : 1.0;
}

}  // namespace

CurvatureCache::Key CurvatureCache::_keyOf(uint64_t of, const Request& request)
{
    const GfMatrix3d stretch = request.toOwn * (1.0 / sizeOf(request.toOwn));
    std::array<int, 12> look;
    for (int i = 0; i < 9; ++i)
        look[size_t(i)] = int(std::lround(std::clamp(stretch[i / 3][i % 3], -1e5, 1e5) * 1e4));
    for (int i = 0; i < 3; ++i)
        look[size_t(9 + i)] = int(std::lround(request.axis[i] * 1e6));
    return Key(of, look, request.isAcross);
}

bool CurvatureCache::prepare(const std::vector<Request>& requests, const std::function<bool()>& cancelled)
{
    // What is not there yet, and the shapes that it needs.
    struct Missing
    {
        const Request* request;
        const MeshInput* cage;
        std::vector<GfVec3f> places;
        Key key, shape;
    };
    std::vector<Missing> missing;
    for (const Request& request : requests)
    {
        const Key key = _keyOf(request.mesh->version(), request);
        const auto [found, isNew] = _ofMeshes.emplace(key, Entry());
        found->second.unused = 0;
        if (found->second.numbers && found->second.shape)
            _ofShapes.at(*found->second.shape).unused = 0;
        if (isNew || !found->second.numbers)
            if (std::none_of(missing.begin(), missing.end(), [&](const Missing& one) { return one.key == key; }))
                missing.push_back({&request, nullptr, {}, key, key});
    }
    WorkParallelForN(missing.size(), [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i)
        {
            Missing& one = missing[i];
            const Mesh& mesh = *one.request->mesh;
            one.cage = mesh.surface() ? mesh.surface()->cage() : nullptr;
            const bool hasRest = one.cage && one.cage->rest.size() == one.cage->points.size() && !mesh.restCorners().empty();
            one.places = one.cage ? cornersOf(*one.cage, hasRest) : cornersOf(mesh);
            one.shape = _keyOf(hashOf(one.places) + (one.cage ? 1 : 0), *one.request);
        }
    });
    std::vector<const Missing*> shapes;
    for (const Missing& one : missing)
    {
        if (one.request->mesh->surface() && !one.cage)
            continue;
        Entry& shape = _ofShapes[one.shape];
        shape.unused = 0;
        if (!shape.numbers && std::none_of(shapes.begin(), shapes.end(), [&](const Missing* other) { return other->shape == one.shape; }))
            shapes.push_back(&one);
    }
    std::vector<std::shared_ptr<const CurvatureNumbers>> made(shapes.size());
    WorkParallelForN(
        shapes.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
            {
                const Missing& one = *shapes[i];
                const GfMatrix3d stretch = one.request->toOwn * (1.0 / sizeOf(one.request->toOwn));
                std::vector<GfVec3d> corners;
                for (const GfVec3f& place : one.places)
                    corners.push_back(GfVec3d(place) * stretch);
                // An edge of a cage is round on the surface.
                CurvatureNumbers found = numbersAlongCurvature(corners, one.request->axis, one.request->isAcross, !one.cage, cancelled);
                if (found.ofCorners.size() == corners.size())
                    made[i] = std::make_shared<const CurvatureNumbers>(std::move(found));
            }
        },
        1);
    for (size_t i = 0; i < shapes.size(); ++i)
        _ofShapes[shapes[i]->shape].numbers = made[i];
    for (const Missing& one : missing)
    {
        Entry& own = _ofMeshes[one.key];
        const Surface* const surface = one.request->mesh->surface();
        if (surface && !one.cage)
        {
            const GfMatrix3d stretch = one.request->toOwn * (1.0 / sizeOf(one.request->toOwn));
            own.numbers = std::make_shared<const CurvatureNumbers>(
                numbersAround(one.places, stretch, surface->turnsAround(), one.request->axis, one.request->isAcross));
            continue;
        }
        const std::shared_ptr<const CurvatureNumbers>& shape = _ofShapes[one.shape].numbers;
        if (!shape || (one.cage && cancelled && cancelled()))
            return false;
        own.shape = one.shape;
        own.numbers = one.cage ? std::make_shared<const CurvatureNumbers>(carriedFrom(*shape, *one.cage, *one.request->mesh)) : shape;
    }
    return true;
}

std::shared_ptr<const CurvatureNumbers> CurvatureCache::find(const Request& request, double* scale) const
{
    const auto found = _ofMeshes.find(_keyOf(request.mesh->version(), request));
    if (found == _ofMeshes.end() || !found->second.numbers)
        return nullptr;
    *scale = sizeOf(request.toOwn);
    // A period has to stay a power of two.
    if (!found->second.numbers->periods.empty())
        *scale = std::exp2(std::round(std::log2(*scale)));
    return found->second.numbers;
}

void CurvatureCache::endPicture()
{
    for (std::map<Key, Entry>* const all : {&_ofMeshes, &_ofShapes})
        for (auto one = all->begin(); one != all->end();)
            one = ++one->second.unused > kKept ? all->erase(one) : std::next(one);
}

}  // namespace usdcc_npr
