// Lines drawn by hand, without Hydra: where they end, how wide they are, and that they keep their shape
// when the view changes.
#include "core/hand.h"
#include "core/overlap.h"
#include "core/rasterizer.h"
#include "core/ribbon.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace pxr;
using namespace usdcc_npr;

namespace {

int failures = 0;

void check(bool ok, const std::string& what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++failures;
}

bool isNear(double a, double b, double tolerance = 0.02) { return std::abs(a - b) <= tolerance; }

const int kCrease = StyleTable::index(kLineCrease, false);
const int kOutline = StyleTable::index(kLineOutline, false);

StyleTable table(const LineStyle& line, float outlineWidth = 0.0f)
{
    StyleSettings settings;
    settings.line = line;
    if (outlineWidth > 0.0f)
    {
        // A plain one.
        StyleEdits& outline = settings.types[size_t(kLineOutline)];
        outline.width = outlineWidth;
        outline.taper = outline.gap = outline.extend = outline.wobble = outline.pressure = 0.0f;
    }
    StyleTable styles(settings, [](const SdfPath&) { return nullptr; });
    styles.add({});
    return styles;
}

LineStyle wide(float width)
{
    LineStyle style;
    style.width = width;
    return style;
}

// Seen straight from the front, with a pixel for each unit. `z` counts towards the camera.
StrokePoint point(double x, double y, double z = 0.0, int prim = 1)
{
    return {GfVec2f(float(x), float(y)), float(0.5 - z / 1000.0), 0.0f, 0.0f, prim, 0, 0, GfVec4d(x, y, z, 1.0)};
}

void add(const std::vector<StrokePoint>& points, StrokeEnd first, StrokeEnd last, Strokes* strokes,
         int style = kCrease, bool isClosed = false)
{
    Stroke stroke{strokes->points.size(), 0, style, strokes->strokes.size(), isClosed, false, false, {first, last}};
    float distance = 0.0f;
    for (size_t i = 0; i < points.size(); ++i)
    {
        StrokePoint p = points[i];
        if (i > 0)
            distance += (p.p - points[i - 1].p).GetLength();
        p.distance = distance;
        p.width = 1.0f;
        strokes->points.push_back(p);
    }
    stroke.end = strokes->points.size();
    strokes->strokes.push_back(stroke);
}

// The strokes of one style.
std::vector<std::vector<StrokePoint>> linesOf(const Strokes& strokes, int style = kCrease)
{
    std::vector<std::vector<StrokePoint>> lines;
    for (const Stroke& stroke : strokes.strokes)
        if (stroke.style == style)
            lines.emplace_back(strokes.points.begin() + std::ptrdiff_t(stroke.begin),
                               strokes.points.begin() + std::ptrdiff_t(stroke.end));
    return lines;
}

double widthAt(const std::vector<StrokePoint>& line, double distance)
{
    for (size_t i = 0; i + 1 < line.size(); ++i)
        if (distance <= line[i + 1].distance)
        {
            const double t = (distance - line[i].distance) / std::max(line[i + 1].distance - line[i].distance, 1e-6f);
            return line[i].width + (line[i + 1].width - line[i].width) * t;
        }
    return line.back().width;
}

// A line of 100 pixels with another one at each end that touches it there.
Strokes betweenCorners(const LineStyle& style)
{
    Strokes strokes;
    add({point(0, 0), point(100, 0)}, kEndPoint, kEndPoint, &strokes);
    add({point(0, -50), point(0, 0), point(0, 50)}, kEndCut, kEndCut, &strokes, kOutline);
    add({point(100, -50), point(100, 0), point(100, 50)}, kEndCut, kEndCut, &strokes, kOutline);
    drawByHand(table(style, 2.0f), 1.0, 0.0, &strokes);
    return strokes;
}

void testEnds()
{
    std::printf("-- tapers\n");
    LineStyle style = wide(4.0f);
    style.taper = 5.0f;
    std::vector<StrokePoint> line = linesOf(betweenCorners(style)).at(0);
    check(isNear(widthAt(line, 0), 0) && isNear(widthAt(line, 100), 0), "a line runs out at both ends");
    check(isNear(widthAt(line, 20), 4) && isNear(widthAt(line, 50), 4), "and is full 5 widths from them");
    check(isNear(widthAt(line, 10), 3, 0.05), "it gets wide quickly");
    style.tip = 0.5f;
    line = linesOf(betweenCorners(style)).at(0);
    check(isNear(widthAt(line, 0), 2) && isNear(widthAt(line, 50), 4), "a tip has a width");
    style.taper = 50.0f;
    line = linesOf(betweenCorners(style)).at(0);
    check(isNear(widthAt(line, 50), 4), "a short line is full in its middle");

    std::printf("-- further than its end\n");
    style = wide(2.0f);
    style.extend = 5.0f;
    line = linesOf(betweenCorners(style)).at(0);
    const float over[2] = {-line.front().p[0], line.back().p[0] - 100.0f};
    check(over[0] > 3.0f && over[1] > 3.0f && over[0] < 17.0f && over[1] < 17.0f, "a line goes past a corner");
    check(over[0] != over[1], "not as far at each end");
    check(isNear(line.front().p[1], 0) && isNear(line.back().p[1], 0), "and straight on");
    style.extend = -5.0f;
    line = linesOf(betweenCorners(style)).at(0);
    check(line.front().p[0] > 3.0f && line.back().p[0] < 97.0f, "or stops before it");
    style.extend = 1000.0f;
    line = linesOf(betweenCorners(style)).at(0);
    check(line.front().p[0] >= -25.01f && line.back().p[0] <= 125.01f, "by no more than a quarter of its length");

    std::printf("-- behind another line\n");
    style = wide(2.0f);
    style.gap = 3.0f;
    style.taper = 5.0f;
    style.extend = 5.0f;
    const auto behind = [&](StrokeEnd end, double z) {
        Strokes strokes;
        add({point(0, 0), point(100, 0)}, kEndCut, end, &strokes);
        add({point(100, -50, z, 2), point(100, 50, z, 2)}, kEndCut, kEndCut, &strokes, kOutline);
        drawByHand(table(style, 4.0f), 1.0, 0.0, &strokes);
        return linesOf(strokes).at(0);
    };
    line = behind(kEndHidden, 20.0);
    // Three widths, half of the other line, and the round end.
    check(isNear(line.back().p[0], 100.0 - 6.0 - 2.0 - 1.0), "a line leaves a gap: " + std::to_string(line.back().p[0]));
    check(isNear(line.back().width, 2.0) && isNear(line.front().width, 2.0), "and is full there, as at a cut");
    check(line.front().p[0] == 0.0f, "a cut stays where it is");
    line = behind(kEndPoint, 20.0);
    check(isNear(line.back().p[0], 91.0), "also when a whole edge is hidden");
    line = behind(kEndPoint, 0.0);
    check(line.back().p[0] > 103.0f && isNear(line.back().width, 0), "but not where the lines meet");
    Strokes alone;
    add({point(0, 0), point(100, 0)}, kEndCut, kEndHidden, &alone);
    drawByHand(table(style), 1.0, 0.0, &alone);
    line = linesOf(alone).at(0);
    check(isNear(line.back().p[0], 100) && isNear(line.back().width, 0), "a fold that ends runs out");
}

void testStrokes()
{
    std::printf("-- corners\n");
    LineStyle style = wide(2.0f);
    style.breakAngle = 60.0f;
    const std::vector<StrokePoint> square = {point(0, 0), point(80, 0), point(80, 80), point(0, 80), point(0, 0)};
    const auto draw = [&](const std::vector<StrokePoint>& points, bool isClosed) {
        Strokes strokes;
        add(points, kEndPoint, kEndPoint, &strokes, kCrease, isClosed);
        drawByHand(table(style), 1.0, 0.0, &strokes);
        return strokes;
    };
    Strokes strokes = draw(square, true);
    check(strokes.strokes.size() == 4, "a square is four strokes");
    bool isWhole = true;
    for (const Stroke& stroke : strokes.strokes)
        isWhole = isWhole && !stroke.closed && isNear(strokes.points[stroke.end - 1].distance, 80);
    check(isWhole, "each from corner to corner");
    std::vector<StrokePoint> moved(square.begin() + 1, square.end());
    moved[2] = point(40, 80);
    moved[3] = point(0, 80);
    moved.push_back(point(0, 0));
    moved.push_back(point(80, 0));
    check(draw(moved, true).strokes.size() == 4, "wherever it starts");
    std::vector<StrokePoint> circle;
    for (int i = 0; i <= 64; ++i)
        circle.push_back(point(30.0 * std::cos(i * M_PI / 32), 30.0 * std::sin(i * M_PI / 32)));
    strokes = draw(circle, true);
    check(strokes.strokes.size() == 1 && strokes.strokes[0].closed, "a circle stays whole");
    check(draw({point(0, 0), point(40, 0), point(43, 0.5), point(43, 3), point(43, 40)}, false).strokes.size() == 2,
          "a corner that is cut off is one corner");
    style.breakAngle = 180.0f;
    style.flatEnds = true;
    strokes = draw(square, true);
    check(strokes.strokes.size() == 1 && strokes.strokes[0].closed, "without the angle nothing breaks");

    std::printf("-- copies\n");
    style = wide(2.0f);
    style.copies = 3;
    style.wobble = 1.0f;
    strokes = draw({point(0, 0), point(100, 0)}, false);
    check(strokes.strokes.size() == 3, "three strokes for one line");
    check(strokes.points[5].p != strokes.points[strokes.strokes[1].begin + 5].p, "no two the same");
    check(strokes.strokes[0].line != strokes.strokes[1].line, "and each a line of its own");

    std::printf("-- a flat nib\n");
    style = wide(4.0f);
    style.nibAngle = 0.0f;
    style.nibContrast = 0.75f;
    const std::vector<StrokePoint> across = linesOf(draw({point(0, 0), point(50, 0)}, false)).at(0);
    const std::vector<StrokePoint> down = linesOf(draw({point(0, 0), point(0, 50)}, false)).at(0);
    check(isNear(widthAt(across, 25), 1) && isNear(widthAt(down, 25), 4), "thin along its edge, wide across it");

    std::printf("-- plain lines\n");
    style = wide(2.0f);
    style.wobble = 1.0f;
    Strokes both;
    add({point(0, 0), point(100, 0)}, kEndPoint, kEndPoint, &both);
    add({point(0, 9), point(100, 9)}, kEndPoint, kEndPoint, &both, kOutline);
    drawByHand(table(style, 2.0f), 1.0, 0.0, &both);
    const std::vector<StrokePoint> plain = linesOf(both, kOutline).at(0);
    check(plain.size() == 2 && plain[1].p == GfVec2f(100, 9), "beside lines by hand stay as they are");
}

// How far each point of a line is from where it was, by its place.
std::vector<std::pair<double, GfVec2f>> shifts(const std::vector<StrokePoint>& line)
{
    std::vector<std::pair<double, GfVec2f>> found;
    for (const StrokePoint& p : line)
        found.push_back({p.place[0] / p.place[3], p.p - GfVec2f(float(p.place[0]), float(p.place[1]))});
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return found;
}

GfVec2f shiftAt(const std::vector<std::pair<double, GfVec2f>>& line, double x)
{
    for (size_t i = 0; i + 1 < line.size(); ++i)
        if (x >= line[i].first && x <= line[i + 1].first && line[i + 1].first > line[i].first)
        {
            const float t = float((x - line[i].first) / (line[i + 1].first - line[i].first));
            return line[i].second + (line[i + 1].second - line[i].second) * t;
        }
    return GfVec2f(1e6f);
}

void testWobble()
{
    std::printf("-- wobble\n");
    LineStyle style = wide(2.0f);
    style.wobble = 3.0f;
    style.wobbleLength = 30.0f;
    const auto draw = [&](const std::vector<StrokePoint>& points) {
        Strokes strokes;
        add(points, kEndPoint, kEndPoint, &strokes);
        drawByHand(table(style), 1.0, 0.0, &strokes);
        return linesOf(strokes).at(0);
    };
    const auto whole = shifts(draw({point(0, 0), point(400, 0)}));
    float most = 0.0f, step = 0.0f;
    for (size_t i = 0; i < whole.size(); ++i)
    {
        most = std::max({most, std::abs(whole[i].second[0]), std::abs(whole[i].second[1])});
        if (i > 0)
            step = std::max(step, (whole[i].second - whole[i - 1].second).GetLength());
    }
    check(most > 1.0f && most <= 6.0f, "strays, and no further than it may: " + std::to_string(most));
    // A wave of 60 pixels that is 6 high rises by this much in the 3.75 pixels between two points.
    constexpr float kSteepest = 2.4f;
    check(step < kSteepest, "without corners: " + std::to_string(step));

    // What a point does must not depend on what else there is of its line.
    const auto isSame = [&](const std::vector<StrokePoint>& line, double from, double to) {
        const auto part = shifts(line);
        float worst = 0.0f;
        for (double x = from; x <= to; x += 5.0)
            worst = std::max(worst, (shiftAt(part, x) - shiftAt(whole, x)).GetLength());
        std::printf("     at most %.4f off\n", double(worst));
        return worst < 0.15f;
    };
    check(isSame(draw({point(130, 0), point(400, 0)}), 135, 395), "the same when a part is hidden");
    check(isSame(draw({point(400, 0), point(0, 0)}), 5, 395), "and drawn the other way round");
    check(isSame(draw({point(0, 0), point(71, 0), point(233, 0), point(400, 0)}), 5, 395), "and in more pieces");

    // Closer and closer: the wobble keeps its size on screen, so it must change, but never at once.
    float jump = 0.0f;
    GfVec2f last(0.0f);
    for (int i = 0; i <= 400; ++i)
    {
        const double zoom = std::exp2(i / 100.0);
        std::vector<StrokePoint> line;
        for (const double x : {0.0, 100.0, 400.0})
        {
            line.push_back(point(x, 0.0));
            line.back().p *= float(zoom);
        }
        Strokes strokes;
        add(line, kEndPoint, kEndPoint, &strokes);
        drawByHand(table(style), 1.0 / zoom, 0.0, &strokes);
        for (const StrokePoint& p : strokes.points)
            if (p.place[0] == 100.0)
            {
                const GfVec2f shift = p.p - GfVec2f(float(100.0 * zoom), 0.0f);
                if (i > 0)
                    jump = std::max(jump, (shift - last).GetLength());
                last = shift;
            }
    }
    check(jump > 0.0f && jump < 0.5f, "a zoom never makes it jump: " + std::to_string(jump));

    const GfVec2f before = shiftAt(whole, 200);
    style.seed = 1;
    check((shiftAt(shifts(draw({point(0, 0), point(400, 0)})), 200) - before).GetLength() > 0.05f,
          "another seed gives another one");
    style.seed = 0;

    std::printf("-- from one object to the next\n");
    Strokes strokes;
    add({point(0, 0, 0, 1), point(200, 0, 0, 1)}, kEndPoint, kEndPoint, &strokes);
    add({point(200, 0, 0, 2), point(400, 0, 0, 2)}, kEndPoint, kEndPoint, &strokes);
    style.pressure = 0.5f;
    joinEnds(table(style), 0.1, &strokes);
    check(strokes.strokes.size() == 1, "two lines go on into each other");
    drawByHand(table(style), 1.0, 0.0, &strokes);
    const std::vector<StrokePoint> joined = linesOf(strokes).at(0);
    float furthest = 0.0f, widest = 0.0f;
    for (size_t i = 0; i + 1 < joined.size(); ++i)
    {
        const GfVec2f a = joined[i].p - GfVec2f(float(joined[i].place[0]), 0.0f);
        const GfVec2f b = joined[i + 1].p - GfVec2f(float(joined[i + 1].place[0]), 0.0f);
        furthest = std::max(furthest, (b - a).GetLength());
        widest = std::max(widest, std::abs(joined[i + 1].width - joined[i].width));
    }
    check(furthest < 1.2f * kSteepest && widest < 0.4f,
          "without a jump: " + std::to_string(furthest) + ", " + std::to_string(widest) + " wide");

    std::printf("-- a ring\n");
    std::vector<StrokePoint> ring;
    for (int i = 0; i <= 60; ++i)
        ring.push_back(point(80.0 * std::cos(i * M_PI / 30), 80.0 * std::sin(i * M_PI / 30)));
    Strokes closed;
    add(ring, kEndPoint, kEndPoint, &closed, kCrease, true);
    drawByHand(table(style), 1.0, 0.0, &closed);
    check(closed.strokes.size() == 1 && closed.strokes[0].closed && closed.points.front().p == closed.points.back().p &&
              closed.points.front().width == closed.points.back().width,
          "stays closed");
}

float ink(const Image& image, int x, int y) { return image.color[4 * (size_t(y) * size_t(image.width) + size_t(x)) + 3]; }

Image rasterizeAll(const Strokes& strokes, const StyleTable& styles)
{
    Image image;
    image.reset(120, 60);
    rasterize(strokes, styles, GfRect2i(GfVec2i(0), 120, 60), &image);
    return image;
}

void testPicture()
{
    std::printf("-- square ends\n");
    LineStyle style = wide(10.0f);
    style.flatEnds = true;
    // Many short pieces, whose round ends must not reach over the line's.
    std::vector<StrokePoint> pieces;
    for (int i = 0; i <= 40; ++i)
        pieces.push_back(point(20.0 + 2.0 * i, 30.0));
    Strokes strokes;
    add(pieces, kEndPoint, kEndPoint, &strokes);
    StyleTable styles = table(style);
    drawByHand(styles, 1.0, 0.0, &strokes);
    Image image = rasterizeAll(strokes, styles);
    check(ink(image, 19, 30) == 0.0f && ink(image, 20, 30) == 1.0f && ink(image, 99, 30) == 1.0f &&
              ink(image, 100, 30) == 0.0f,
          "a line ends where it ends");
    check(ink(image, 20, 26) == 1.0f && ink(image, 99, 33) == 1.0f, "in its whole width");

    std::printf("-- buildup\n");
    style.opacity = 0.5f;
    style.buildup = true;
    styles = table(style);
    strokes = {};
    add({point(10, 30), point(110, 30)}, kEndPoint, kEndPoint, &strokes);
    add({point(60, 5), point(60, 55)}, kEndPoint, kEndPoint, &strokes);
    drawByHand(styles, 1.0, 0.0, &strokes);
    image = rasterizeAll(strokes, styles);
    check(isNear(ink(image, 30, 30), 0.5) && isNear(ink(image, 60, 10), 0.5), "a line is as dark as it is");
    check(isNear(ink(image, 60, 30), 0.75), "and darker where two cross");
    strokes = {};
    add({point(10, 10), point(60, 10), point(60, 50), point(30, 50), point(30, 2)}, kEndPoint, kEndPoint, &strokes);
    drawByHand(styles, 1.0, 0.0, &strokes);
    check(isNear(ink(rasterizeAll(strokes, styles), 30, 10), 0.5), "but not where one crosses itself");
}

// Twice the area within a closed curve, and whether each piece starts where the one before it ends.
double areaOf(const std::vector<Bezier>& border, bool* isClosed)
{
    double area = 0.0;
    GfVec2d last = border.back().p[3];
    for (const Bezier& curve : border)
    {
        *isClosed = *isClosed && (curve.p[0] - last).GetLength() < 1e-9;
        for (int i = 1; i <= 16; ++i)
        {
            const double t = i / 16.0, s = 1.0 - t;
            const GfVec2d p = curve.straight ? curve.p[0] + (curve.p[3] - curve.p[0]) * t
                                             : curve.p[0] * (s * s * s) + curve.p[1] * (3 * s * s * t) +
                                                   curve.p[2] * (3 * s * t * t) + curve.p[3] * (t * t * t);
            area += last[0] * p[1] - last[1] * p[0];
            last = p;
        }
    }
    return area;
}

void testBorder()
{
    std::printf("-- the border of a line\n");
    const GfVec2d a(0, 0), b(100, 0), c(100, 60);
    const auto straight = [](const GfVec2d& p, const GfVec2d& q) {
        return Bezier{{p, p + (q - p) / 3.0, q - (q - p) / 3.0, q}, true};
    };
    bool isClosed = true;
    auto ribbon = findRibbon({straight(a, b)}, {{0, 2}, {100, 6}}, true, true, 0.1);
    check(ribbon.size() == 1 && isNear(std::abs(areaOf(ribbon[0], &isClosed)) / 2.0, 400, 1), "a wedge has its area");
    ribbon = findRibbon({straight(a, b)}, {{0, 4}, {100, 4}}, false, false, 0.1);
    check(isNear(std::abs(areaOf(ribbon[0], &isClosed)) / 2.0, 400 + M_PI * 4, 1), "round ends are half a circle each");
    ribbon = findRibbon({straight(a, b), straight(b, c)}, {{0, 4}, {160, 8}}, false, false, 0.1);
    check(ribbon.size() == 2 && areaOf(ribbon[0], &isClosed) * areaOf(ribbon[1], &isClosed) > 0.0,
          "a corner makes two that turn the same way");
    // A bend much tighter than the line is wide.
    const Bezier bend = {{GfVec2d(0, 0), GfVec2d(6, 0), GfVec2d(6, 4), GfVec2d(0, 4)}, false};
    ribbon = findRibbon({bend}, {{0, 12}, {12, 14}}, false, false, 0.1);
    bool sameWay = !ribbon.empty();
    const double first = areaOf(ribbon[0], &isClosed);
    for (const std::vector<Bezier>& border : ribbon)
        sameWay = sameWay && areaOf(border, &isClosed) * first > 0.0;
    check(sameWay, "and so does a tight bend: " + std::to_string(ribbon.size()));
    check(isClosed, "all are closed");
    check(findRibbon({}, {}, false, false, 0.1).empty(), "nothing gives nothing");
}

}  // namespace

int main()
{
    testEnds();
    testStrokes();
    testWobble();
    testPicture();
    testBorder();
    std::printf("%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
