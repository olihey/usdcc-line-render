// Rounds lines that stand for curves, and checks that they are where the curves would be: against circles seen
// in perspective, and against shapes that have corners.
#include "core/round.h"
#include "core/stroke.h"

#include <pxr/base/arch/math.h>
#include <pxr/base/gf/vec2d.h>
#include <pxr/base/gf/vec3d.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace pxr;
using namespace usdcc_npr;

namespace {

constexpr double kTolerance = 0.1;

int failures = 0;

void check(bool ok, const std::string& what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++failures;
}

StyleTable table()
{
    StyleTable styles(StyleSettings(), [](const SdfPath&) { return nullptr; });
    styles.add({});
    return styles;
}

// A camera above the origin that looks down at a slant.
GfVec3d seen(const GfVec3d& p)
{
    constexpr double kSlant = 0.9;
    const double distance = 10.0 + std::sin(kSlant) * p[1] - std::cos(kSlant) * p[2];
    const double up = std::cos(kSlant) * p[1] + std::sin(kSlant) * p[2];
    return {300.0 + 2000.0 * p[0] / distance, 300.0 + 2000.0 * up / distance, distance};
}

GfVec2d onScreen(const GfVec3d& p) { return GfVec2d(seen(p)[0], seen(p)[1]); }

GfVec3d inSpace(const StrokePoint& point)
{
    return GfVec3d(point.place[0], point.place[1], point.place[2]) / point.place[3];
}

// An edge between two points with numbers, and the faces beside it.
Segment edge(int a, const GfVec3d& from, int b, const GfVec3d& to, const GfVec3d& left, const GfVec3d& right,
             int group = 0, LineType type = kLineCrease)
{
    Segment s{};
    for (int i = 0; i < 2; ++i)
    {
        const GfVec3d p = i == 0 ? from : to, on = seen(p);
        s.p[i] = GfVec2f(float(on[0]), float(on[1]));
        s.place[i] = GfVec4d(p[0], p[1], p[2], 1.0) / on[2];
    }
    s.point[0] = a;
    s.point[1] = b;
    s.normal[0] = GfVec3f(left);
    s.normal[1] = GfVec3f(right);
    s.group = group;
    s.style = StyleTable::index(type, false);
    return s;
}

const GfVec3d kUp(0, 0, 1);

// The upper rim of something that stands on this polygon, or of a hole of this shape in a flat sheet.
std::vector<Segment> rim(const std::vector<GfVec3d>& points, bool isSheet = false, size_t count = 0)
{
    std::vector<Segment> segments;
    for (size_t i = 0; i < (count > 0 ? count : points.size()); ++i)
    {
        const size_t next = (i + 1) % points.size();
        const GfVec3d along = points[next] - points[i];
        const GfVec3d side = isSheet ? GfVec3d(0.0) : GfVec3d(along[1], -along[0], 0.0).GetNormalized();
        segments.push_back(edge(int(i), points[i], int(next), points[next], kUp, side));
    }
    return segments;
}

std::vector<GfVec3d> polygon(int sides, double radius = 1.0)
{
    std::vector<GfVec3d> points;
    for (int i = 0; i < sides; ++i)
        points.push_back(GfVec3d(std::cos(2.0 * M_PI * i / sides), std::sin(2.0 * M_PI * i / sides), 0.0) * radius);
    return points;
}

Strokes roundOff(const std::vector<Segment>& segments, Strokes* before = nullptr)
{
    Strokes strokes;
    joinSegments(segments, table(), &strokes);
    if (before)
        *before = strokes;
    roundLines(kTolerance, &strokes);
    return strokes;
}

// How far the points and the middles between them are from a circle about the origin, on screen.
double offCircle(const Strokes& strokes, const Stroke& stroke, double radius = 1.0)
{
    double most = 0.0;
    const auto add = [&](const GfVec2d& p) {
        double least = 1e9;
        for (int i = 0; i < 7200; ++i)
        {
            const double angle = 2.0 * M_PI * i / 7200;
            const GfVec3d on(radius * std::cos(angle), radius * std::sin(angle), 0.0);
            least = std::min(least, (onScreen(on) - p).GetLength());
        }
        most = std::max(most, least);
    };
    for (size_t i = stroke.begin; i + 1 < stroke.end; ++i)
    {
        add(GfVec2d(strokes.points[i].p));
        add(GfVec2d(strokes.points[i].p + strokes.points[i + 1].p) * 0.5);
    }
    return most;
}

bool isSame(const Strokes& a, const Strokes& b)
{
    return a.points.size() == b.points.size() && a.strokes.size() == b.strokes.size() &&
           std::equal(a.points.begin(), a.points.end(), b.points.begin(),
                      [](const StrokePoint& x, const StrokePoint& y) { return x.p == y.p && x.place == y.place; });
}

void testRims()
{
    std::printf("-- rims\n");
    for (const int sides : {13, 16, 24, 48})
        for (const bool isSheet : {false, true})
        {
            const std::string name = std::to_string(sides) + (isSheet ? " sides in a flat sheet" : " sides");
            Strokes before;
            const Strokes after = roundOff(rim(polygon(sides), isSheet), &before);
            const double off = offCircle(after, after.strokes[0]), was = offCircle(before, before.strokes[0]);
            check(after.strokes.size() == 1 && after.strokes[0].closed, name + " stay one closed line");
            check(off <= 1.5 * kTolerance, "it is a circle: " + std::to_string(off) + " pixels off, was " +
                                               std::to_string(was));
            bool isKept = true, isOrdered = true, isPlaced = true;
            for (const StrokePoint& p : before.points)
                isKept = isKept && std::any_of(after.points.begin(), after.points.end(),
                                               [&](const StrokePoint& q) { return p.p == q.p; });
            for (size_t i = 0; i < after.points.size(); ++i)
            {
                const StrokePoint& p = after.points[i];
                isPlaced = isPlaced && (onScreen(inSpace(p)) - GfVec2d(p.p)).GetLength() < 0.01;
                if (i > 0)
                    isOrdered = isOrdered && std::abs(p.distance - after.points[i - 1].distance -
                                                      (p.p - after.points[i - 1].p).GetLength()) < 1e-2;
            }
            check(isKept, "the points it had are where they were");
            check(isPlaced, "each point is on screen where it is in space");
            check(isOrdered, "the distances along it add up");
        }

    // Only a part of a rim can be seen.
    const Strokes part = roundOff(rim(polygon(16), false, 6));
    check(!part.strokes[0].closed && offCircle(part, part.strokes[0]) <= 1.5 * kTolerance, "a part of a rim is round");

    // Of a wall that is open at the rim, with a face on one side only, and not always on the same one. And
    // something hides all of it but one side and a tenth of the next one.
    std::vector<Segment> open = rim(polygon(16), false, 2);
    for (size_t i = 0; i < 2; ++i)
    {
        open[i].normal[i] = open[i].normal[1];
        open[i].normal[1 - i] = GfVec3f(0.0f);
    }
    const std::vector<GfVec3d> points = polygon(16);
    const GfVec3d hidden = points[1] + (points[2] - points[1]) * 0.1;
    open[1] = edge(1, points[1], -1, hidden, GfVec3d(open[1].normal[0]), GfVec3d(open[1].normal[1]));
    Strokes before;
    const Strokes little = roundOff(open, &before);
    const double off = offCircle(little, little.strokes[0]), was = offCircle(before, before.strokes[0]);
    // It ends where it did, which is inside the circle.
    check(off < 0.3 * was, "so is one that is hidden after a little more than a side: " + std::to_string(off) +
                                      " pixels off, was " + std::to_string(was));
}

void testOutlines()
{
    std::printf("-- outlines\n");
    // The outline of a ball goes from edge to edge of its mesh, a little inside the circle and then outside.
    constexpr int kSides = 40;
    std::vector<GfVec3d> points = polygon(kSides);
    for (int i = 0; i < kSides; ++i)
        points[size_t(i)] *= i % 2 == 0 ? 1.0015 : 0.9985;
    std::vector<Segment> segments = rim(points);
    for (int i = 0; i < kSides; ++i)
    {
        const GfVec3d out = (points[size_t(i)] + points[size_t((i + 1) % kSides)]).GetNormalized();
        segments[size_t(i)].normal[0] = GfVec3f((out + kUp * 0.1).GetNormalized());
        segments[size_t(i)].normal[1] = GfVec3f((out - kUp * 0.1).GetNormalized());
        segments[size_t(i)].style = StyleTable::index(kLineOutline, false);
    }
    Strokes before;
    const Strokes after = roundOff(segments, &before);
    const auto sharpest = [](const Strokes& strokes) {
        double most = 0.0;
        for (size_t i = 1; i + 1 < strokes.points.size(); ++i)
        {
            const GfVec2d in(strokes.points[i].p - strokes.points[i - 1].p);
            const GfVec2d out(strokes.points[i + 1].p - strokes.points[i].p);
            most = std::max(most, std::abs(std::atan2(in[0] * out[1] - in[1] * out[0], GfDot(in, out))));
        }
        return most * 180.0 / M_PI;
    };
    check(after.strokes[0].closed && offCircle(after, after.strokes[0]) < 0.4,
          "stays where it is: " + std::to_string(offCircle(after, after.strokes[0])) + " pixels off");
    check(sharpest(after) < 0.6 * sharpest(before), "bends evenly: turns by " + std::to_string(sharpest(after)) +
                                                       " degrees at most, was " + std::to_string(sharpest(before)));

    // Over a fold it goes back a little after every step, which is no bend.
    std::vector<GfVec3d> folded;
    for (int i = 0; i <= 60; ++i)
    {
        const double angle = 0.02 * (i / 2 * 3 - (i % 2 == 0 ? 0 : 1));
        folded.push_back(GfVec3d(std::cos(angle), std::sin(angle), 0.0));
    }
    std::vector<Segment> steps;
    for (size_t i = 0; i + 1 < folded.size(); ++i)
    {
        const GfVec3d out = folded[i].GetNormalized();
        steps.push_back(edge(int(i), folded[i], int(i) + 1, folded[i + 1], (out + kUp * 0.1).GetNormalized(),
                             (out - kUp * 0.1).GetNormalized()));
        steps.back().style = StyleTable::index(kLineOutline, false);
    }
    const Strokes fold = roundOff(steps, &before);
    check(before.strokes.size() == 1 && isSame(before, fold), "one that doubles back over a fold stays as it is");

    // What is smooth already is not touched.
    const Strokes fine = roundOff(rim(polygon(400)), &before);
    check(isSame(before, fine), "a line that is as smooth stays as it is");
}

void testCorners()
{
    std::printf("-- corners\n");
    for (const int sides : {3, 4, 6, 8})
        for (const bool isSheet : {false, true})
        {
            Strokes before;
            const Strokes after = roundOff(rim(polygon(sides), isSheet), &before);
            check(isSame(before, after), std::to_string(sides) + (isSheet ? " sides in a flat sheet" : " sides") +
                                             " keep their corners");
        }

    // A plate with round corners: the straight sides stay so.
    std::vector<GfVec3d> plate;
    for (int corner = 0; corner < 4; ++corner)
        for (int i = 0; i <= 4; ++i)
        {
            const double angle = 0.5 * M_PI * (corner + i / 4.0);
            const GfVec3d middle(corner == 0 || corner == 3 ? 1.5 : -1.5, corner < 2 ? 0.8 : -0.8, 0.0);
            plate.push_back(middle + GfVec3d(std::cos(angle), std::sin(angle), 0.0) * 0.3);
        }
    const Strokes round = roundOff(rim(plate));
    double most = 0.0;
    size_t bent = 0;
    for (const StrokePoint& point : round.points)
    {
        const GfVec3d p = inSpace(point);
        const GfVec3d out(std::max(std::abs(p[0]) - 1.5, 0.0), std::max(std::abs(p[1]) - 0.8, 0.0), 0.0);
        most = std::max(most, std::abs(out.GetLength() - 0.3));
        bent += out[0] > 1e-6 && out[1] > 1e-6;
    }
    check(most < 0.002 && bent > 12, "round corners between straight sides: " + std::to_string(most) + " off");

    // One in curved glass: its sides bend a little too, which does not make the line leave them before a corner.
    std::vector<GfVec3d> window;
    for (const double x : {-1.5, -0.5, 0.5, 1.5})
        window.push_back(GfVec3d(x, -0.8 - 0.035 * (2.25 - x * x), 0.0));
    for (const double x : {1.9, 2.1})
        window.push_back(GfVec3d(x, x < 2.0 ? -0.6 : -0.25, 0.0));
    for (const double x : {2.1, -2.1})
        window.push_back(GfVec3d(x, 0.8, 0.0));
    for (const double x : {-2.1, -1.9})
        window.push_back(GfVec3d(x, x > -2.0 ? -0.6 : -0.25, 0.0));
    const Strokes glass = roundOff(rim(window));
    double lowest = 0.0;
    for (const StrokePoint& point : glass.points)
        if (const GfVec3d p = inSpace(point); std::abs(p[0]) > 0.5 && std::abs(p[0]) < 1.9)
            lowest = std::max(lowest, -0.8 - 0.035 * (2.25 - p[0] * p[0]) - p[1]);
    check(lowest < 0.02, "no bulge where a bent side meets a corner: " + std::to_string(lowest) + " out");

    // Lines that say nothing about the faces beside them stay as they are.
    std::vector<Segment> bare = rim(polygon(16));
    for (Segment& s : bare)
    {
        s.normal[0] = s.normal[1] = GfVec3f(0.0f);
        s.place[0] = s.place[1] = GfVec4d(0.0);
    }
    Strokes before;
    const Strokes after = roundOff(bare, &before);
    check(isSame(before, after), "what is known from the screen only stays");
}

void testEnds()
{
    std::printf("-- ends\n");
    // The front of a cylinder with its straight outlines. They end at the rim where it is widest on screen.
    constexpr int kSides = 16;
    const std::vector<GfVec3d> points = polygon(kSides);
    std::vector<Segment> segments = rim(points);
    int right = 0, left = 0;
    for (int i = 0; i < kSides; ++i)
    {
        right = onScreen(points[size_t(i)])[0] > onScreen(points[size_t(right)])[0] ? i : right;
        left = onScreen(points[size_t(i)])[0] < onScreen(points[size_t(left)])[0] ? i : left;
    }
    for (const int at : {left, right})
    {
        const GfVec3d& p = points[size_t(at)];
        const auto sideOf = [&](double angle) { return GfVec3d(std::cos(angle), std::sin(angle), 0.0); };
        const double angle = 2.0 * M_PI * at / kSides, half = M_PI / kSides;
        segments.push_back(
            edge(at, p, 100 + at, p - kUp, sideOf(angle - half), sideOf(angle + half), 0, kLineOutline));
    }
    const Strokes cylinder = roundOff(segments);
    size_t outlines = 0;
    for (const Stroke& stroke : cylinder.strokes)
        if (stroke.style == StyleTable::index(kLineOutline, false))
        {
            ++outlines;
            // The end at the rim, and how far the circle is beyond a line along the outline through it.
            const bool atStart = std::abs(inSpace(cylinder.points[stroke.begin])[2]) < 0.5;
            const GfVec2d end(cylinder.points[atStart ? stroke.begin : stroke.end - 1].p);
            const GfVec2d along = GfVec2d(cylinder.points[atStart ? stroke.end - 1 : stroke.begin].p) - end;
            GfVec2d out = GfVec2d(-along[1], along[0]).GetNormalized();
            out *= GfDot(out, end - onScreen(GfVec3d(0.0))) < 0.0 ? -1.0 : 1.0;
            double beyond = -1e9;
            for (int i = 0; i < 7200; ++i)
                beyond = std::max(
                    beyond, GfDot(onScreen({std::cos(M_PI * i / 3600), std::sin(M_PI * i / 3600), 0.0}) - end, out));
            check(std::abs(beyond) < kTolerance,
                  "an outline touches the round rim: " + std::to_string(beyond) + " off");
        }
    check(outlines == 2, "has two outlines");

    // Lines that go behind the disc, or that are seen through a hole, end at the curve and not at the polygon.
    const GfVec3d middle = (points[12] + points[13]) * 0.5;
    for (const bool isInside : {false, true})
    {
        std::vector<Segment> crossed = rim(points);
        const GfVec3d other = middle * (isInside ? 0.3 : 1.8);
        crossed.push_back(edge(-1, middle, -1, other, kUp, GfVec3d(1, 0, 0), 1, kLineBorder));
        const Strokes strokes = roundOff(crossed);
        const GfVec2d expected = onScreen(middle.GetNormalized());
        double off = 1e9;
        for (const Stroke& stroke : strokes.strokes)
            if (!stroke.closed)
                for (const size_t i : {stroke.begin, stroke.end - 1})
                    off = std::min(off, (GfVec2d(strokes.points[i].p) - expected).GetLength());
        const double was = (onScreen(middle) - expected).GetLength();
        check(off < kTolerance && was > 1.0,
              std::string("a line ") + (isInside ? "seen through a hole" : "behind a disc") +
                  " ends at the curve: " + std::to_string(off) + " pixels off, was " + std::to_string(was));
    }
}

}  // namespace

int main()
{
    testRims();
    testOutlines();
    testCorners();
    testEnds();
    std::printf("%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
