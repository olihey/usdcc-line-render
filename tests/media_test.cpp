// Sticks of pigment, and what rubs or sprays, without Hydra. The argument is the case to run.
#include "core/pencil.h"
#include "core/rasterizer.h"
#include "core/smudge.h"
#include "core/spray.h"
#include "core/svg.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include <vector>

using namespace pxr;
using namespace usdcc_npr;

namespace {

constexpr int kWidth = 640, kHeight = 300;
const int kCrease = StyleTable::index(kLineCrease, false);
const int kOutline = StyleTable::index(kLineOutline, false);
const GfRect2i kWindow(GfVec2i(0), kWidth, kHeight);

int failures = 0;

void check(bool ok, const std::string& what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++failures;
}

bool isNear(double a, double b, double tolerance) { return std::abs(a - b) <= tolerance; }

StyleTable table(const StyleSettings& settings)
{
    StyleTable styles(settings, [](const SdfPath&) { return nullptr; });
    styles.add({});
    return styles;
}

StyleSettings with(Medium medium, float width)
{
    StyleSettings settings;
    settings.line.width = width;
    settings.line.medium = medium;
    settings.line.color = GfVec3f(0.1f, 0.2f, 0.6f);
    settings.paper.grain = 4.0f;
    return settings;
}

void add(const GfVec2d& a, const GfVec2d& b, float width, Strokes* strokes, int style = kCrease)
{
    Stroke stroke{strokes->points.size(), 0, style, strokes->strokes.size(), false, false, false};
    const double length = (b - a).GetLength();
    const int steps = std::max(int(length / 10.0), 1);
    for (int i = 0; i <= steps; ++i)
    {
        const double t = double(i) / steps;
        StrokePoint point;
        point.p = GfVec2f(a + (b - a) * t);
        point.depth = 0.5f;
        point.width = width;
        point.distance = float(length * t);
        point.primId = 3 + style;
        point.instanceId = point.elementId = 0;
        point.place = GfVec4d(length * t, 0.0, 0.0, 1.0);
        strokes->points.push_back(point);
    }
    stroke.end = strokes->points.size();
    strokes->strokes.push_back(stroke);
}

Image draw(const Strokes& strokes, const StyleSettings& settings)
{
    Image image;
    image.reset(kWidth, kHeight);
    rasterize(strokes, table(settings), kWindow, &image);
    return image;
}

const float* at(const Image& image, int x, int y)
{
    return &image.color[4 * (size_t(y) * size_t(image.width) + size_t(x))];
}

double meanOf(const Image& image, int channel, int fromX, int toX, int fromY, int toY)
{
    double sum = 0.0;
    for (int y = fromY; y < toY; ++y)
        for (int x = fromX; x < toX; ++x)
            sum += double(at(image, x, y)[channel]);
    return sum / (double(toX - fromX) * double(toY - fromY));
}

double unevennessOf(const Image& image, int fromX, int toX, int fromY, int toY)
{
    const double mean = meanOf(image, 3, fromX, toX, fromY, toY);
    double sum = 0.0;
    for (int y = fromY; y < toY; ++y)
        for (int x = fromX; x < toX; ++x)
            sum += std::pow(double(at(image, x, y)[3]) - mean, 2.0);
    return std::sqrt(sum / (double(toX - fromX) * double(toY - fromY)));
}

// Whether the colors are some that can be shown.
bool isPicture(const Image& image)
{
    for (size_t p = 0; p < image.color.size(); p += 4)
        for (int i = 0; i < 3; ++i)
            if (!(image.color[p + size_t(i)] >= 0.0f && image.color[p + size_t(i)] <= image.color[p + 3] + 1e-6f &&
                  image.color[p + 3] <= 1.0f))
                return false;
    return true;
}

double opacityIn(const std::string& svg)
{
    const size_t found = svg.find(" opacity=\"");
    return found == std::string::npos ? 1.0 : std::atof(svg.c_str() + found + 10);
}

void testPastel()
{
    Strokes line;
    add(GfVec2d(40, 150), GfVec2d(600, 150), 20.0f, &line);
    const StyleSettings pastel = with(Medium::kPastel, 20.0f), pencil = with(Medium::kPencil, 20.0f);
    const Image soft = draw(line, pastel), hard = draw(line, pencil);
    const double tone = meanOf(soft, 3, 80, 560, 145, 155);
    check(tone > meanOf(hard, 3, 80, 560, 145, 155) + 0.05 && tone < 0.99,
          "a pastel covers more than a pencil: " + std::to_string(tone));
    check(isPicture(soft) && draw(line, pastel).color == soft.color, "the same each time");
    check(unevennessOf(soft, 80, 560, 145, 155) > 0.03, "and shows the paper");
    StyleSettings light = pastel;
    light.line.pastel.touch = 0.4f;
    check(meanOf(draw(line, light), 3, 80, 560, 145, 155) < 0.8 * tone, "less where it presses less");

    // A light color over a dark one: a pencil finds no place there any more.
    Strokes crossed = line;
    add(GfVec2d(320, 30), GfVec2d(320, 270), 20.0f, &crossed, kOutline);
    const auto crossing = [&](StyleSettings settings) {
        settings.line.pencil.touch = settings.line.pastel.touch = 1.0f;
        settings.line.pencil.darkness = settings.line.pastel.darkness = 1.0f;
        settings.line.color = GfVec3f(0.0f);
        settings.types[size_t(kLineOutline)].color = GfVec3f(1.0f);
        return meanOf(draw(crossed, settings), 0, 316, 324, 146, 154);
    };
    check(crossing(pastel) > 0.8 && crossing(pencil) < 0.5,
          "it hides what is under it: " + std::to_string(crossing(pastel)) + " to " + std::to_string(crossing(pencil)));

    double sum = 0.0, squares = 0.0;
    for (int i = 0; i < 4000; ++i)
    {
        const double streak = streakAt(double(i % 80) * 13.0, double(i / 80) / 25.0 - 1.0, uint32_t(i % 7) * 977u);
        sum += streak / 4000.0;
        squares += streak * streak / 4000.0;
    }
    check(isNear(sum, 1.0, 0.02) && std::sqrt(squares - sum * sum) > 0.03, "its streaks change no tone");
    const double inFile = opacityIn(toSvg(line, table(pastel), kWindow, 0.1));
    check(isNear(inFile, meanOf(soft, 3, 80, 560, 140, 160), 0.08), "a file has its tone: " + std::to_string(inFile));
    check(table(pastel).hasHand(), "a pastel is never a plain line");
}

void testSmudge()
{
    // The dust itself: one pixel of it, and how far it gets.
    Dust dust(201, 101);
    for (int i = 0; i < 4; ++i)
        dust.at(100, 50)[i] = 1.0f;
    dust.at(100, 50)[4] = 6.3f;
    spread(&dust);
    double sum = 0.0, far = 0.0, wide = 0.0, high = 0.0;
    for (int y = 0; y < 101; ++y)
        for (int x = 0; x < 201; ++x)
        {
            const double here = double(dust.at(x, y)[3]);
            sum += here;
            far += here * (x - 100);
            wide += here * (x - 100) * (x - 100);
            high += here * (y - 50) * (y - 50);
        }
    check(isNear(sum, 1.0, 0.02) && isNear(far, 0.0, 1e-3), "no dust is lost: " + std::to_string(sum));
    check(isNear(std::sqrt(wide), 6.8, 0.6) && isNear(wide, high, 0.02 * wide),
          "it spreads as far as it should, to all sides: " + std::to_string(std::sqrt(wide)));

    Strokes line;
    add(GfVec2d(40, 150), GfVec2d(600, 150), 20.0f, &line);
    for (const Medium medium : {Medium::kPencil, Medium::kPastel})
    {
        StyleSettings settings = with(medium, 20.0f);
        const std::string name = medium == Medium::kPencil ? "pencil: " : "pastel: ";
        const Image sharp = draw(line, settings);
        settings.line.smudge.amount = 0.6f;
        const Image rubbed = draw(line, settings);
        check(meanOf(sharp, 3, 80, 560, 164, 168) == 0.0 && meanOf(rubbed, 3, 80, 560, 164, 168) > 0.03,
              name + "a haze beside the line: " + std::to_string(meanOf(rubbed, 3, 80, 560, 164, 168)));
        check(meanOf(rubbed, 3, 0, kWidth, 0, 90) == 0.0, name + "but not far from it");
        check(unevennessOf(rubbed, 80, 560, 145, 155) < unevennessOf(sharp, 80, 560, 145, 155),
              name + "less of the grain");
        check(meanOf(rubbed, 3, 80, 560, 145, 155) > 0.7 * meanOf(sharp, 3, 80, 560, 145, 155), name + "still dark");
        check(isPicture(rubbed) && draw(line, settings).color == rubbed.color, name + "the same each time");
        check(rubbed.primId == sharp.primId && rubbed.depth == sharp.depth, name + "the haze is nothing to pick");
        settings.line.smudge.length = 0.0f;
        const Image pressed = draw(line, settings);
        check(meanOf(pressed, 3, 80, 560, 164, 168) == 0.0, name + "no further than it is told");
    }

    // Two colors, one of them rubbed, then both.
    Strokes crossed = line;
    add(GfVec2d(320, 30), GfVec2d(320, 270), 20.0f, &crossed, kOutline);
    StyleSettings settings = with(Medium::kPastel, 20.0f);
    settings.types[size_t(kLineOutline)].color = GfVec3f(0.9f, 0.1f, 0.05f);
    const Image sharp = draw(crossed, settings);
    settings.types[size_t(kLineOutline)].smudge = 0.6f;
    const Image one = draw(crossed, settings);
    bool isSame = true;
    for (int y = 140; y < 160; ++y)
        for (int x = 40; x < 250; ++x)
            for (int i = 0; i < 4; ++i)
                isSame = isSame && at(one, x, y)[i] == at(sharp, x, y)[i];
    check(isSame && one.color != sharp.color, "rubbing one leaves the other");
    settings.line.smudge.amount = 0.6f;
    const Image both = draw(crossed, settings);
    // Beside the crossing, within the lower line: red dust in blue.
    check(meanOf(both, 0, 332, 336, 146, 154) > meanOf(sharp, 0, 332, 336, 146, 154) + 0.02, "both run into each other");

    // On oil paint, whose light falls on what nothing lies over.
    settings = with(Medium::kPastel, 20.0f);
    settings.line.smudge.amount = 0.5f;
    settings.types[size_t(kLineCrease)].medium = Medium::kOil;
    settings.paper.show = true;
    const Image mixed = draw(crossed, settings);
    check(isPicture(mixed) && at(mixed, 5, 5)[3] == 1.0f, "over paint, and on the sheet");
}

void testCrayon()
{
    Strokes line;
    add(GfVec2d(40, 150), GfVec2d(600, 150), 20.0f, &line);
    StyleSettings settings = with(Medium::kCrayon, 20.0f);
    settings.line.wax = {0.0f, 0.0f};
    const Image once = draw(line, settings);
    const double tone = meanOf(once, 3, 80, 560, 145, 155);
    check(isPicture(once) && draw(line, settings).color == once.color, "the same each time");
    // The part of the pixels that are neither paper nor as dark as it gets.
    const auto between = [](const Image& image, float most) {
        size_t count = 0;
        for (int y = 145; y < 155; ++y)
            for (int x = 80; x < 560; ++x)
                count += at(image, x, y)[3] > 0.15f * most && at(image, x, y)[3] < 0.85f * most;
        return double(count) / 4800.0;
    };
    StyleSettings pencil = with(Medium::kPencil, 20.0f);
    pencil.line.pencil.touch = settings.line.crayon.touch;
    const double grey = between(draw(line, pencil), 0.88f), waxy = between(once, 0.97f);
    check(waxy < 0.8 * grey, "wax or paper, with less between than a pencil has: " + std::to_string(waxy) + " to " +
                                  std::to_string(grey));

    // Three strokes over each other fill what one leaves open, more than on their own each would.
    Strokes thrice = line;
    add(GfVec2d(40, 150), GfVec2d(600, 150), 20.0f, &thrice);
    add(GfVec2d(40, 150), GfVec2d(600, 150), 20.0f, &thrice);
    const double filled = meanOf(draw(thrice, settings), 3, 80, 560, 145, 155);
    check(filled > tone + 0.04, "more strokes fill the hollows: " + std::to_string(tone) + " to " + std::to_string(filled));

    // Yellow over blue lets the blue through, and is not opaque as a pastel is.
    const GfVec3f over = waxColor(GfVec3f(0.9f, 0.8f, 0.1f), GfVec3f(0.05f, 0.1f, 0.7f), 1.0);
    const GfVec3f alone = waxColor(GfVec3f(0.9f, 0.8f, 0.1f), GfVec3f(0.05f, 0.1f, 0.7f), 0.0);
    check(alone == GfVec3f(0.9f, 0.8f, 0.1f) && over[0] < 0.6f && over[0] > 0.3f && over[1] > over[2],
          "a color shows through another");

    settings.line.wax = {1.0f, 0.0f};
    const Image lit = draw(line, settings);
    double darkest = 1.0, brightest = 0.0;
    bool isCovered = true;
    for (int y = 145; y < 155; ++y)
        for (int x = 80; x < 560; ++x)
        {
            isCovered = isCovered && at(lit, x, y)[3] == at(once, x, y)[3];
            if (at(once, x, y)[3] < 0.5f)
                continue;
            const double bright = double(at(lit, x, y)[2]) / double(at(once, x, y)[2]);
            darkest = std::min(darkest, bright);
            brightest = std::max(brightest, bright);
        }
    check(isCovered && darkest < 0.85 && brightest > 1.1,
          "its lumps are lit: " + std::to_string(darkest) + " to " + std::to_string(brightest));
    settings.line.wax = {1.0f, 1.0f};
    check(isPicture(draw(line, settings)) && draw(line, settings).color != lit.color, "and shine");
    settings.line.smudge.amount = 1.0f;
    const Image rubbed = draw(line, settings);
    settings.line.smudge.amount = 0.0f;
    check(rubbed.color == draw(line, settings).color, "a finger does nothing to wax");
}

void testAirbrush()
{
    Strokes line;
    add(GfVec2d(40, 150), GfVec2d(600, 150), 30.0f, &line);
    StyleSettings settings = with(Medium::kAirbrush, 30.0f);
    settings.line.spray = {1.0f, 0.9f, 0.0f};
    const Image mist = draw(line, settings);
    check(isPicture(mist) && draw(line, settings).color == mist.color, "the same each time");
    bool isFalling = true;
    double steepest = 0.0;
    for (int y = 151; y < 167; ++y)
    {
        const double inner = meanOf(mist, 3, 80, 560, y - 1, y), outer = meanOf(mist, 3, 80, 560, y, y + 1);
        isFalling = isFalling && outer <= inner;
        steepest = std::max(steepest, inner - outer);
    }
    check(isFalling && steepest < 0.15 && meanOf(mist, 3, 80, 560, 149, 151) > 0.85,
          "dense in the middle, and thinner bit by bit to the sides: " + std::to_string(steepest));
    check(unevennessOf(mist, 80, 560, 155, 156) < 1e-3, "without grain");
    settings.paper.kind = PaperKind::kRough;
    check(draw(line, settings).color == mist.color, "whatever the paper");
    settings.line.spray.softness = 0.0f;
    const Image hard = draw(line, settings);
    check(meanOf(hard, 3, 80, 560, 162, 163) > 0.8 && meanOf(hard, 3, 80, 560, 167, 168) == 0.0, "or with a sharp border");

    settings.line.spray = {1.0f, 0.9f, 0.6f};
    const Image drops = draw(line, settings);
    check(isPicture(drops) && unevennessOf(drops, 80, 560, 158, 162) > 0.1,
          "drops at the border: " + std::to_string(unevennessOf(drops, 80, 560, 158, 162)));
    check(meanOf(drops, 3, 0, kWidth, 0, 130) == 0.0, "and none beyond it");
    settings.line.spray = {0.3f, 0.9f, 0.0f};
    check(meanOf(draw(line, settings), 3, 80, 560, 149, 151) < 0.65, "less paint hides less");

    // Every pass adds to what is there.
    Strokes twice = line;
    add(GfVec2d(40, 150), GfVec2d(600, 150), 30.0f, &twice);
    const double once = meanOf(draw(line, settings), 3, 80, 560, 149, 151);
    check(isNear(meanOf(draw(twice, settings), 3, 80, 560, 149, 151), 1.0 - (1.0 - once) * (1.0 - once), 1e-3),
          "two passes hide more than one");
    settings.line.spray = {1.0f, 0.9f, 0.1f};
    const double inFile = opacityIn(toSvg(line, table(settings), kWindow, 0.1));
    check(isNear(inFile, meanOf(draw(line, settings), 3, 80, 560, 135, 165), 0.05),
          "a file has its tone: " + std::to_string(inFile));
}

void testUnder()
{
    StyleSettings settings;
    settings.line.width = 3.0f;
    settings.under.show = true;
    settings.under.width = 20.0f;
    settings.under.color = GfVec3f(1.0f, 0.0f, 0.0f);
    const StyleTable styles = table(settings);
    Strokes strokes;
    add(GfVec2d(40, 150), GfVec2d(600, 150), 3.0f, &strokes);
    add(GfVec2d(320, 30), GfVec2d(320, 270), 3.0f, &strokes, kOutline);
    add(GfVec2d(40, 40), GfVec2d(200, 40), 3.0f, &strokes, StyleTable::index(kLineCrease, true));
    addUnderlines(styles, &strokes);
    check(strokes.strokes.size() == 5, "one under each visible line, and none under a hidden one");
    check(strokes.strokes[3].line != strokes.strokes[0].line && strokes.strokes[4].line != strokes.strokes[3].line &&
              strokes.points[strokes.strokes[3].begin].width == 20.0f,
          "each a line of its own");
    bool isOrdered = true;
    for (const int type : {kCrease, kOutline})
        isOrdered = isOrdered && StyleTable::drawOrder(StyleTable::underOf(type)) < StyleTable::drawOrder(kCrease) &&
                    StyleTable::drawOrder(StyleTable::underOf(type)) >
                        StyleTable::drawOrder(StyleTable::index(kLineOutline, true));
    check(isOrdered, "below all visible lines, and above the hidden ones");
    const Image image = draw(strokes, settings);
    check(at(image, 320, 150)[0] == 0.0f && at(image, 312, 220)[0] == 1.0f && at(image, 315, 150)[0] == 0.0f,
          "no line is under another's wash");
    const std::string svg = toSvg(strokes, styles, kWindow, 0.1);
    const size_t under = svg.find("under-crease"), top = svg.find("\"crease\"");
    check(under != std::string::npos && top != std::string::npos && under < top &&
              svg.find("under-outline") != std::string::npos,
          "a file has groups for them, which come first");
}

void testBleed()
{
    Strokes line;
    add(GfVec2d(100, 150), GfVec2d(540, 150), 10.0f, &line);
    StyleSettings settings = with(Medium::kInk, 10.0f);
    const Image sharp = draw(line, settings);
    settings.line.bleed = 1.5f;
    const Image frayed = draw(line, settings);
    check(isPicture(frayed) && draw(line, settings).color == frayed.color, "the same each time");
    bool isMore = true;
    for (size_t i = 3; i < sharp.color.size(); i += 4)
        isMore = isMore && frayed.color[i] >= sharp.color[i];
    check(isMore && meanOf(frayed, 3, 120, 520, 146, 154) == 1.0, "ink runs out of a line, and all of the line stays");
    const double near = meanOf(frayed, 3, 120, 520, 156, 158), far = meanOf(frayed, 3, 120, 520, 163, 165);
    check(near > 0.3 && far > 0.0 && far < 0.5 * near,
          "less of it further out: " + std::to_string(near) + ", " + std::to_string(far));
    check(unevennessOf(frayed, 120, 520, 159, 162) > 0.1,
          "the border frays: " + std::to_string(unevennessOf(frayed, 120, 520, 159, 162)));
    check(meanOf(frayed, 3, 0, kWidth, 171, kHeight) == 0.0 && meanOf(frayed, 3, 0, kWidth, 0, 129) == 0.0,
          "no further than it may");
    check(meanOf(frayed, 3, 85, 94, 145, 155) > 0.0 && meanOf(frayed, 3, 0, 79, 0, kHeight) == 0.0, "at its ends too");
    settings.paper.kind = PaperKind::kRough;
    check(draw(line, settings).color == frayed.color, "whatever the paper");
    settings.line.seed = 3;
    check(draw(line, settings).color != frayed.color, "another seed frays otherwise");
    settings.line.seed = 0;
    check(toSvg(line, table(settings), kWindow, 0.1) == toSvg(line, table(with(Medium::kInk, 10.0f)), kWindow, 0.1),
          "a file has the line without it");
    settings.line.medium = Medium::kPencil;
    const Image pencil = draw(line, settings);
    settings.line.bleed = 0.0f;
    check(draw(line, settings).color == pencil.color, "a pencil does not bleed");
}

}  // namespace

