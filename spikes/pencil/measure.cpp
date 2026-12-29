// Finds the pencil's values in a scan of single strokes, by drawing strokes with other values until they measure
// the same.
//   measure <scan.png> <dots per inch> [<out.png> [<start>]]
// The picture has every stroke of the scan next to one by the pencil, in a random order. <out.png>.txt says
// which is which. <start> has values to begin with, such as "grain=0.3,soft=0.5".
#include "lead.h"
#include "picture.h"

#include "core/rasterizer.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <functional>
#include <random>

using namespace pxr;
using namespace usdcc_npr;

namespace {

constexpr double kReach = 0.9;     // mm to each side of a stroke that count
constexpr double kShortest = 25.0;  // mm; shorter ones are left out
// mm along a stroke at which its grain is compared with itself.
constexpr std::array<double, 7> kLags = {0.045, 0.09, 0.14, 0.2, 0.3, 0.45, 0.7};
// And where no grain is left to compare: what is still alike there comes from the hand.
constexpr double kFar = 2.0;
constexpr double kEnds = 6.0;       // mm at each end that do not count: there the hand comes and goes

// A stroke laid out straight: a row for each step across it, a column for each along it. 0 is paper, 1 is black.
struct Strip
{
    Picture ink;
    double ppmm = 0.0;
    int middle() const { return ink.height / 2; }
};

struct Numbers
{
    double width = 0.0;   // mm, where the line has half its strength
    double mean = 0.0;    // in the core of the line, as are the next four
    double spread = 0.0;
    double light = 0.0, dark = 0.0;  // a tenth of the pixels is lighter, and a tenth is darker
    double along = 0.0;   // mm until the grain has half forgotten itself
    double slow = 0.0;    // how much the tone varies over 5 mm and more, as a part of it
    std::vector<double> alike;    // at kLags: 1 is the same, 0 has nothing in common
    std::vector<double> profile;  // at each hundredth of kReach, from the middle outwards; 1 is the most
};

Numbers measure(const Strip& strip, double noise)
{
    Numbers numbers;
    const Picture& ink = strip.ink;
    const int skip = std::min(int(kEnds * strip.ppmm), ink.width / 4), from = skip, to = ink.width - skip;
    std::vector<double> rows;
    for (int y = 0; y < ink.height; ++y)
    {
        double sum = 0.0;
        for (int x = from; x < to; ++x)
            sum += double(ink.at(x, y));
        rows.push_back(sum / (to - from));
    }
    const auto across = [&](double mm) {
        const double at = mm * strip.ppmm;
        const auto row = [&](double y) {
            y = std::clamp(y, 0.0, double(ink.height) - 1.001);
            return rows[size_t(y)] + (rows[size_t(y) + 1] - rows[size_t(y)]) * (y - std::floor(y));
        };
        return 0.5 * (row(strip.middle() + at) + row(strip.middle() - at));
    };
    double most = 1e-6;
    for (int i = 0; i <= 10; ++i)
        most = std::max(most, across(0.01 * i));
    for (int i = 0; i <= 100; ++i)
        numbers.profile.push_back(std::max(across(kReach * i / 100.0), 0.0) / most);
    int half = 0;
    while (half < 100 && numbers.profile[size_t(half)] > 0.5)
        ++half;
    numbers.width = 2.0 * kReach * half / 100.0;

    const int core = std::max(int(0.2 * numbers.width * strip.ppmm), 0);
    std::vector<double> values;
    for (int y = strip.middle() - core; y <= strip.middle() + core; ++y)
        for (int x = from; x < to; ++x)
            values.push_back(double(ink.at(x, y)));
    double squares = 0.0;
    for (const double value : values)
        numbers.mean += value / double(values.size());
    for (const double value : values)
        squares += (value - numbers.mean) * (value - numbers.mean) / double(values.size());
    numbers.spread = std::sqrt(std::max(squares - noise * noise, 0.0));
    std::sort(values.begin(), values.end());
    numbers.light = values[values.size() / 10];
    numbers.dark = values[values.size() * 9 / 10];

    // What changes over 5 mm is the hand, the rest is the grain.
    const int window = std::max(int(5.0 * strip.ppmm), 1), columns = to - from;
    std::vector<double> tones;
    for (int x = from; x < to; ++x)
    {
        double sum = 0.0;
        for (int y = strip.middle() - core; y <= strip.middle() + core; ++y)
            sum += double(ink.at(x, y)) / (2 * core + 1);
        tones.push_back(sum);
    }
    double slow = 0.0;
    int blocks = 0;
    for (int x = 0; x + window <= columns; x += window, ++blocks)
    {
        double sum = 0.0;
        for (int i = 0; i < window; ++i)
            sum += tones[size_t(x + i)] / window;
        slow += (sum - numbers.mean) * (sum - numbers.mean);
    }
    numbers.slow = std::sqrt(slow / std::max(blocks, 1)) / std::max(numbers.mean, 1e-6);
    std::vector<double> curve;
    for (int lag = 0; lag < int(kFar * strip.ppmm) + 2; ++lag)
    {
        double sum = 0.0;
        size_t count = 0;
        for (int y = strip.middle() - core; y <= strip.middle() + core; ++y)
            for (int x = from; x + lag < to; ++x, ++count)
            {
                const double d = double(ink.at(x, y)) - double(ink.at(x + lag, y));
                sum += d * d;
            }
        // Half the mean square of the differences grows from 0 to the variance.
        curve.push_back(1.0 - 0.5 * sum / double(count) / std::max(squares, 1e-12));
    }
    double rest = 0.0;
    const size_t tail = size_t(1.2 * strip.ppmm);
    for (size_t lag = tail; lag < curve.size(); ++lag)
        rest += curve[lag] / double(curve.size() - tail);
    rest = std::clamp(rest, 0.0, 0.9);
    for (double& value : curve)
        value = (value - rest) / (1.0 - rest);
    numbers.spread *= std::sqrt(1.0 - rest);
    for (const double lag : kLags)
    {
        const double at = lag * strip.ppmm;
        numbers.alike.push_back(curve[size_t(at)] +
                                (curve[size_t(at) + 1] - curve[size_t(at)]) * (at - std::floor(at)));
    }
    for (size_t lag = 1; lag < curve.size() && numbers.along == 0.0; ++lag)
        if (curve[lag] < 0.5)
            numbers.along = (double(lag) - 1.0 + (curve[lag - 1] - 0.5) / (curve[lag - 1] - curve[lag])) / strip.ppmm;
    return numbers;
}

float sample(const Picture& picture, double x, double y)
{
    x = std::clamp(x, 0.0, picture.width - 1.001);
    y = std::clamp(y, 0.0, picture.height - 1.001);
    const int ix = int(x), iy = int(y);
    const float fx = float(x - ix), fy = float(y - iy);
    return (picture.at(ix, iy) * (1 - fx) + picture.at(ix + 1, iy) * fx) * (1 - fy) +
           (picture.at(ix, iy + 1) * (1 - fx) + picture.at(ix + 1, iy + 1) * fx) * fy;
}

// Turns the paper's own tone, which light and shade change slowly, into 0. Returns the noise that is left.
double removePaper(Picture* picture, double ppmm)
{
    const int cell = std::max(int(4.0 * ppmm), 1);
    Picture white(picture->width / cell + 2, picture->height / cell + 2);
    std::vector<double> noises;
    for (int j = 0; j < white.height; ++j)
        for (int i = 0; i < white.width; ++i)
        {
            std::vector<float> values;
            for (int y = std::max((j - 1) * cell, 0); y < std::min((j + 1) * cell, picture->height); y += 2)
                for (int x = std::max((i - 1) * cell, 0); x < std::min((i + 1) * cell, picture->width); x += 2)
                    values.push_back(picture->at(x, y));
            if (values.empty())
                continue;
            // Most of the sheet is empty, so its own tone is the one in the middle.
            std::sort(values.begin(), values.end());
            white.at(i, j) = values[values.size() / 2];
            noises.push_back(double(values[values.size() * 84 / 100] - values[values.size() / 2]));
        }
    for (int y = 0; y < picture->height; ++y)
        for (int x = 0; x < picture->width; ++x)
            picture->at(x, y) =
                1.0f - picture->at(x, y) / std::max(sample(white, double(x) / cell, double(y) / cell), 0.05f);
    std::sort(noises.begin(), noises.end());
    return noises.empty() ? 0.0 : noises[noises.size() / 4];
}

// Every long stroke that has no other one next to it.
std::vector<Strip> findStrokes(const Picture& ink, double ppmm, double noise)
{
    // On a coarse grid, with the ink around each cell, so that grain has no gaps.
    const double cell = 0.2 * ppmm;
    const int columns = int(ink.width / cell), rows = int(ink.height / cell);
    Picture coarse(columns, rows, 0.0f), wide = coarse;
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < columns; ++x)
        {
            double sum = 0.0;
            int count = 0;
            for (int j = int(y * cell); j < int((y + 1) * cell); ++j)
                for (int i = int(x * cell); i < int((x + 1) * cell); ++i, ++count)
                    sum += double(ink.at(i, j));
            coarse.at(x, y) = float(sum / std::max(count, 1));
        }
    for (int y = 1; y + 1 < rows; ++y)
        for (int x = 1; x + 1 < columns; ++x)
            for (int j = -1; j <= 1; ++j)
                for (int i = -1; i <= 1; ++i)
                    wide.at(x, y) += coarse.at(x + i, y + j) / 9.0f;
    const float least = std::max(0.015f, float(noise));
    std::vector<int> part(size_t(columns) * size_t(rows), -1);
    std::vector<Strip> strips;
    for (int start = 0; start < columns * rows; ++start)
    {
        if (part[size_t(start)] >= 0 || wide.values[size_t(start)] < least)
            continue;
        std::vector<int> cells{start};
        part[size_t(start)] = start;
        for (size_t k = 0; k < cells.size(); ++k)
            for (int j = -2; j <= 2; ++j)
                for (int i = -2; i <= 2; ++i)
                {
                    const int x = cells[k] % columns + i, y = cells[k] / columns + j;
                    if (x < 0 || y < 0 || x >= columns || y >= rows)
                        continue;
                    const int next = y * columns + x;
                    if (part[size_t(next)] < 0 && wide.values[size_t(next)] >= least)
                    {
                        part[size_t(next)] = start;
                        cells.push_back(next);
                    }
                }
        GfVec2d center(0.0);
        for (const int c : cells)
            center += GfVec2d(c % columns + 0.5, c / columns + 0.5) / double(cells.size());
        double xx = 0.0, xy = 0.0, yy = 0.0;
        for (const int c : cells)
        {
            const GfVec2d d = GfVec2d(c % columns + 0.5, c / columns + 0.5) - center;
            xx += d[0] * d[0];
            xy += d[0] * d[1];
            yy += d[1] * d[1];
        }
        const double angle = 0.5 * std::atan2(2.0 * xy, xx - yy);
        const GfVec2d along(std::cos(angle), std::sin(angle)), side(-along[1], along[0]);
        double low = 1e9, high = -1e9, left = 1e9, right = -1e9;
        for (const int c : cells)
        {
            const GfVec2d d = GfVec2d(c % columns + 0.5, c / columns + 0.5) - center;
            low = std::min(low, GfDot(d, along));
            high = std::max(high, GfDot(d, along));
            left = std::min(left, GfDot(d, side));
            right = std::max(right, GfDot(d, side));
        }
        const double length = (high - low) * 0.2, thick = (right - left) * 0.2;
        const double mean = double(cells.size()) * 0.04 / std::max(length, 1e-6);
        if (length < kShortest || thick > 0.15 * length || mean > 2.2)
            continue;

        // Its middle at every step, then smooth over some millimetres.
        const int steps = int((high - low) * cell);
        std::vector<double> middle;
        double last = 0.0;
        const GfVec2d origin = center * cell;
        for (int s = 0; s < steps; ++s)
        {
            double sum = 0.0, weight = 0.0;
            for (double v = -1.2 * ppmm; v <= 1.2 * ppmm; v += 1.0)
            {
                const GfVec2d p = origin + along * (low * cell + s) + side * (last + v);
                const double w = std::max(double(sample(ink, p[0], p[1])) - 2.0 * noise, 0.0);
                sum += w * (last + v);
                weight += w;
            }
            middle.push_back(weight > 0.5 ? sum / weight : last);
            last += 0.05 * (middle.back() - last);
        }
        for (int pass = 0; pass < 3; ++pass)
        {
            std::vector<double> sums{0.0};
            for (const double m : middle)
                sums.push_back(sums.back() + m);
            const int reach = int(1.0 * ppmm);
            for (int s = 0; s < steps; ++s)
            {
                const int a = std::max(s - reach, 0), b = std::min(s + reach + 1, steps);
                middle[size_t(s)] = (sums[size_t(b)] - sums[size_t(a)]) / (b - a);
            }
        }
        Strip strip;
        strip.ppmm = ppmm;
        const int half = int(kReach * ppmm);
        strip.ink = Picture(steps, 2 * half + 1);
        for (int s = 0; s < steps; ++s)
            for (int v = -half; v <= half; ++v)
            {
                const GfVec2d p = origin + along * (low * cell + s) + side * (middle[size_t(s)] + v);
                // The nearest pixel: anything smoother would blur the grain.
                const int x = std::clamp(int(p[0]), 0, ink.width - 1), y = std::clamp(int(p[1]), 0, ink.height - 1);
                strip.ink.at(s, v + half) = ink.at(x, y);
            }
        strips.push_back(strip);
    }
    return strips;
}

