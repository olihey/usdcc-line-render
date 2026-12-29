#include "core/ribbon.h"

#include <algorithm>
#include <cmath>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Pixels between two samples of a line, and radians that it may turn between them, at most.
constexpr double kStep = 3.0;
constexpr double kMostTurn = 0.15;
// Where a line turns by more radians than this at one place the border has a corner there: two ribbons that
// overlap in a circle.
constexpr double kCorner = 0.3;
// A border that is as close to the line as this, in pixels, is a point.
constexpr double kNothing = 0.01;

struct Sample
{
    GfVec2d p, along;  // `along` has a length of 1
    double distance, half;  // half the width
};

GfVec2d leftOf(const GfVec2d& along) { return GfVec2d(-along[1], along[0]); }

double turnBetween(const GfVec2d& a, const GfVec2d& b)
{
    return std::abs(std::atan2(a[0] * b[1] - a[1] * b[0], GfDot(a, b)));
}

GfVec2d evaluate(const Bezier& curve, double t)
{
    if (curve.straight)
        return curve.p[0] + (curve.p[3] - curve.p[0]) * t;
    const double s = 1.0 - t;
    return curve.p[0] * (s * s * s) + curve.p[1] * (3.0 * s * s * t) + curve.p[2] * (3.0 * s * t * t) +
           curve.p[3] * (t * t * t);
}

GfVec2d directionOf(const Bezier& curve, double t)
{
    if (!curve.straight)
    {
        const double s = 1.0 - t;
        const GfVec2d along = (curve.p[1] - curve.p[0]) * (s * s) + (curve.p[2] - curve.p[1]) * (2.0 * s * t) +
                              (curve.p[3] - curve.p[2]) * (t * t);
        if (along.GetLength() > 1e-9)
            return along.GetNormalized();
    }
    return (curve.p[3] - curve.p[0]).GetNormalized();
}

Bezier straightLine(const GfVec2d& a, const GfVec2d& b)
{
    return {{a, a + (b - a) / 3.0, b - (b - a) / 3.0, b}, true};
}

// Half a circle from the left of a line's end to its right, or for a start the other way round.
void addCap(const GfVec2d& center, const GfVec2d& outward, const GfVec2d& from, bool isFlat,
            std::vector<Bezier>* border)
{
    const GfVec2d to = -from;
    if (from.GetLength() < kNothing)
        return;
    if (isFlat)
        return border->push_back(straightLine(center + from, center + to));
    constexpr double kArc = 0.5522847498307936;  // of a quarter of a circle
    const GfVec2d tip = outward * from.GetLength();
    border->push_back({{center + from, center + from + tip * kArc, center + tip + from * kArc, center + tip}, false});
    border->push_back({{center + tip, center + tip + to * kArc, center + to + tip * kArc, center + to}, false});
}

void addSide(const std::vector<Sample>& samples, size_t first, size_t last, double side, double tolerance,
             std::vector<Bezier>* border)
{
    std::vector<GfVec2d> points;
    std::vector<double> distances;
    const size_t count = last - first + 1;
    for (size_t i = 0; i < count; ++i)
    {
        const Sample& sample = samples[side > 0.0 ? first + i : last - i];
        const GfVec2d p = sample.p + leftOf(sample.along) * (side * sample.half);
        distances.push_back(points.empty() ? 0.0 : distances.back() + (p - points.back()).GetLength());
        points.push_back(p);
    }
    const SmoothLine smooth(std::move(points), std::move(distances), false, tolerance);
    border->insert(border->end(), smooth.pieces().begin(), smooth.pieces().end());
}

// Closes what the curves leave open by rounding.
void closeUp(std::vector<Bezier>* border)
{
    for (size_t i = 0; i < border->size(); ++i)
    {
        Bezier& next = (*border)[(i + 1) % border->size()];
        next.p[0] = (*border)[i].p[3];
    }
}

}  // namespace

std::vector<std::vector<Bezier>> findRibbon(const std::vector<Bezier>& line, const std::vector<WidthAt>& widths,
                                            bool flatStart, bool flatEnd, double tolerance)
{
    std::vector<std::vector<Bezier>> ribbon;
    if (line.empty() || widths.empty())
        return ribbon;

    // Two samples lie at each place where two pieces meet.
    std::vector<Sample> samples;
    for (const Bezier& piece : line)
    {
        double length = 0.0, turn = 0.0;
        constexpr int kParts = 8;
        for (int i = 0; i < kParts && !piece.straight; ++i)
            turn += turnBetween(directionOf(piece, double(i) / kParts), directionOf(piece, double(i + 1) / kParts));
        for (int i = 0; i < kParts; ++i)
            length += (evaluate(piece, double(i + 1) / kParts) - evaluate(piece, double(i) / kParts)).GetLength();
        const int count = std::max({int(std::ceil(length / kStep)), int(std::ceil(turn / kMostTurn)), 1});
        for (int i = 0; i <= count; ++i)
        {
            Sample sample;
            sample.p = evaluate(piece, double(i) / count);
            sample.along = directionOf(piece, double(i) / count);
            sample.distance =
                samples.empty() ? 0.0 : samples.back().distance + (sample.p - samples.back().p).GetLength();
            samples.push_back(sample);
        }
    }

    // Their widths. A curve is a little longer than the straight pieces that the widths are of.
    const double full = samples.back().distance, first = widths.front().distance;
    const double scale = full > 0.0 ? (widths.back().distance - first) / full : 0.0;
    size_t next = 1;
    for (Sample& sample : samples)
    {
        const double at = first + sample.distance * scale;
        while (next + 1 < widths.size() && widths[next].distance < at)
            ++next;
        const WidthAt &a = widths[std::min(next, widths.size()) - 1], &b = widths[std::min(next, widths.size() - 1)];
        const double length = b.distance - a.distance;
        const double t = length > 0.0 ? std::clamp((at - a.distance) / length, 0.0, 1.0) : 1.0;
        sample.half = 0.5 * (a.width + (b.width - a.width) * t);
    }

    size_t begin = 0;
    for (size_t i = 1; i <= samples.size(); ++i)
    {
        bool ends = i == samples.size();
        if (!ends)
        {
            const Sample &a = samples[i - 1], &b = samples[i];
            const double turn = turnBetween(a.along, b.along), length = b.distance - a.distance;
            // Within a bend that is tighter than the line is wide the border would run backwards.
            const bool isTight = length > 0.0 && turn * std::max(a.half, b.half) > 0.8 * length;
            ends = (length <= 0.0 && turn > kCorner) || isTight;
        }
        if (!ends)
            continue;
        const size_t last = i - 1;
        const auto cap = [&](size_t at, double way, bool isFlat, std::vector<Bezier>* border) {
            addCap(samples[at].p, samples[at].along * way, leftOf(samples[at].along) * (way * samples[at].half), isFlat,
                   border);
        };
        std::vector<Bezier> border;
        if (last > begin)
            addSide(samples, begin, last, 1.0, tolerance, &border);
        cap(last, 1.0, flatEnd && i == samples.size(), &border);
        if (last > begin)
            addSide(samples, begin, last, -1.0, tolerance, &border);
        cap(begin, -1.0, flatStart && begin == 0, &border);
        if (!border.empty())
        {
            closeUp(&border);
            ribbon.push_back(std::move(border));
        }
        // In a tight bend the round ends cover what lies between two ribbons.
        begin = i;
    }
    return ribbon;
}

}  // namespace usdcc_npr
