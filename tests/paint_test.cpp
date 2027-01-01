// Paint, the kinds of paper and the sheet under a picture, without Hydra.
#include "core/paint.h"
#include "core/pencil.h"
#include "core/rasterizer.h"
#include "core/svg.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace pxr;
using namespace usdcc_npr;

namespace {

constexpr int kWidth = 640, kHeight = 300;
const int kCrease = StyleTable::index(kLineCrease, false);
const int kOutline = StyleTable::index(kLineOutline, false);
const GfRect2i kWindow(GfVec2i(0), kWidth, kHeight);
const std::pair<PaperKind, const char*> kKinds[] = {{PaperKind::kPlain, "plain"},
                                                    {PaperKind::kColdPressed, "cold pressed"},
                                                    {PaperKind::kRough, "rough"},
                                                    {PaperKind::kLaid, "laid"},
                                                    {PaperKind::kCanvas, "canvas"}};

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

// Paint that lies flat and has one color, unless a test says otherwise.
StyleSettings oil(float width)
{
    StyleSettings settings;
    settings.line.width = width;
    settings.line.medium = Medium::kOil;
    settings.line.color = GfVec3f(0.1f, 0.2f, 0.6f);
    settings.line.oil.relief = 0.0f;
    settings.line.oil.gloss = 0.0f;
    return settings;
}

// A straight line from left to right or however else.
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
        point.primId = 3;
        point.instanceId = point.elementId = 0;
        point.place = GfVec4d(length * t, 0.0, 0.0, 1.0);
        strokes->points.push_back(point);
    }
    stroke.end = strokes->points.size();
    strokes->strokes.push_back(stroke);
}

Image draw(const Strokes& strokes, const StyleSettings& settings, const GfRect2i& window = kWindow)
{
    Image image;
    image.reset(kWidth, kHeight);
    rasterize(strokes, table(settings), window, &image);
    return image;
}

const float* at(const Image& image, int x, int y)
{
    return &image.color[4 * (size_t(y) * size_t(image.width) + size_t(x))];
}

// The mean of one of a picture's four numbers in a box.
double meanOf(const Image& image, int channel, int fromX = 0, int toX = kWidth, int fromY = 0, int toY = kHeight)
{
    double sum = 0.0;
    for (int y = fromY; y < toY; ++y)
        for (int x = fromX; x < toX; ++x)
            sum += double(at(image, x, y)[channel]);
    return sum / (double(toX - fromX) * double(toY - fromY));
}

// How much a picture's alpha changes from one pixel to the next along a row, on average.
double changeAlong(const Image& image, int y, int fromX, int toX)
{
    double sum = 0.0;
    for (int x = fromX; x < toX; ++x)
        sum += std::abs(double(at(image, x + 1, y)[3]) - double(at(image, x, y)[3]));
    return sum / double(toX - fromX);
}