// A straight stroke by the pencil, as a strip.
Strip drawStrip(const Lead& pencil, double widthMm, double lengthMm, double offset)
{
    StyleSettings settings;
    pencil.apply(&settings);
    settings.line.width = float(widthMm * pencil.pixelsPerMm);
    StyleTable styles(settings, [](const SdfPath&) { return nullptr; });
    styles.add({});
    const int half = int(kReach * pencil.pixelsPerMm), columns = int(lengthMm * pencil.pixelsPerMm);
    // Elsewhere on the paper for each stroke, so that no two are the same.
    const int down = int(offset * 7.3 * pencil.pixelsPerMm) % 400;
    Strokes strokes;
    Stroke stroke{0, 2, StyleTable::index(kLineCrease, false), 0, false, false, false};
    for (int i = 0; i < 2; ++i)
    {
        StrokePoint point;
        point.p = GfVec2f(float(i * columns), float(down + half) + 0.5f);
        point.distance = float(i * columns);
        point.depth = 0.5f;
        point.width = settings.line.width;
        point.primId = point.instanceId = point.elementId = 0;
        strokes.points.push_back(point);
    }
    strokes.strokes.push_back(stroke);
    Image image;
    image.reset(columns, down + 2 * half + 1);
    rasterize(strokes, styles, GfRect2i(GfVec2i(0), image.width, image.height), &image);
    Strip strip;
    strip.ppmm = pencil.pixelsPerMm;
    strip.ink = Picture(columns, 2 * half + 1);
    for (int y = 0; y < strip.ink.height; ++y)
        for (int x = 0; x < columns; ++x)
            strip.ink.at(x, y) = image.color[4 * (size_t(y + down) * size_t(columns) + size_t(x)) + 3];
    return strip;
}

