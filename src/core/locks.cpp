#include "core/locks.h"

#include "core/noise.h"

#include <pxr/base/gf/vec3f.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace pxr;

namespace usdcc_npr {

namespace {

// How many places of two strands are compared, and how many strands are asked where locks are looked for.
constexpr int kCompared = 6;
constexpr size_t kNumbers = size_t(kCompared) * 3, kMostAsked = 20000;
constexpr size_t kMostLocks = 400;
constexpr int kRounds = 12;
constexpr size_t kLeastStrands = 4;
// How wide a tube is against how far its strands are spread: in a disc that is filled evenly that is half its radius.
// A bit less than that, as locks have no sharp border.
constexpr double kWide = 1.8;
// At the scalp, where all locks start, they are narrow.
constexpr double kAtRoot = 0.3;

}  // namespace

std::shared_ptr<const HairLocks> findHairLocks(const Strands& atRest, double size)
{
    auto locks = std::make_shared<HairLocks>();
    const size_t count = atRest.count();
    if (count == 0)
        return locks;
    std::vector<float> places(count * kNumbers), weights(count);
    std::vector<double> lengths(count);
    WorkParallelForN(count, [&](size_t begin, size_t end) {
        for (size_t s = begin; s < end; ++s)
        {
            GfVec3d points[kCompared];
            lengths[s] = spreadStrand(atRest, s, GfMatrix4d(1.0), kCompared, points);
            bool isFine = std::isfinite(lengths[s]);
            for (int k = 0; k < kCompared; ++k)
                for (int c = 0; c < 3; ++c)
                    isFine = isFine && std::isfinite(points[k][c]);
            for (int k = 0; k < kCompared && isFine; ++k)
                for (int c = 0; c < 3; ++c)
                    places[s * kNumbers + size_t(k * 3 + c)] = float(points[k][c]);
            if (!isFine)
                lengths[s] = 0.0;
        }
    });
    double mean = 0.0;
    for (const double length : lengths)
        mean += length / double(count);
    if (!(mean > 0.0))
        return locks;
    // Half of the way between what is the same for all and what goes by the own length: a fringe has locks of its own, and
    // the long hair does not get too few.
    for (size_t s = 0; s < count; ++s)
        weights[s] = lengths[s] > 0.0 ? float(1.0 / (std::max(lengths[s], 0.01 * mean) * mean * kCompared)) : 0.0f;
    const auto away = [&](size_t s, const float* middle) {
        float sum = 0.0f;
        for (size_t i = 0; i < kNumbers; ++i)
        {
            const float by = places[s * kNumbers + i] - middle[i];
            sum += by * by;
        }
        return sum * weights[s];
    };

    const size_t every = (count + kMostAsked - 1) / kMostAsked, asked = (count + every - 1) / every;
    std::vector<float> middles(places.begin(), places.begin() + std::ptrdiff_t(kNumbers));
    std::vector<float> nearest(asked, std::numeric_limits<float>::infinity());
    for (size_t made = 1; made < kMostLocks; ++made)
    {
        const float* const last = &middles[(made - 1) * kNumbers];
        WorkParallelForN(asked, [&](size_t begin, size_t end) {
            for (size_t a = begin; a < end; ++a)
                nearest[a] = std::min(nearest[a], away(a * every, last));
        });
        double sum = 0.0;
        for (const float one : nearest)
            sum += double(one);
        // By chance, and sooner where much hair is far from its lock. With the farthest strand of all, those that stray
        // would each be a lock, and the rest would be in a few that are too wide to hang still.
        if (std::sqrt(sum / double(asked)) <= size)
            break;
        double at = unitOf(uint32_t(made), 0u, 0x10c5u) * sum;
        size_t pick = 0;
        while (pick + 1 < asked && (at -= double(nearest[pick])) > 0.0)
            ++pick;
        const float* const place = &places[pick * every * kNumbers];
        const std::vector<float> next(place, place + kNumbers);
        middles.insert(middles.end(), next.begin(), next.end());
    }

    const size_t made = middles.size() / kNumbers;
    std::vector<int> lockOf(count, 0);
    std::vector<float> distance(count, 0.0f);
    const auto find = [&](size_t step) {
        WorkParallelForN((count + step - 1) / step, [&](size_t begin, size_t end) {
            for (size_t a = begin; a < end; ++a)
            {
                const size_t s = a * step;
                float least = std::numeric_limits<float>::infinity();
                for (size_t m = 0; m < made; ++m)
                    if (const float d = away(s, &middles[m * kNumbers]); d < least)
                    {
                        least = d;
                        lockOf[s] = int(m);
                    }
                distance[s] = least;
            }
        });
    };
    for (int round = 0; round < kRounds; ++round)
    {
        find(every);
        std::vector<double> sums(middles.size(), 0.0), whole(made, 0.0);
        for (size_t s = 0; s < count; s += every)
        {
            whole[size_t(lockOf[s])] += double(weights[s]);
            for (size_t i = 0; i < kNumbers; ++i)
                sums[size_t(lockOf[s]) * kNumbers + i] += double(weights[s]) * double(places[s * kNumbers + i]);
        }
        for (size_t m = 0; m < made; ++m)
            for (size_t i = 0; i < kNumbers && whole[m] > 0.0; ++i)
                middles[m * kNumbers + i] = float(sums[m * kNumbers + i] / whole[m]);
    }
    find(1);
    std::vector<std::vector<uint32_t>> strands(made);
    for (size_t s = 0; s < count; ++s)
        if (weights[s] > 0.0f)
            strands[size_t(lockOf[s])].push_back(uint32_t(s));
    for (std::vector<uint32_t>& lock : strands)
    {
        if (lock.empty())
            continue;
        locks->middle.push_back(*std::min_element(lock.begin(), lock.end(),
                                                  [&](uint32_t a, uint32_t b) { return distance[a] < distance[b]; }));
        locks->strands.push_back(std::move(lock));
    }
    return locks;
}

std::vector<GfVec3d> tubeOf(const Strands& strands, const std::vector<uint32_t>& lock, const GfMatrix4d& place)
{
    std::vector<GfVec3d> tube;
    if (lock.size() < kLeastStrands)
        return tube;
    std::vector<GfVec3d> points(lock.size() * kHairPoints);
    for (size_t s = 0; s < lock.size(); ++s)
    {
        if (lock[s] >= strands.count())
            return tube;
        spreadStrand(strands, lock[s], place, kHairPoints, &points[s * kHairPoints]);
    }
    const double each = 1.0 / double(lock.size());
    GfVec3d middles[kHairPoints];
    double length = 0.0;
    for (int k = 0; k < kHairPoints; ++k)
    {
        middles[k] = GfVec3d(0.0);
        for (size_t s = 0; s < lock.size(); ++s)
            middles[k] += points[s * kHairPoints + size_t(k)] * each;
        if (!std::isfinite(middles[k][0]) || !std::isfinite(middles[k][1]) || !std::isfinite(middles[k][2]))
            return tube;
        length += k > 0 ? (middles[k] - middles[k - 1]).GetLength() : 0.0;
    }
    if (!(length > 0.0))
        return tube;
    tube.reserve(size_t(kHairPoints * kLockSides));
    // Two ways across the lock, the same ones from ring to ring as far as it lets them.
    GfVec3d u(1, 0, 0);
    for (int k = 0; k < kHairPoints; ++k)
    {
        const GfVec3d way =
            (middles[std::min(k + 1, kHairPoints - 1)] - middles[std::max(k - 1, 0)]).GetNormalized();
        u -= way * GfDot(u, way);
        if (u.GetLengthSq() < 1e-6)
            u = GfCross(way, std::abs(way[2]) < 0.9 ? GfVec3d(0, 0, 1) : GfVec3d(0, 1, 0));
        u.Normalize();
        const GfVec3d v = GfCross(way, u);
        // How its strands are spread across the way, and the square root of that.
        const double least = 1e-10 * length * length;
        double uu = least, uv = 0.0, vv = least;
        for (size_t s = 0; s < lock.size(); ++s)
        {
            const GfVec3d by = points[s * kHairPoints + size_t(k)] - middles[k];
            const double x = GfDot(by, u), y = GfDot(by, v);
            uu += x * x * each;
            uv += x * y * each;
            vv += y * y * each;
        }
        const double root = std::sqrt(std::max(uu * vv - uv * uv, 0.0)), t = std::sqrt(uu + vv + 2.0 * root);
        const double a = (uu + root) / t, b = uv / t, c = (vv + root) / t;
        const double along = double(k) / (kHairPoints - 1);
        const double size = kWide * (1.0 - along * along * along) * (k == 0 ? kAtRoot : 1.0) + 1e-4;
        for (int i = 0; i < kLockSides; ++i)
        {
            const double turn = 2.0 * M_PI * i / kLockSides, p = std::cos(turn), q = std::sin(turn);
            tube.push_back(middles[k] + (u * (a * p + b * q) + v * (b * p + c * q)) * size);
        }
    }
    return tube;
}

}  // namespace usdcc_npr