void testPaper()
{
    std::printf("-- kinds of paper\n");
    std::vector<std::shared_ptr<const Sheet>> sheets;
    for (const auto& [kind, name] : kKinds)
    {
        bool isSpread = true, repeats = true;
        std::string worst;
        for (const float grain : {0.4f, 1.5f, 6.0f, 25.0f})
        {
            Paper paper;
            paper.kind = kind;
            paper.grain = grain;
            const Sheet sheet(paper);
            double sum = 0.0, squares = 0.0;
            const int count = sheet.size() > 0 ? sheet.size() : 1500;
            for (int y = 0; y < count; ++y)
                for (int x = 0; x < count; ++x)
                {
                    const double height = sheet.at(x, y).height;
                    sum += height;
                    squares += height * height;
                }
            const double lost = sheet.at(0, 0).lost, all = squares / (double(count) * count) + lost * lost;
            if (!isNear(sum / (double(count) * count), 0.0, 0.05) || !isNear(all, 1.0, 0.1))
            {
                isSpread = false;
                worst = " (grain " + std::to_string(grain) + ": " + std::to_string(all) + ")";
            }
            for (int i = 0; i < 50 && sheet.size() > 0; ++i)
                repeats = repeats && sheet.at(7 * i, 13 * i).height == sheet.at(7 * i + sheet.size(), 13 * i).height &&
                          sheet.at(7 * i, 13 * i).height == sheet.at(7 * i, 13 * i - sheet.size()).height;
        }
        check(isSpread, std::string(name) + ": heights are spread as on any sheet" + worst);
        check(repeats, std::string(name) + ": the sheet repeats without a seam");
        Paper paper;
        paper.kind = kind;
        paper.grain = 6.0f;
        sheets.push_back(findSheet(paper));
        check(findSheet(paper) == sheets.back(), std::string(name) + ": the same sheet again");
    }
    bool differ = true;
    for (size_t a = 0; a < sheets.size(); ++a)
        for (size_t b = a + 1; b < sheets.size(); ++b)
            differ = differ && sheets[a] != sheets[b] && sheets[a]->at(11, 17).height != sheets[b]->at(11, 17).height;
    check(differ, "each kind is a sheet of its own");

    // Threads lie in rows: a row of canvas is like the one two threads further up, and plain paper is not.
    const auto alike = [&](const Sheet& sheet) {
        double sum = 0.0;
        for (int y = 0; y < 240; ++y)
            for (int x = 0; x < 240; ++x)
                sum += sheet.at(x, y).height * sheet.at(x, y + 12).height;
        return sum / (240.0 * 240.0);
    };
    check(alike(*sheets[4]) > 0.4 && std::abs(alike(*sheets[0])) < 0.15,
          "canvas has threads: " + std::to_string(alike(*sheets[4])) + " to " + std::to_string(alike(*sheets[0])));

    std::printf("-- a pencil on each\n");
    for (const auto& [kind, name] : kKinds)
    {
        StyleSettings settings;
        settings.line.width = 24.0f;
        settings.line.medium = Medium::kPencil;
        settings.paper.kind = kind;
        settings.paper.grain = 2.0f;
        Strokes strokes;
        for (int i = 0; i < 8; ++i)
            add(GfVec2d(-20, 20 + 36 * i), GfVec2d(kWidth + 20, 20 + 36 * i), 24.0f, &strokes);
        const double tone = meanOf(draw(strokes, settings), 3) * kHeight / (8.0 * 24.0);
        const double expected = pencilTone(settings.line.pencil);
        check(isNear(tone, expected, 0.06 * expected),
              std::string(name) + ": the tone it has on any paper: " + std::to_string(tone / expected));
    }
}

void testSheet()
{
    std::printf("-- the sheet under a picture\n");
    StyleSettings settings = oil(20.0f);
    settings.line.medium = Medium::kInk;
    Strokes strokes;
    add(GfVec2d(40, 150), GfVec2d(600, 150), 20.0f, &strokes);
    const Image clear = draw(strokes, settings);
    check(at(clear, 5, 5)[3] == 0.0f, "without it a picture is clear around its lines");

    settings.paper.show = true;
    settings.paper.color = GfVec3f(0.9f, 0.8f, 0.5f);
    for (const auto& [kind, name] : kKinds)
    {
        settings.paper.kind = kind;
        settings.paper.grain = 6.0f;
        const Image image = draw(strokes, settings);
        bool isOpaque = true;
        for (int y = 0; y < kHeight; ++y)
            for (int x = 0; x < kWidth; ++x)
                isOpaque = isOpaque && at(image, x, y)[3] == 1.0f;
        const double red = meanOf(image, 0, 0, kWidth, 0, 120), blue = meanOf(image, 2, 0, kWidth, 0, 120);
        double uneven = 0.0;
        for (int y = 0; y < 120; ++y)
            for (int x = 0; x < kWidth; ++x)
                uneven += std::pow(double(at(image, x, y)[0]) / red - 1.0, 2.0) / (120.0 * kWidth);
        uneven = std::sqrt(uneven);
        check(isOpaque && isNear(red, 0.9, 0.02) && isNear(blue, 0.5, 0.02),
              std::string(name) + ": the picture is opaque and has the paper's color");
        check(uneven > 0.005 && uneven < 0.1, std::string(name) + ": light falls on its bumps: " + std::to_string(uneven));
        const float* const line = at(image, 300, 150);
        check(line[0] == at(clear, 300, 150)[0] && line[2] == at(clear, 300, 150)[2],
              std::string(name) + ": a line lies over it");
    }

    // Only where the picture is.
    Image image;
    image.reset(kWidth, kHeight);
    laySheet(settings.paper, GfRect2i(GfVec2i(100, 50), 200, 100), &image);
    check(at(image, 99, 60)[3] == 0.0f && at(image, 100, 60)[3] == 1.0f && at(image, 299, 149)[3] == 1.0f &&
              at(image, 300, 149)[3] == 0.0f && at(image, 200, 150)[3] == 0.0f,
          "outside the window there is none");
}

