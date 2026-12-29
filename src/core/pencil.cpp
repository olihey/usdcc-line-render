#include "core/pencil.h"

#include "core/noise.h"

#include <pxr/base/gf/math.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

using namespace pxr;

namespace usdcc_npr {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kLayers = 3;  // of bumps, each half as large as the one before
// Pixels until the paper repeats, at least, in a picture as high as the reference, and at most in any: a larger
// one has the same sheet, as long as that is no larger than this.
constexpr int kSheet = 1024, kLargestSheet = 4096;
constexpr int kFewestBumps = 24;  // of the largest ones on that length

// How many of the largest bumps a sheet has from side to side, as a multiple of `unit`. The same at any size of the
// picture, so that the same bumps are at the same places of it.
int bumpsOf(const Paper& paper, int unit)
{
    const double grain = std::max(double(paper.grain), 1e-3);
    const int most = std::max(int(kLargestSheet / paper.bump()), kFewestBumps);
    const int bumps = std::min(std::max(int(std::ceil(kSheet / grain)), kFewestBumps), most);
    return (bumps + unit - 1) / unit * unit;
}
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

constexpr int kChain = 24;  // ribs of laid paper from one chain line to the next

// A sheet of a kind, before its heights are spread as a normal distribution's are. `x` and `y` count its largest
// bumps, threads or ribs, and it repeats after `period` of them.
double rawHeight(PaperKind kind, double x, double y, int period, uint32_t key)
{
    // Layers of bumps, each half as large as the one before.
    const auto bumps = [&](int layers, double gain, uint32_t use) {
        double sum = 0.0, strength = 1.0;
        for (int k = 0; k < layers; ++k, strength *= gain)
            sum += strength * planeNoise(x * double(1 << k), y * double(1 << k), period << k,
                                         scramble(key + use * 16u + uint32_t(k)));
        return sum;
    };
    // Where two bumps meet. Gradient noise is weak along the lines of its cells, which would show as a grid in what
    // is cut off at 0: so two of them, half a cell apart.
    const auto crease = [&](double fine) {
        const int cells = int(fine) * period;
        return 0.7 * (planeNoise(fine * x, fine * y, cells, scramble(key + 16u + uint32_t(fine))) +
                      planeNoise(fine * x + 0.5, fine * y + 0.5, cells, scramble(key + 24u + uint32_t(fine))));
    };
    switch (kind)
    {
    case PaperKind::kPlain: break;
    case PaperKind::kColdPressed:
        // The felt leaves rounded bumps, with creases where two of them meet.
        return bumps(3, 0.5, 0) - 1.1 * std::abs(crease(2.0));
    case PaperKind::kRough: return bumps(4, 0.6, 0) - 2.2 * std::abs(crease(1.0) + 0.6 * crease(2.0));
    case PaperKind::kLaid:
    {
        // The wires of the mould: many fine ones, and one across them now and then.
        const double rib = std::cos(2.0 * kPi * y);
        const double fromChain = (x / kChain - std::floor(x / kChain) - 0.5) * kChain;
        return rib - 2.0 * std::exp(-4.0 * fromChain * fromChain) + 0.6 * bumps(2, 0.6, 0);
    }
    case PaperKind::kCanvas:
    {
        // Threads are never quite straight.
        const double bend = 0.15 * planeNoise(x / 8.0, y / 8.0, period / 8, scramble(key + 16u));
        const double u = x + bend, v = y - bend, wholeU = std::floor(u), wholeV = std::floor(v);
        const double lift = (int64_t(wholeU) + int64_t(wholeV)) & 1 ? 0.45 : -0.45;
        // A thread is round across, and rises where it goes over the one that crosses it.
        const auto round = [](double part) {
            return std::sqrt(std::max(1.0 - (2.0 * part - 1.0) * (2.0 * part - 1.0), 0.0));
        };
        const double warp = round(u - wholeU) * (0.5 + lift * std::cos(kPi * (v - wholeV - 0.5)));
        const double weft = round(v - wholeV) * (0.5 - lift * std::cos(kPi * (u - wholeU - 0.5)));
        return std::max(warp, weft) + 0.04 * planeNoise(3.0 * x, 3.0 * y, 3 * period, scramble(key + 32u));
    }
    }
    return 0.0;
}

}  // namespace

