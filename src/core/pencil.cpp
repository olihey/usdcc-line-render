#include "core/pencil.h"

#include "core/noise.h"

#include <pxr/base/gf/math.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

using namespace pxr;

namespace ulr {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kLayers = 3;  // of bumps, each half as large as the one before
constexpr int kSheet = 1024;  // pixels until the paper repeats, at least
constexpr int kFewestBumps = 24;  // of the largest ones on that length
// The deepest hollows stay white, however hard one presses.
constexpr double kMostTouched = 0.98;
// How dark any number of coats get.
constexpr double kDarkest = 0.94;
// How much harder a line can press than usual.
constexpr double kHardest = 1.5;

// The part of a normal distribution that is below x.
double below(double x) { return 0.5 * std::erfc(-x * 0.70710678118654752); }

// The inverse of below().
double depthFor(double part)
{
    constexpr int kSteps = 1024;
    static const std::vector<double> table = [] {
        std::vector<double> values;
        for (int i = 0; i <= kSteps; ++i)
        {
            double low = -4.0, high = 4.0;
            for (int step = 0; step < 40; ++step)
                (below(0.5 * (low + high)) * kSteps < i ? low : high) = 0.5 * (low + high);
            values.push_back(low);
        }
        return values;
    }();
    const double at = std::clamp(part, 0.0, 1.0) * kSteps;
    const size_t i = std::min(size_t(at), size_t(kSteps - 1));
    return table[i] + (table[i + 1] - table[i]) * (at - double(i));
}

// How much is left of bumps of a size in pixels.
double keptAt(double pixels)
{
    const double t = std::clamp((pixels - 0.6) / 1.4, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// Gradient noise in a plane that repeats after `period` cells. Its deviation is 1.
double planeNoise(double x, double y, int period, uint32_t key)
{
    const int cellX = int(std::floor(x)), cellY = int(std::floor(y));
    double sum = 0.0;
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i)
        {
            const uint32_t column = uint32_t((cellX + i) % period), row = uint32_t((cellY + j) % period);
            const double angle =
                double(scramble(scramble(column ^ key) + 0x9e3779b9u + row)) * (2.0 * kPi / 4294967296.0);
            const double dx = x - cellX - i, dy = y - cellY - j;
            sum += fade(1.0 - std::abs(dx)) * fade(1.0 - std::abs(dy)) * (std::cos(angle) * dx + std::sin(angle) * dy);
        }
    return 4.62 * sum;
}

}  // namespace

Sheet::Sheet(const Paper& paper)
{
    const double bump = std::max(double(paper.grain), 1e-3);
    std::array<double, kLayers> strengths;
    double all = 0.0, lost = 0.0;
    for (int k = 0; k < kLayers; ++k)
    {
        const double strength = std::pow(double(paper.fine), k), kept = keptAt(bump * std::exp2(-k));
        strengths[size_t(k)] = strength * kept;
        all += strength * strength;
        lost += strength * strength * (1.0 - kept * kept);
    }
    _lost = std::sqrt(lost / all);
    if (strengths[0] <= 0.0)
        return;  // all of it is finer than a pixel

    // A whole number of the largest bumps on a whole number of pixels, so they are a little larger or smaller.
    const int bumps = std::max(int(std::ceil(kSheet / bump)), kFewestBumps);
    _size = std::max(int(std::lround(bumps * bump)), 1);
    _heights.resize(size_t(_size) * size_t(_size));
    WorkParallelForN(size_t(_size), [&](size_t begin, size_t end) {
        for (size_t y = begin; y < end; ++y)
            for (size_t x = 0; x < size_t(_size); ++x)
            {
                double sum = 0.0;
                for (int k = 0; k < kLayers && strengths[size_t(k)] > 0.0; ++k)
                {
                    const int period = bumps << k;
                    const double scale = double(period) / _size;
                    const uint32_t key = scramble(uint32_t(paper.seed) * 64u + uint32_t(k));
                    sum += strengths[size_t(k)] *
                           planeNoise((double(x) + 0.5) * scale, (double(y) + 0.5) * scale, period, key);
                }
                _heights[y * size_t(_size) + x] = float(sum / std::sqrt(all));
            }
    });
}

Height Sheet::at(int x, int y) const
{
    if (_heights.empty())
        return {0.0, _lost};
    const auto wrap = [&](int v) { return size_t((v % _size + _size) % _size); };
    return {double(_heights[wrap(y) * size_t(_size) + wrap(x)]), _lost};
}

std::shared_ptr<const Sheet> findSheet(const Paper& paper)
{
    static std::mutex mutex;
    static Paper lastPaper;
    static std::shared_ptr<const Sheet> last;
    const std::lock_guard<std::mutex> lock(mutex);
    if (!last || paper.grain != lastPaper.grain || paper.fine != lastPaper.fine || paper.seed != lastPaper.seed)
    {
        last = std::make_shared<const Sheet>(paper);
        lastPaper = paper;
    }
    return last;
}

std::vector<GrainAnchor> findGrainAnchors(const Strokes& strokes, const StyleTable& styles)
{
    std::vector<GrainAnchor> anchors(strokes.points.size());
    const double grain = std::max(double(styles.paper().grain), 1e-3);
    const uint32_t seed = scramble(uint32_t(styles.paper().seed) + 1u);
    const auto findAnchor = [&](const Stroke& stroke, size_t i) {
        const StrokePoint& point = strokes.points[i];
        const auto isUsable = [&](size_t k) {
            const StrokePoint& other = strokes.points[k];
            return other.place[3] > 0.0 && other.primId == point.primId && other.instanceId == point.instanceId;
        };
        const auto placeOf = [&](size_t k) {
            const GfVec4d& p = strokes.points[k].place;
            return GfVec3d(p[0], p[1], p[2]) / p[3];
        };
        if (!isUsable(i))
            return;
        // The way the line goes there, on the object and on screen.
        size_t a = i, b = i;
        for (int step = 0; step < 2; ++step)
        {
            if (a > stroke.begin && isUsable(a - 1))
                --a;
            if (b + 1 < stroke.end && isUsable(b + 1))
                ++b;
        }
        const double pixels = double(strokes.points[b].distance - strokes.points[a].distance);
        const GfVec3d along = placeOf(b) - placeOf(a);
        const double length = along.GetLength();
        if (!(pixels > 0.0) || !(length > 0.0))
            return;
        // Any direction across the line does, as long as it stays the same: noise looks alike in all of them.
        GfVec3d side = GfCross(along, GfVec3d(0.36, 0.48, 0.8));
        if (side.GetLength() < 1e-3 * length)
            side = GfCross(along, GfVec3d(0.8, 0.36, 0.48));
        GrainAnchor& anchor = anchors[i];
        anchor.place = placeOf(i);
        anchor.side = side.GetNormalized() * (length / pixels);
        anchor.level = std::log2(grain * length / pixels);
        // Nothing here may depend on what else is in the picture, or the grain jumps from frame to frame.
        anchor.key = scramble(scramble(uint32_t(point.primId)) + uint32_t(point.instanceId)) + seed;
        anchor.isSet = std::isfinite(anchor.level);
    };
    WorkParallelForN(strokes.strokes.size(), [&](size_t begin, size_t end) {
        for (size_t s = begin; s < end; ++s)
        {
            const Stroke& stroke = strokes.strokes[s];
            if (styles.styles()[size_t(stroke.style)].medium == Medium::kPencil)
                for (size_t i = stroke.begin; i < stroke.end; ++i)
                    findAnchor(stroke, i);
        }
    });
    return anchors;
}

Height heightOnLine(const GrainAnchor& a, const GrainAnchor& b, double t, double side, const Paper& paper)
{
    const GfVec3d place = GfLerp(t, a.place, b.place) + GfLerp(t, a.side, b.side) * side;
    const double level = GfLerp(t, a.level, b.level), whole = std::floor(level);
    double sum = 0.0, all = 0.0, lost = 0.0;
    // The sizes of bumps are powers of 2 on the object. They come and go bit by bit, so a zoom does not jump.
    for (int i = 1; i > -kLayers; --i)
    {
        const double size = whole + i, layer = level - size;  // -1 is twice as large as the largest
        const double strength = std::pow(double(paper.fine), layer) *
                                std::clamp(layer < 0.0 ? 1.0 + layer : double(kLayers) - layer, 0.0, 1.0);
        if (strength <= 0.0)
            continue;
        const double kept = keptAt(double(paper.grain) * std::exp2(-layer));
        all += strength * strength;
        lost += strength * strength * (1.0 - kept * kept);
        if (kept > 0.0)
            sum += strength * kept * kNoiseScale *
                   noise(place * std::exp2(-size), a.key + uint32_t(int(size)) * 0x2545f491u);
    }
    return {sum / std::sqrt(all), std::sqrt(lost / all)};
}

double touchAt(const Pencil& pencil, double distance, double width, double usual)
{
    const double half = std::max(0.5 * width, 1e-3), power = double(pencil.round) + 1.0;
    // The pressure from the middle to a place in half widths, added up: over a pixel, not at its middle.
    const auto sum = [&](double x) {
        x = std::clamp(x, -1.0, 1.0);
        return x - std::copysign(std::pow(std::abs(x), power) / power, x);
    };
    const double across = half * (sum((distance + 0.5) / half) - sum((distance - 0.5) / half));
    const double pressure = std::min(width / std::max(usual, 1e-3), kHardest);
    return std::clamp(double(pencil.touch) * pressure * across, 0.0, kMostTouched);
}

double coatAt(const Pencil& pencil, double touch, const Height& height)
{
    if (!(touch > 0.0))
        return 0.0;
    const double soft = double(pencil.soft), load = double(pencil.load);
    const double spread = std::max(std::sqrt(height.lost * height.lost + soft * soft), 1e-3);
    // How deep the lead reaches at this height. It leaves 1 - exp(-load * depth) there, and nothing where it does
    // not reach: this is the mean of that for depths that vary by `spread`.
    const double depth = height.height + depthFor(touch) * std::sqrt(1.0 + soft * soft);
    const double missing = std::exp(std::min(load * (0.5 * load * spread * spread - depth), 50.0)) *
                           below(depth / spread - load * spread);
    return double(pencil.darkness) * std::clamp(below(depth / spread) - missing, 0.0, 1.0);
}

double addCoat(double before, double coat) { return before + coat * std::max(1.0 - before / kDarkest, 0.0); }

double pencilTone(const Pencil& pencil)
{
    constexpr int kSteps = 32;
    double sum = 0.0;
    for (int i = 0; i < kSteps; ++i)
    {
        const double x = (i + 0.5) / kSteps, touch = double(pencil.touch) * (1.0 - std::pow(x, double(pencil.round)));
        sum += coatAt(pencil, std::min(touch, kMostTouched), Height()) / kSteps;
    }
    return sum;
}

}  // namespace ulr