void testBrush()
{
    std::printf("-- a brush\n");
    StyleSettings settings = oil(24.0f);
    settings.paper.kind = PaperKind::kCanvas;
    settings.paper.grain = 6.0f;
    const auto stroke = [](const StyleSettings& look) {
        Strokes strokes;
        add(GfVec2d(40, 150), GfVec2d(600, 150), 24.0f, &strokes);
        return draw(strokes, look);
    };
    // The stroke's middle, away from its borders and its ends.
    const auto cover = [](const Image& image, int fromX = 80, int toX = 560) {
        return meanOf(image, 3, fromX, toX, 143, 157);
    };
    const Image full = stroke(settings);
    check(cover(full) > 0.9, "a full one covers the ground: " + std::to_string(cover(full)));
    check(meanOf(full, 3, 0, kWidth, 0, 120) == 0.0, "and nothing else");
    check(stroke(settings).color == full.color, "the same each time");

    std::vector<double> covers;
    for (const float load : {0.15f, 0.3f, 0.5f, 0.8f})
    {
        settings.line.oil.load = load;
        covers.push_back(cover(stroke(settings)));
    }
    check(covers[0] > 0.02 && covers[0] < covers[1] && covers[1] < covers[2] && covers[2] < covers[3] &&
              covers[3] < cover(full),
          "less paint leaves more of it open: " + std::to_string(covers[0]) + " to " + std::to_string(covers[3]));
    settings.line.oil.load = 0.4f;
    const Image dry = stroke(settings);
    float clear = 1.0f, covered = 0.0f;
    for (int x = 80; x < 560; ++x)
        for (int y = 143; y < 157; ++y)
        {
            clear = std::min(clear, at(dry, x, y)[3]);
            covered = std::max(covered, at(dry, x, y)[3]);
        }
    check(clear < 0.05 && covered > 0.6, "it stays on the threads, and not in the hollows between them");
    settings.line.oil.load = 1.0f;

    settings.line.oil.runOut = 1.0f;
    const Image spent = stroke(settings);
    check(isNear(cover(full, 80, 240), cover(full, 400, 560), 0.05) &&
              cover(spent, 400, 560) < 0.6 * cover(spent, 80, 240),
          "a brush that runs out leaves less at the end: " + std::to_string(cover(spent, 80, 240)) + " to " +
              std::to_string(cover(spent, 400, 560)));
    settings.line.oil.runOut = 0.0f;

    // Hairs make streaks along a stroke: across it the paint changes, along it hardly.
    settings.line.oil.load = 0.6f;
    settings.paper.kind = PaperKind::kPlain;
    settings.paper.grain = 0.2f;
    const auto streaks = [&](float bristles) {
        settings.line.oil.bristles = bristles;
        const Image image = stroke(settings);
        double across = 0.0;
        for (int x = 100; x < 540; x += 20)
            for (int y = 143; y < 156; ++y)
                across += std::abs(double(at(image, x, y + 1)[3]) - double(at(image, x, y)[3])) / (22.0 * 13.0);
        double along = 0.0;
        for (int y = 143; y < 157; ++y)
            along += changeAlong(image, y, 100, 540) / 14.0;
        return std::make_pair(across, along);
    };
    const std::pair<double, double> even = streaks(0.0f), hairy = streaks(1.0f);
    check(hairy.first > 3.0 * even.first && hairy.first > 4.0 * hairy.second,
          "uneven hairs leave streaks: " + std::to_string(hairy.first) + " across and " + std::to_string(hairy.second) +
              " along, " + std::to_string(even.first) + " without");
    settings.line.oil.bristles = 0.5f;

    // So much paint that the ground does not matter: then a stroke is the same wherever it is.
    settings.line.oil.load = 10.0f;
    const auto moved = [&](const GfVec2d& by) {
        Strokes strokes;
        add(GfVec2d(60, 100) + by, GfVec2d(500, 130) + by, 24.0f, &strokes);
        return draw(strokes, settings);
    };
    const Image here = moved(GfVec2d(0.0)), there = moved(GfVec2d(37.0, 91.0));
    double worst = 0.0;
    for (int y = 60; y < 170; ++y)
        for (int x = 30; x < 530; ++x)
            for (int i = 0; i < 4; ++i)
                worst = std::max(worst, std::abs(double(at(here, x, y)[i]) - double(at(there, x + 37, y + 91)[i])));
    check(worst < 0.01, "its hairs go with a stroke: " + std::to_string(worst));
    // And each stroke has a brush of its own.
    Strokes two;
    add(GfVec2d(40, 80), GfVec2d(600, 80), 24.0f, &two);
    add(GfVec2d(40, 200), GfVec2d(600, 200), 24.0f, &two);
    settings.line.oil.load = 0.6f;
    const Image pair = draw(two, settings);
    double same = 0.0;
    for (int x = 100; x < 540; ++x)
        for (int y = 70; y < 90; ++y)
            same = std::max(same, std::abs(double(at(pair, x, y)[3]) - double(at(pair, x, y + 120)[3])));
    check(same > 0.1, "two strokes are not the same: " + std::to_string(same));
}