Numbers mix(const Numbers& a, const Numbers& b, double t)
{
    Numbers n = a;
    for (double Numbers::*value : {&Numbers::width, &Numbers::mean, &Numbers::spread, &Numbers::light, &Numbers::dark,
                                   &Numbers::along, &Numbers::slow})
        n.*value = a.*value + (b.*value - a.*value) * t;
    for (size_t i = 0; i < n.alike.size(); ++i)
        n.alike[i] = a.alike[i] + (b.alike[i] - a.alike[i]) * t;
    for (size_t i = 0; i < n.profile.size(); ++i)
        n.profile[i] = a.profile[i] + (b.profile[i] - a.profile[i]) * t;
    return n;
}

// What the pencil measures at a row of pressures, and from that at the tone of each stroke of the scan.
struct Model
{
    std::vector<double> pressures;
    std::vector<Numbers> numbers;

    Model(Lead pencil, double width)
    {
        for (double p = 0.05; p < 1.0; p += 0.093)
            pressures.push_back(p);
        numbers.resize(pressures.size());
        drawStrip(pencil, width, 1.0, 0.0);  // makes the paper
        WorkParallelForN(pressures.size(), [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
            {
                Lead one = pencil;
                one.touch = pressures[i];
                numbers[i] = measure(drawStrip(one, width, 70.0, double(i)), 0.0);
            }
        });
    }
    Numbers at(double mean, double* pressure) const
    {
        size_t i = 0;
        while (i + 2 < numbers.size() && numbers[i + 1].mean < mean)
            ++i;
        const double t =
            std::clamp((mean - numbers[i].mean) / std::max(numbers[i + 1].mean - numbers[i].mean, 1e-6), 0.0, 1.0);
        *pressure = pressures[i] + (pressures[i + 1] - pressures[i]) * t;
        return mix(numbers[i], numbers[i + 1], t);
    }
};