// A wide line of many short pieces, whose width changes slowly, at once and to a tip, and which turns sharply. Each
// pixel is what the piece that gives it most makes of it.
void testPieces()
{
    StyleSettings settings = with(Medium::kInk, 24.0f);
    Strokes strokes;
    const auto addLine = [&](const std::function<StrokePoint(int)>& at, int count, bool closed) {
        Stroke stroke{strokes.points.size(), 0, kCrease, strokes.strokes.size(), closed, false, false};
        float distance = 0.0f;
        for (int i = 0; i < count; ++i)
        {
            StrokePoint point = at(i);
            if (i > 0)
                distance += (point.p - strokes.points.back().p).GetLength();
            point.depth = 0.5f;
            point.distance = distance;
            point.primId = 3;
            point.instanceId = point.elementId = 0;
            point.place = GfVec4d(double(distance), 0.0, 0.0, 1.0);
            strokes.points.push_back(point);
        }
        stroke.end = strokes.points.size();
        strokes.strokes.push_back(stroke);
    };
    addLine(
        [](int i) {
            StrokePoint point;
            const float s = float(i);
            point.p = GfVec2f(30.3f + 1.7f * s, 70.2f + 25.0f * std::sin(0.07f * s));
            const float tip = std::min(float(160 - i) / 20.0f, 1.0f);
            point.width = i == 100 ? 40.0f : (14.0f + 8.0f * std::sin(0.11f * s)) * tip;
            return point;
        },
        161, false);
    addLine(
        [](int i) {
            StrokePoint point;
            point.p = GfVec2f(i % 2 ? 420.6f + float(i) : 400.1f, 40.0f + 9.0f * float(i));
            point.width = 9.0f + float(i % 3);
            return point;
        },
        20, false);
    addLine(
        [](int i) {
            StrokePoint point;
            const double angle = 2.0 * 3.14159265358979 * double(i % 60) / 60.0;
            point.p = GfVec2f(float(540.4 + 60.0 * std::cos(angle)), float(150.7 + 60.0 * std::sin(angle)));
            point.width = 20.0f + 12.0f * float(std::cos(3.0 * angle));
            return point;
        },
        61, true);

    const Image ink = draw(strokes, settings);
    settings.line.medium = Medium::kAirbrush;
    settings.line.spray = {1.0f, 0.7f, 0.0f};
    const Image mist = draw(strokes, settings);
    double worstInk = 0.0, worstMist = 0.0;
    for (int y = 0; y < kHeight; ++y)
        for (int x = 0; x < kWidth; ++x)
        {
            double open = 1.0, openToMist = 1.0;
            for (const Stroke& stroke : strokes.strokes)
            {
                double most = 0.0, mostMist = 0.0;
                for (size_t i = stroke.begin; i + 1 < stroke.end; ++i)
                {
                    const StrokePoint &a = strokes.points[i], &b = strokes.points[i + 1];
                    const GfVec2f along = b.p - a.p, offset = GfVec2f(float(x) + 0.5f, float(y) + 0.5f) - a.p;
                    const float t = std::clamp(GfDot(offset, along) / along.GetLengthSq(), 0.0f, 1.0f);
                    const double distance = double((offset - along * t).GetLength());
                    const double half = 0.5 * double(a.width + (b.width - a.width) * t);
                    const double part = std::clamp(std::min(distance + 0.5, half) - std::max(distance - 0.5, -half),
                                                   0.0, 1.0);
                    most = std::max(most, part);
                    mostMist = std::max(mostMist, part * mistAt(settings.line.spray, distance, half));
                }
                open *= 1.0 - most;
                openToMist *= 1.0 - hiddenAt(settings.line.spray, mostMist, x, y, 24.0, 0u);
            }
            worstInk = std::max(worstInk, std::abs(double(at(ink, x, y)[3]) - (1.0 - open)));
            worstMist = std::max(worstMist, std::abs(double(at(mist, x, y)[3]) - (1.0 - openToMist)));
        }
    check(worstInk < 0.02, "ink is what its pieces make of it: " + std::to_string(worstInk));
    check(worstMist < 0.02, "and so is a mist: " + std::to_string(worstMist));
}

int main(int argc, char** argv)
{
    const std::map<std::string, std::function<void()>> cases = {
        {"pastel", testPastel}, {"smudge", testSmudge}, {"crayon", testCrayon}, {"airbrush", testAirbrush},
        {"under", testUnder},
        {"bleed", testBleed}, {"pieces", testPieces}};
    const auto found = argc > 1 ? cases.find(argv[1]) : cases.end();
    if (found == cases.end())
    {
        std::printf("no such case\n");
        return 2;
    }
    found->second();
    std::printf("%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