// How bright the paint of a row is, without what it does not cover.
double brightOf(const Image& image, int y)
{
    double color = 0.0, alpha = 0.0;
    for (int x = 100; x < 540; ++x)
    {
        color += double(at(image, x, y)[0] + at(image, x, y)[1] + at(image, x, y)[2]);
        alpha += double(at(image, x, y)[3]);
    }
    return alpha > 0.0 ? color / alpha : 0.0;
}

void testRelief()
{
    std::printf("-- paint that stands\n");
    StyleSettings settings = oil(30.0f);
    settings.line.oil.bristles = 0.0f;
    settings.paper.grain = 0.2f;
    Strokes strokes;
    add(GfVec2d(40, 150), GfVec2d(600, 150), 30.0f, &strokes);
    const Image flat = draw(strokes, settings);
    settings.line.oil.relief = 2.0f;
    const Image high = draw(strokes, settings);
    bool sameCover = true;
    for (size_t i = 3; i < flat.color.size(); i += 4)
        sameCover = sameCover && flat.color[i] == high.color[i];
    check(sameCover && flat.color != high.color, "light changes its color, not what it covers");
    // The light is in the upper left, and rows count from the bottom: the ridge along the upper border shows its
    // lit side, the one along the lower border its dark one.
    const double top = brightOf(high, 164) / brightOf(flat, 164), bottom = brightOf(high, 135) / brightOf(flat, 135);
    check(top > 1.05 && bottom < 0.95, "bright towards the light and dark away from it: " + std::to_string(top) +
                                           " and " + std::to_string(bottom));
    check(isNear(brightOf(high, 150) / brightOf(flat, 150), 1.0, 0.03), "and as it is where it lies flat");

    // A stroke whose one side faces the light.
    Strokes facing;
    add(GfVec2d(150, 60), GfVec2d(300, 192), 30.0f, &facing);
    const Image dull = draw(facing, settings);
    settings.line.oil.gloss = 1.0f;
    const Image shiny = draw(facing, settings);
    double most = 0.0, middle = 0.0;
    bool isColor = true;
    for (int y = 40; y < 215; ++y)
        for (int x = 130; x < 320; ++x)
        {
            most = std::max(most, double(at(shiny, x, y)[1]) - double(at(dull, x, y)[1]));
            for (int i = 0; i < 3; ++i)
                isColor = isColor && at(shiny, x, y)[i] >= 0.0f && at(shiny, x, y)[i] <= at(shiny, x, y)[3];
        }
    for (int i = -20; i <= 20; ++i)
        middle = std::max(middle, std::abs(double(at(shiny, 225 + i, 126 + i)[1]) - double(at(dull, 225 + i, 126 + i)[1])));
    check(most > 0.1 && isColor, "it shines where it faces the light: " + std::to_string(most));
    check(middle < 0.02, "and not where it lies flat: " + std::to_string(middle));
    settings.line.oil.gloss = 0.0f;

    // Ink over paint has no body.
    StyleSettings both = settings;
    both.types[size_t(kLineOutline)].medium = Medium::kInk;
    both.types[size_t(kLineOutline)].color = GfVec3f(1.0f, 0.0f, 0.0f);
    Strokes crossed = strokes;
    add(GfVec2d(300, 100), GfVec2d(300, 200), 12.0f, &crossed, kOutline);
    const Image inked = draw(crossed, both);
    bool isRed = true;
    for (int y = 130; y < 170; ++y)
        isRed = isRed && at(inked, 300, y)[0] == 1.0f && at(inked, 300, y)[1] == 0.0f;
    check(isRed, "ink that lies over it is not lit");
}

