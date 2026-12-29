// Fits curves to straight pieces, and checks how far they are from what those stand for.
#include "core/curve.h"

#include <pxr/base/arch/math.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <vector>

using namespace pxr;
using namespace usdcc_npr;

namespace {

using Points = std::vector<GfVec2d>;

constexpr double kTolerance = 0.1;
int failures = 0;

void check(bool ok, const std::string& what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++failures;
}

std::vector<double> lengthsOf(const Points& points)
{
    std::vector<double> lengths(1, 0.0);
    for (size_t i = 1; i < points.size(); ++i)
        lengths.push_back(lengths.back() + (points[i] - points[i - 1]).GetLength());
    return lengths;
}

SmoothLine smooth(const Points& points, bool closed = false, double tolerance = kTolerance)
{
    return SmoothLine(points, lengthsOf(points), closed, tolerance);
}

GfVec2d at(const Bezier& curve, double t)
{
    if (curve.straight)
        return curve.p[0] + (curve.p[3] - curve.p[0]) * t;
    const double s = 1.0 - t;
    return curve.p[0] * (s * s * s) + curve.p[1] * (3 * s * s * t) + curve.p[2] * (3 * s * t * t) +
           curve.p[3] * (t * t * t);
}

Points sample(const std::vector<Bezier>& pieces)
{
    Points points;
    for (const Bezier& piece : pieces)
        for (int i = points.empty() ? 0 : 1; i <= 40; ++i)
            points.push_back(at(piece, i / 40.0));
    return points;
}

double distanceTo(const Points& line, const GfVec2d& p)
{
    double nearest = INFINITY;
    for (size_t i = 0; i + 1 < line.size(); ++i)
    {
        const GfVec2d along = line[i + 1] - line[i];
        const double square = along.GetLengthSq();
        const double t = square > 0.0 ? std::clamp(GfDot(p - line[i], along) / square, 0.0, 1.0) : 0.0;
        nearest = std::min(nearest, (p - line[i] - along * t).GetLength());
    }
    return nearest;
}

// The furthest that a point of one is from the other.
double furthest(const Points& points, const Points& line)
{
    double largest = 0.0;
    for (const GfVec2d& p : points)
        largest = std::max(largest, distanceTo(line, p));
    return largest;
}

size_t countCurves(const std::vector<Bezier>& pieces)
{
    return size_t(std::count_if(pieces.begin(), pieces.end(), [](const Bezier& b) { return !b.straight; }));
}

// The largest angle between two pieces that follow each other, in degrees.
double largestTurn(const std::vector<Bezier>& pieces, bool closed)
{
    double largest = 0.0;
    for (size_t i = closed ? 0 : 1; i < pieces.size(); ++i)
    {
        const Bezier &a = pieces[(i + pieces.size() - 1) % pieces.size()], &b = pieces[i];
        const GfVec2d in = a.straight ? a.p[3] - a.p[0] : a.p[3] - a.p[2];
        const GfVec2d out = b.straight ? b.p[3] - b.p[0] : b.p[1] - b.p[0];
        const double cross = in[0] * out[1] - in[1] * out[0];
        largest = std::max(largest, std::abs(std::atan2(cross, GfDot(in, out))) * 180.0 / M_PI);
    }
    return largest;
}

// An arc of an ellipse in as few pieces of the same angle as the tolerance allows.
Points ellipse(double a, double b, double from = 0.0, double to = 2.0 * M_PI, GfVec2d center = GfVec2d(300.0))
{
    const double step = 2.0 * std::acos(std::max(1.0 - kTolerance / std::max(a, b), 0.71));
    const int count = std::max(int(std::ceil(std::abs(to - from) / step)), 1);
    Points points;
    for (int i = 0; i <= count; ++i)
    {
        const double angle = from + (to - from) * i / count;
        points.push_back(center + GfVec2d(a * std::cos(angle), b * std::sin(angle)));
    }
    if (std::abs(to - from) > 6.28)
        points.back() = points.front();
    return points;
}

std::string text(double value)
{
    return std::to_string(value);
}

void testCircles()
{
    std::printf("-- circles\n");
    for (const double radius : {1.0, 3.0, 10.0, 50.0, 200.0, 1000.0, 5000.0})
    {
        const Points points = ellipse(radius, radius);
        const SmoothLine line = smooth(points, true);
        const std::vector<Bezier>& pieces = line.pieces();
        double off = 0.0;
        for (const GfVec2d& p : sample(pieces))
            off = std::max(off, std::abs((p - GfVec2d(300.0)).GetLength() - radius));
        check(off <= 0.5 * kTolerance + 1e-6 && countCurves(pieces) == pieces.size() && pieces.size() <= 16 &&
                  (pieces.size() < points.size() - 1) && largestTurn(pieces, true) < 0.1,
              "radius " + text(radius) + ": " + std::to_string(points.size() - 1) + " pieces, now " +
                  std::to_string(pieces.size()) + " curves, " + text(off) + " off, turn " +
                  text(largestTurn(pieces, true)));
    }

    std::printf("-- ellipses\n");
    for (const double b : {100.0, 30.0, 5.0})
    {
        const Points points = ellipse(200.0, b), exact = [&] {
            Points fine;
            for (int i = 0; i <= 4000; ++i)
            {
                const double angle = i * M_PI / 2000.0;
                fine.push_back(GfVec2d(300.0 + 200.0 * std::cos(angle), 300.0 + b * std::sin(angle)));
            }
            return fine;
        }();
        const SmoothLine line = smooth(points, true);
        const double off = furthest(sample(line.pieces()), exact);
        check(off < 0.75 * kTolerance && line.pieces().size() <= (b < 10.0 ? 20 : 4),
              "200 by " + text(b) + ": " + std::to_string(points.size() - 1) + " pieces, now " +
                  std::to_string(line.pieces().size()) + ", " + text(off) + " off");
    }

    // An arc whose ends are cut off somewhere.
    const Points arc = ellipse(80.0, 80.0, 0.3, 2.2);
    double off = 0.0;
    const SmoothLine line = smooth(arc);
    for (const GfVec2d& p : sample(line.pieces()))
        off = std::max(off, std::abs((p - GfVec2d(300.0)).GetLength() - 80.0));
    check(off < 0.05 && line.pieces().size() <= 2, "an arc: " + text(off) + " off");
}

void testCorners()
{
    std::printf("-- what stays straight\n");
    const Points square = {{10, 10}, {50, 10}, {50, 50}, {10, 50}, {10, 10}};
    const std::vector<Bezier> sides = smooth(square, true).pieces();
    check(sides.size() == 4 && countCurves(sides) == 0 && sides[1].p[0] == square[1] && sides[1].p[3] == square[2],
          "a square");
    for (const double size : {0.6, 1.0, 5.0})
        check(countCurves(smooth({{0, 0}, {size, 0}, {size, size}, {0, size}, {0, 0}}, true).pieces()) == 0,
              "a tiny one of " + text(size));
    const auto polygon = [](int count, double radius) {
        Points points;
        for (int i = 0; i <= count; ++i)
            points.push_back(GfVec2d(300.0) + GfVec2d(std::cos(2.0 * M_PI * (i % count) / count),
                                                     std::sin(2.0 * M_PI * (i % count) / count)) * radius);
        return smooth(points, true).pieces();
    };
    check(polygon(6, 1.0).size() == 6 && countCurves(polygon(6, 1.0)) == 0, "a hexagon, though tiny");
    check(polygon(32, 100.0).size() == 32 && countCurves(polygon(32, 100.0)) == 0, "a polygon with 32 sides");
    check(countCurves(polygon(32, 15.0)) == polygon(32, 15.0).size(), "but a small one is a circle");

    const std::vector<Bezier> joined = smooth({{0, 0}, {30, 0.04}, {60, -0.04}, {100, 0}}).pieces();
    check(joined.size() == 1 && joined[0].straight, "a line in parts is one");
    const std::vector<Bezier> back = smooth({{0, 0}, {30, 0}, {10, 0.0}}).pieces();
    check(back.size() == 2 && countCurves(back) == 0, "a line that turns back");

    // As where two pieces overlap that were joined.
    Points folded = ellipse(80.0, 80.0, 0.3, 2.2);
    const GfVec2d ahead = folded[9] - folded[8];
    folded.insert(folded.begin() + 9, {folded[8] + ahead * 0.5, folded[8] + ahead * 0.48});
    const std::vector<Bezier> through = smooth(folded).pieces();
    check(through.size() <= 2 && largestTurn(through, false) < 0.1, "a line that goes back a little does not show it");

    // The side of a small round part, seen from above: it goes into the circle at its bottom.
    Points side = {{100, 100}, {100, 108.4}};
    for (int i = 1; i <= 5; ++i)
        side.push_back({106 - 6 * std::cos(i * 0.3), 108.4 + 2 * std::sin(i * 0.3)});
    const std::vector<Bezier> part = smooth(side).pieces();
    check(part[0].straight && part[0].p[3] == side[1] && countCurves(part) == part.size() - 1, "a side stays straight");

    std::printf("-- a rounded plate\n");
    Points plate;
    const auto corner = [&](double x, double y, double from) {
        const Points arc = ellipse(12.0, 12.0, from, from + 0.5 * M_PI, GfVec2d(x, y));
        plate.insert(plate.end(), arc.begin(), arc.end());
    };
    corner(200, 100, 0.0);
    corner(20, 100, 0.5 * M_PI);
    corner(20, 20, M_PI);
    corner(200, 20, 1.5 * M_PI);
    plate.push_back(plate[0]);
    const std::vector<Bezier> pieces = smooth(plate, true).pieces();
    double bent = 0.0;
    for (const Bezier& piece : pieces)
        if (piece.straight)
        {
            const GfVec2d along = piece.p[3] - piece.p[0];
            bent = std::max(bent, std::min(std::abs(along[0]), std::abs(along[1])));
        }
    check(pieces.size() == 8 && countCurves(pieces) == 4 && bent < 1e-6, "four lines and four curves");
    check(largestTurn(pieces, true) < 0.1, "without a corner: " + text(largestTurn(pieces, true)));

    // A half circle on a line: corners at both of its ends.
    Points dome = ellipse(40.0, 40.0, 0.0, M_PI);
    dome.push_back(dome[0]);
    const std::vector<Bezier> half = smooth(dome, true).pieces();
    check(countCurves(half) == half.size() - 1 && std::abs(largestTurn(half, true) - 90.0) < 1.0, "a dome");
}

void testCuts()
{
    std::printf("-- parts\n");
    const Points points = ellipse(60.0, 60.0, 0.0, 1.5 * M_PI);
    const std::vector<double> lengths = lengthsOf(points);
    const SmoothLine line = smooth(points);
    const double total = lengths.back();
    double gap = 0.0, off = 0.0, uneven = 0.0;
    GfVec2d end = points[0];
    for (double from = 0.0; from < total; from += 7.3)
    {
        const double to = std::min(from + 7.3, total);
        const std::vector<Bezier> part = line.cut(from, to);
        if (part.empty())
            return check(false, "has a part from " + text(from));
        gap = std::max({gap, (part.front().p[0] - end).GetLength(), (line.at(from) - end).GetLength()});
        end = part.back().p[3];
        const Points samples = sample(part);
        for (const GfVec2d& p : samples)
            off = std::max(off, std::abs((p - GfVec2d(300.0)).GetLength() - 60.0));
        uneven = std::max(uneven, std::abs(lengthsOf(samples).back() - (to - from)));
    }
    check(gap < 1e-9 && (end - points.back()).GetLength() < 1e-9, "each starts where the last one ends");
    check(off < 0.05, "they are on the curve: " + text(off) + " off");
    check(uneven < 0.05, "and as long as asked for: " + text(uneven) + " off");

    std::printf("-- lines without much to them\n");
    check(smooth({{5, 5}, {5, 5}}).pieces().empty(), "no length");
    check(smooth({{5, 5}, {5, 5}, {9, 5}, {9, 5}}).pieces().size() == 1, "points twice");
    check(smooth({{5, 5}, {5.01, 5.0}}).pieces().size() == 1, "very short");
}

// Lines that wind, turn sharply and have pieces of any length, with ends that are a bit off.
void testMany()
{
    std::printf("-- made up lines\n");
    std::mt19937 random(5);
    const auto number = [&](double low, double high) { return low + (high - low) * double(random() % 100000) / 1e5; };
    double added = 0.0, lost = 0.0, apart = 0.0;
    size_t before = 0, after = 0;
    bool isGood = true;
    for (int round = 0; round < 3000; ++round)
    {
        Points points = {GfVec2d(0.0)};
        double heading = number(0.0, 6.0);
        const int parts = 1 + int(random() % 5);
        for (int part = 0; part < parts; ++part)
        {
            const double radius = std::pow(10.0, number(-0.5, 3.0)) * (random() % 2 ? 1.0 : -1.0);
            const double fineness = number(0.2, 1.0);
            const int count = 1 + int(random() % 12);
            for (int i = 0; i < count; ++i)
            {
                // Some pieces are much shorter, as where something hides the rest.
                const double size = std::abs(radius);
                double chord = std::min(std::sqrt(8.0 * size * kTolerance * fineness), size);
                if (random() % 5 == 0)
                    chord *= number(0.01, 1.0);
                const double turn = chord / radius;
                heading += 0.5 * turn;
                points.push_back(points.back() + GfVec2d(std::cos(heading), std::sin(heading)) * chord);
                heading += 0.5 * turn;
            }
            const int next = int(random() % 3);
            if (next == 0)
                heading += number(-3.0, 3.0);
            if (next == 1)
                points.push_back(points.back() + GfVec2d(std::cos(heading), std::sin(heading)) * number(0.1, 200.0));
        }
        if (round % 2)
            for (GfVec2d& p : points)
                if (random() % 4 == 0)
                {
                    const double x = number(-0.03, 0.03), y = number(-0.03, 0.03);
                    p += GfVec2d(x, y);
                }
        const bool isClosed = round % 5 == 0;
        if (isClosed)
            points.push_back(points[0]);
        const std::vector<Bezier> pieces = smooth(points, isClosed).pieces();
        if (pieces.empty())
        {
            isGood = false;
            continue;
        }
        for (size_t i = 0; i + 1 < pieces.size(); ++i)
            apart = std::max(apart, (pieces[i].p[3] - pieces[i + 1].p[0]).GetLength());
        isGood = isGood && pieces.front().p[0] == points.front() && pieces.back().p[3] == points.back();
        const Points samples = sample(pieces);
        added = std::max(added, furthest(samples, points));
        lost = std::max(lost, furthest(points, samples));
        before += points.size() - 1;
        after += pieces.size();
    }
    check(isGood && apart == 0.0, "whole, from the first point to the last");
    check(added < 2.0 * kTolerance, "nothing further away than " + text(added));
    check(lost < 2.0 * kTolerance, "no point further away than " + text(lost));
    check(after * 2 < before, std::to_string(before) + " pieces, now " + std::to_string(after));
}

}  // namespace

int main()
{
    testCircles();
    testCorners();
    testCuts();
    testMany();
    std::printf("%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