void Sheet::_shape(const Paper& paper)
{
    const double bump = paper.bump();
    // A whole number of what repeats, on a whole number of pixels.
    const int unit = paper.kind == PaperKind::kCanvas ? 8 : paper.kind == PaperKind::kLaid ? kChain : 1;
    const int bumps = bumpsOf(paper, unit);
    _size = std::max(int(std::lround(bumps * bump)), 1);
    // Several places in each pixel where the sheet is fine: what they differ by is lost in the pixel.
    const size_t fine = size_t(std::clamp(int(std::ceil(8.0 / bump)), 1, 4)), side = size_t(_size) * fine;
    const uint32_t key = scramble(uint32_t(paper.seed) * 64u + 32u + uint32_t(paper.kind));
    const double scale = double(bumps) / double(side);
    std::vector<float> raw(side * side);
    WorkParallelForN(side, [&](size_t begin, size_t end) {
        for (size_t y = begin; y < end; ++y)
            for (size_t x = 0; x < side; ++x)
                raw[y * side + x] =
                    float(rawHeight(paper.kind, (double(x) + 0.5) * scale, (double(y) + 0.5) * scale, bumps, key));
    });

    // From the order of the heights to a normal distribution, by a table.
    constexpr size_t kBins = 4096;
    const auto [lowest, highest] = std::minmax_element(raw.begin(), raw.end());
    const float low = *lowest, range = std::max(*highest - low, 1e-6f);
    const auto binOf = [&](float value) { return std::min(size_t((value - low) / range * float(kBins)), kBins - 1); };
    std::vector<size_t> counts(kBins, 0);
    for (const float value : raw)
        ++counts[binOf(value)];
    std::vector<float> spread(kBins);
    size_t below = 0;
    for (size_t i = 0; i < kBins; ++i)
    {
        spread[i] = float(depthFor((double(below) + 0.5 * double(counts[i])) / double(raw.size())));
        below += counts[i];
    }

    _heights.resize(size_t(_size) * size_t(_size));
    std::vector<double> lostInRow(size_t(_size), 0.0);
    WorkParallelForN(size_t(_size), [&](size_t begin, size_t end) {
        for (size_t y = begin; y < end; ++y)
            for (size_t x = 0; x < size_t(_size); ++x)
            {
                double sum = 0.0, squares = 0.0;
                for (size_t j = 0; j < fine; ++j)
                    for (size_t i = 0; i < fine; ++i)
                    {
                        const double height = double(spread[binOf(raw[(y * fine + j) * side + x * fine + i])]);
                        sum += height;
                        squares += height * height;
                    }
                const double mean = sum / double(fine * fine);
                _heights[y * size_t(_size) + x] = float(mean);
                lostInRow[y] += squares / double(fine * fine) - mean * mean;
            }
    });
    double lost = 0.0;
    for (const double row : lostInRow)
        lost += row;
    _lost = std::sqrt(std::max(lost / (double(_size) * double(_size)), 0.0));
}

Sheet::Sheet(const Paper& paper)
{
    if (paper.kind != PaperKind::kPlain)
    {
        _shape(paper);
        return;
    }
    const double bump = paper.bump();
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
    const int bumps = bumpsOf(paper, 1);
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
    if (!last || paper.grain != lastPaper.grain || paper.scale != lastPaper.scale || paper.fine != lastPaper.fine ||
        paper.seed != lastPaper.seed || paper.kind != lastPaper.kind)
    {
        last = std::make_shared<const Sheet>(paper);
        lastPaper = paper;
    }
    return last;
}

std::vector<GrainAnchor> findGrainAnchors(const Strokes& strokes, const StyleTable& styles)
{
    std::vector<GrainAnchor> anchors(strokes.points.size());
    const double grain = styles.paper().bump();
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
            const LineStyle& style = styles.styles()[size_t(stroke.style)];
            if (stickOf(style) || style.medium == Medium::kOil)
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
        const double kept = keptAt(paper.bump() * std::exp2(-layer));
        all += strength * strength;
        lost += strength * strength * (1.0 - kept * kept);
        if (kept > 0.0)
            sum += strength * kept * kNoiseScale *
                   noise(place * std::exp2(-size), a.key + uint32_t(int(size)) * 0x2545f491u);
    }
    return {sum / std::sqrt(all), std::sqrt(lost / all)};
}

double partBelow(const Height& height) { return below(height.height); }

double touchedPart(const Height& height, double open, double soft)
{
    if (!(open > 0.0))
        return 1.0;
    if (!(open < 1.0))
        return 0.0;
    return below((height.height - depthFor(open)) / std::max(std::sqrt(height.lost * height.lost + soft * soft), 1e-3));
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

double streakAt(double along, double across, uint32_t key)
{
    // Grains in the stick are harder or softer than the rest, for a while.
    const double fine = flatNoise(5.0 * across + 40.0, along / 45.0, key + 11u);
    const double broad = flatNoise(1.6 * across + 80.0, along / 90.0, key + 12u);
    return 1.0 + 0.3 * (fine - 0.5) + 0.3 * (broad - 0.5);
}

WaxDab waxAt(const Pencil& crayon, double touch, const Height& height, double before, int x, int y, double scale)
{
    // How far wax lifts the ground, in deviations of its height, and how much of a crayon's layer is lumps.
    constexpr double kFills = 0.9, kLumps = 0.8, kLumpSize = 2.4;
    Height ground = height;
    ground.height += kFills * std::min(before, 1.5);
    WaxDab dab;
    dab.cover = coatAt(crayon, touch, ground);
    const double lump = flatNoise(double(x) / (kLumpSize * scale), double(y) / (kLumpSize * scale), 77u);
    dab.thick = dab.cover * (1.0 + kLumps * (lump - 0.5));
    return dab;
}

GfVec3f waxColor(const GfVec3f& color, const GfVec3f& under, double covered)
{
    constexpr float kLetsThrough = 0.45f;
    const float part = kLetsThrough * float(std::clamp(covered, 0.0, 1.0));
    return color * (1.0f - part) + GfCompMult(color, under) * part;
}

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

}  // namespace usdcc_npr