void testStyles()
{
    std::printf("-- styles\n");
    StyleSettings settings = oil(12.0f);
    check(table(settings).hasHand(), "paint is never a plain line");
    LineStyle a = settings.line, b = a;
    check(a.hasHandOf(b), "the same paint");
    b.oil.load = 0.3f;
    check(!a.hasHandOf(b), "another one");
    b = a;
    b.oil.mixColor = GfVec3f(0.5f);
    check(!a.hasHandOf(b), "and one more");
    settings.types[size_t(kLineOutline)].load = 0.5f;
    settings.types[size_t(kLineBorder)].medium = Medium::kInk;
    size_t layers = 0;
    for (const StyleLayer& layer : table(settings).layers())
    {
        ++layers;
        check(layer.buildup == (layer.medium == Medium::kOil), "a layer");
    }
    check(layers == 4, "a layer for each paint between the others: " + std::to_string(layers));

    std::printf("-- two colors on a brush\n");
    StyleSettings mixed = oil(24.0f);
    mixed.line.color = GfVec3f(0.0f, 0.0f, 1.0f);
    mixed.line.oil.bristles = 0.0f;
    mixed.line.oil.load = 10.0f;
    Strokes strokes;
    add(GfVec2d(40, 150), GfVec2d(600, 150), 24.0f, &strokes);
    const Image one = draw(strokes, mixed);
    mixed.line.oil.mixColor = GfVec3f(1.0f, 0.0f, 0.0f);
    check(draw(strokes, mixed).color == one.color, "none of the second without a part of it");
    mixed.line.oil.mix = 1.0f;
    const Image two = draw(strokes, mixed);
    float red = 0.0f, blue = 0.0f;
    for (int x = 80; x < 560; ++x)
        for (int y = 143; y < 157; ++y)
        {
            red = std::max(red, at(two, x, y)[0]);
            blue = std::max(blue, at(two, x, y)[2]);
        }
    const double part = meanOf(two, 0, 80, 560, 143, 157);
    check(red > 0.95 && blue > 0.95, "streaks of each");
    check(part > 0.2 && part < 0.6, "and this much of the second: " + std::to_string(part));

    std::printf("-- in a file\n");
    const auto file = [&](const StyleSettings& look) { return toSvg(strokes, table(look), kWindow, 0.1); };
    StyleSettings ink = mixed;
    ink.line.medium = Medium::kInk;
    const GfVec3f tone = oilTone(mixed.line.oil, mixed.line.oil.mixColor, mixed.line.color);
    check(isNear(tone[0], 0.4, 0.01) && isNear(tone[2], 0.6, 0.01), "a line has the mean of its two colors");
    ink.line.color = tone;
    const std::string painted = file(mixed), inked = file(ink);
    const auto colorOf = [](const std::string& svg) {
        const size_t at = svg.find("#", svg.find("<g stroke="));
        return at == std::string::npos ? std::string() : svg.substr(at, 7);
    };
    check(!colorOf(painted).empty() && colorOf(painted) == colorOf(inked), "which is its color there: " + colorOf(painted));
}