double difference(const Numbers& a, const Numbers& b)
{
    const auto square = [](double x) { return x * x; };
    double profile = 0.0;
    // Each in units of about what one can see.
    for (size_t i = 0; i < a.profile.size(); ++i)
    {
        // At the same part of the width.
        const double at = double(i) * b.width / std::max(a.width, 1e-6);
        const size_t k = std::min(size_t(at), b.profile.size() - 2);
        const double other = b.profile[k] + (b.profile[k + 1] - b.profile[k]) * std::min(at - double(k), 1.0);
        profile += square((a.profile[i] - other) / 0.1) / double(a.profile.size());
    }
    double grain = 0.0;
    for (size_t i = 0; i < a.alike.size(); ++i)
        grain += square((a.alike[i] - b.alike[i]) / 0.04) / double(a.alike.size());
    return square((a.mean - b.mean) / 0.03) + square((a.spread - b.spread) / 0.03) +
           square((a.light - b.light) / 0.05) + square((a.dark - b.dark) / 0.05) +
           3.0 * grain + profile;
}

}  // namespace

int main(int count, char** words)
{
    Picture ink;
    if (count < 3 || !readPicture(words[1], &ink) || std::atof(words[2]) <= 0.0)
    {
        std::fprintf(stderr, "measure scan.png dots-per-inch [out.png [start]]   (PNG or JPEG)\n");
        return 2;
    }
    double ppmm = std::atof(words[2]) / 25.4;
    // More than 600 dots per inch make this slow and show little else.
    while (ppmm > 30.0)
    {
        Picture smaller(ink.width / 2, ink.height / 2);
        for (int y = 0; y < smaller.height; ++y)
            for (int x = 0; x < smaller.width; ++x)
                smaller.at(x, y) = 0.25f * (ink.at(2 * x, 2 * y) + ink.at(2 * x + 1, 2 * y) + ink.at(2 * x, 2 * y + 1) +
                                            ink.at(2 * x + 1, 2 * y + 1));
        ink = smaller;
        ppmm *= 0.5;
    }
    const double noise = removePaper(&ink, ppmm);
    std::vector<Strip> strips = findStrokes(ink, ppmm, noise);
    std::printf("%.1f pixels per mm, noise of the paper %.3f, %zu strokes\n", ppmm, noise, strips.size());
    if (strips.empty())
        return 1;
    std::sort(strips.begin(), strips.end(),
              [&](const Strip& a, const Strip& b) { return measure(a, noise).mean < measure(b, noise).mean; });
    std::vector<Numbers> scanned;
    double width = 0.0, slow = 0.0;
    std::printf("stroke  width mm  mean  spread  light  dark  grain mm  slow\n");
    for (size_t i = 0; i < strips.size(); ++i)
    {
        scanned.push_back(measure(strips[i], noise));
        const Numbers& n = scanned.back();
        std::printf("%4zu    %.2f      %.3f %.3f   %.3f  %.3f %.3f     %.2f\n", i, n.width, n.mean, n.spread, n.light,
                    n.dark, n.along, n.slow);
        width += n.width / double(strips.size());
        slow += n.slow / double(strips.size());
    }

    Lead pencil = parseLead(count > 4 ? words[4] : "");
    pencil.pixelsPerMm = ppmm;
    double drawn = width * 1.25;  // the whole width, which is more than that at half the strength
    const auto errorOf = [&](const Lead& candidate) {
        const Model model(candidate, drawn);
        double sum = 0.0, pressure;
        for (const Numbers& n : scanned)
            sum += difference(n, model.at(n.mean, &pressure)) / double(scanned.size());
        return sum;
    };
    struct Value
    {
        const char* name;
        double Lead::*value;
        double low, high, step;
    };
    const std::vector<Value> values = {{"grain", &Lead::grain, 0.05, 1.0, 1.5}, {"soft", &Lead::soft, 0.05, 2.0, 1.6},
                                 {"load", &Lead::load, 0.3, 8.0, 1.6},    {"darkness", &Lead::darkness, 0.2, 0.98, 1.2},
                                 {"fine", &Lead::fine, 0.2, 1.0, 1.3},    {"round", &Lead::round, 1.0, 10.0, 1.5}};
    // One value at a time gets stuck where two make up for each other, so this begins at several places.
    const Lead start = pencil;
    const double startWidth = drawn;
    double least = 1e30, leastWidth = drawn;
    Lead leastPencil = pencil;
    for (int from = 0; from < 6; ++from)
    {
        pencil = start;
        drawn = startWidth;
        if (from > 0)
        {
            pencil.grain *= from % 2 ? 0.6 : 1.7;
            pencil.fine = from % 3 ? 0.45 : 0.85;
            pencil.soft *= from < 3 ? 0.5 : 2.0;
            pencil.load *= from % 4 < 2 ? 1.6 : 0.6;
        }
        std::vector<Value> steps = values;
        double error = errorOf(pencil);
        for (int round = 0; round < 10; ++round)
        {
            for (Value& value : steps)
            {
                bool isBetter = false;
                for (const double factor : {value.step, 1.0 / value.step})
                    for (int tries = 0; tries < 3; ++tries)
                    {
                        Lead other = pencil;
                        other.*value.value = std::clamp(pencil.*value.value * factor, value.low, value.high);
                        const double next = errorOf(other);
                        if (!(next < error))
                            break;
                        error = next;
                        pencil = other;
                        isBetter = true;
                    }
                if (!isBetter)
                    value.step = std::sqrt(value.step);
            }
            // The width that measures as the scan's does.
            const Model model(pencil, drawn);
            double measured = 0.0, pressure;
            for (const Numbers& n : scanned)
                measured += model.at(n.mean, &pressure).width / double(scanned.size());
            drawn *= std::clamp(width / std::max(measured, 1e-3), 0.7, 1.4);
            error = errorOf(pencil);
            if (error < least)
            {
                least = error;
                leastPencil = pencil;
                leastWidth = drawn;
            }
        }
    }
    pencil = leastPencil;
    drawn = leastWidth;
    std::printf("what is left, about 1 for each number that is just visibly off: %.2f\n", least);
    std::printf("line width %.2f mm, the tone varies by %.2f over 5 mm\n", drawn, slow);
    for (const Value& value : values)
        std::printf("%s=%.3g%s", value.name, pencil.*value.value, value.name == std::string("round") ? "\n" : ",");
    {
        const Model model(pencil, drawn);
        std::printf("stroke  touch     width mm     spread        light         dark          alike at the first three\n");
        for (size_t i = 0; i < scanned.size(); ++i)
        {
            double pressure;
            const Numbers &n = scanned[i], m = model.at(n.mean, &pressure);
            std::printf("%4zu    %.2f      %.2f %.2f    %.3f %.3f   %.3f %.3f   %.3f %.3f   %.2f %.2f %.2f / %.2f %.2f %.2f\n",
                        i, pressure, n.width, m.width, n.spread, m.spread, n.light, m.light, n.dark, m.dark, n.alike[0],
                        n.alike[1], n.alike[2], m.alike[0], m.alike[1], m.alike[2]);
        }
    }
    if (count < 4)
        return 0;

    // Pairs of a scanned stroke and a drawn one of the same tone, in a random order.
    const int columns = int(60.0 * ppmm), rows = strips[0].ink.height;
    Picture pairs(columns, 2 * rows * int(strips.size()));
    std::mt19937 random(20261226);
    std::FILE* const key = std::fopen((std::string(words[3]) + ".txt").c_str(), "w");
    const Model model(pencil, drawn);
    for (size_t i = 0; i < strips.size(); ++i)
    {
        Lead one = pencil;
        model.at(scanned[i].mean, &one.touch);
        const Strip made = drawStrip(one, drawn, 60.0, double(i) + 20.0);
        const int skip = std::min(int(kEnds * ppmm), strips[i].ink.width / 4);
        const bool isScanFirst = random() % 2 == 0;
        for (int which = 0; which < 2; ++which)
        {
            const bool isScan = (which == 0) == isScanFirst;
            const Picture& from = isScan ? strips[i].ink : made.ink;
            for (int y = 0; y < rows; ++y)
                for (int x = 0; x < columns && x + (isScan ? 2 * skip : 0) < from.width; ++x)
                    pairs.at(x, int(2 * i + size_t(which)) * rows + y) = 1.0f - from.at(x + (isScan ? skip : 0), y);
        }
        if (key)
            std::fprintf(key, "pair %zu: the scan is %s\n", i + 1, isScanFirst ? "above" : "below");
    }
    if (key)
        std::fclose(key);
    return writePicture(words[3], pairs) ? 0 : 1;
}