// Strokes that have colors of their own, and not that of their style.
void testColors()
{
    std::printf("-- strokes with their own colors\n");
    const GfVec3f red(0.7f, 0.05f, 0.02f), green(0.05f, 0.4f, 0.1f);
    const std::pair<Medium, const char*> media[] = {
        {Medium::kInk, "ink"},       {Medium::kPencil, "pencil"},         {Medium::kPastel, "pastel"},
        {Medium::kCrayon, "crayon"}, {Medium::kAirbrush, "airbrush"}, {Medium::kOil, "oil"},
        {Medium::kWatercolor, "watercolor"}};
    Strokes one;
    add(GfVec2d(60, 150), GfVec2d(580, 150), 24.0f, &one);
    for (const auto& [medium, name] : media)
    {
        StyleSettings settings = oil(24.0f);
        settings.line.medium = medium;
        settings.line.oil.relief = 1.0f;
        StyleSettings inRed = settings;
        inRed.line.color = red;
        Strokes own = one;
        own.strokes[0].color = red;
        const GfRect2i start(GfVec2i(40, 120), 120, 60);
        const Image expected = draw(one, inRed, start);
        check(draw(own, settings, start).color == expected.color && draw(one, settings, start).color != expected.color,
              std::string(name) + " looks as if its style had the color");
    }

    // Two that cross: the one that comes later lies on top, whatever its color is.
    Strokes cross;
    add(GfVec2d(200, 150), GfVec2d(440, 150), 30.0f, &cross);
    add(GfVec2d(320, 60), GfVec2d(320, 240), 30.0f, &cross);
    StyleSettings ink = oil(30.0f);
    ink.line.medium = Medium::kInk;
    const auto colorAt = [&](const Image& image, int x, int y) {
        return GfVec3f(at(image, x, y)[0], at(image, x, y)[1], at(image, x, y)[2]);
    };
    for (const auto& [below, above] : {std::pair(red, green), std::pair(green, red)})
    {
        cross.strokes[0].color = below;
        cross.strokes[1].color = above;
        const Image image = draw(cross, ink);
        check(colorAt(image, 320, 150) == above && colorAt(image, 220, 150) == below, "the later one lies on top");
    }
    cross.strokes[1].color.reset();
    check(colorAt(draw(cross, ink), 320, 150) == ink.line.color, "also if it has the color of its style");

    // With one color they are one area, and with two each is transparent by itself.
    ink.line.opacity = 0.5f;
    cross.strokes[0].color = cross.strokes[1].color = red;
    check(isNear(double(at(draw(cross, ink), 320, 150)[3]), 0.5, 1e-6), "two of one color look like one");
    cross.strokes[1].color = green;
    check(isNear(double(at(draw(cross, ink), 320, 150)[3]), 0.75, 1e-6), "two of two colors do not");

    // Watercolor: where they meet, both pigments lie.
    StyleSettings wash = oil(30.0f);
    wash.line.medium = Medium::kWatercolor;
    const Image wet = draw(cross, wash, GfRect2i(GfVec2i(210, 80), 160, 100));
    const GfVec3f left = colorAt(wet, 230, 150), low = colorAt(wet, 320, 90), both = colorAt(wet, 320, 150);
    check(left[0] > left[1] && low[1] > low[0], "each wash has its color");
    check(at(wet, 320, 150)[3] > std::max(at(wet, 230, 150)[3], at(wet, 320, 90)[3]) &&
              std::max(both[0], both[1]) < std::max(left[0], low[1]) + 0.2f,
          "and is darker where they lie over each other");

    // In a file each says its color, and only if it has one.
    const auto count = [](const std::string& text, const std::string& what) {
        int found = 0;
        for (size_t i = text.find(what); i != std::string::npos; i = text.find(what, i + 1))
            ++found;
        return found;
    };
    ink.line.opacity = 1.0f;
    cross.strokes[1].color.reset();
    const std::string file = toSvg(cross, table(ink), kWindow, 0.1);
    StyleSettings all = ink;
    all.line.color = red;
    const std::string inRed = toSvg(one, table(all), kWindow, 0.1);
    const size_t from = inRed.find("stroke=\"#");
    const std::string hex = inRed.substr(from, 16);
    check(from != std::string::npos && count(file, hex) == 1 && count(file, "stroke=\"#") == 2 &&
              file.find("<path " + hex) != std::string::npos,
          "a file has the color at its path: " + hex);
    // Dashes as well, whether they are lines or, where they are not as wide as their style, filled shapes.
    StyleSettings dashed = ink;
    dashed.line.dashes = {3.0f, 1.0f};
    Strokes dashes = one;
    dashes.strokes[0].color = red;
    const std::string filled = toSvg(dashes, table(dashed), kWindow, 0.1);
    dashed.line.width = 24.0f;
    const std::string lines = toSvg(dashes, table(dashed), kWindow, 0.1);
    check(count(lines, hex) == 1 && count(lines, "stroke=\"#") == 2 && count(filled, "fill=" + hex.substr(7)) == 1,
          "also of dashes");
}

}  // namespace

int main()
{
    testPaper();
    testSheet();
    testBrush();
    testRelief();
    testStyles();
    testColors();
    std::printf("%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
