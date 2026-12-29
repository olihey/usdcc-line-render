// Watercolor: the pigments, the water that carries them, and washes under a picture. Without Hydra.
#include "core/pencil.h"
#include "core/rasterizer.h"
#include "core/svg.h"
#include "core/wash.h"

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

Paper coldPressed()
{
    Paper paper;
    paper.kind = PaperKind::kColdPressed;
    paper.grain = 6.0f;
    return paper;
}

StyleSettings watercolor(float width)
{
    StyleSettings settings;
    settings.line.width = width;
    settings.line.medium = Medium::kWatercolor;
    settings.line.color = GfVec3f(0.2f, 0.3f, 0.7f);
    settings.paper = coldPressed();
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

// What an amount of a pigment looks like on a ground.
GfVec3f onGround(const Pigment& pigment, double amount, double ground)
{
    GfVec3f color;
    for (int i = 0; i < 3; ++i)
    {
        double reflect = 0.0, through = 1.0;
        layerOf(amount * double(pigment.absorb[i]), amount * double(pigment.scatter[i]), &reflect, &through);
        color[i] = float(reflect + through * through * ground / (1.0 - reflect * ground));
    }
    return color;
}

void testPigments()
{
    std::printf("-- pigments\n");
    for (const GfVec3f& color : {GfVec3f(0.2f, 0.3f, 0.7f), GfVec3f(0.8f, 0.1f, 0.05f), GfVec3f(0.5f),
                                 GfVec3f(0.9f, 0.8f, 0.1f), GfVec3f(0.03f, 0.05f, 0.04f)})
    {
        const Pigment pigment = pigmentOf(color, 0.5f);
        const GfVec3f white = onGround(pigment, 1.0, 1.0), black = onGround(pigment, 1.0, 0.0);
        const GfVec3f thin = onGround(pigment, 0.3, 1.0), thick = onGround(pigment, 3.0, 1.0);
        bool isColor = true, isClear = true, isOrdered = true;
        for (int i = 0; i < 3; ++i)
        {
            isColor = isColor && isNear(white[i], color[i], 0.005);
            isClear = isClear && isNear(black[i], 0.1 * color[i], 0.005);
            isOrdered = isOrdered && thin[i] > white[i] && white[i] > thick[i] && thick[i] >= 0.0f && thin[i] < 1.0f;
        }
        const std::string name = std::to_string(color[0]) + " " + std::to_string(color[1]) + " " + std::to_string(color[2]);
        check(isColor, "an even wash on white has its color: " + name);
        check(isClear && isOrdered, "it shows little over black, and more of it is darker");
    }
    double reflect = 1.0, through = 0.0;
    layerOf(0.0, 0.0, &reflect, &through);
    check(isNear(reflect, 0.0, 1e-6) && isNear(through, 1.0, 1e-6), "no pigment changes nothing");
}

// A strip of wash from left to right, as a brush of this width leaves it, and how much pigment that was. Or from
// the bottom to the top, with x and y the other way around.
double layStrip(Wash* wash, const Watercolor& look, float width, int y, int fromX = 60, int toX = 580,
                size_t pigment = 0, bool isUpright = false)
{
    double laid = 0.0;
    const int half = int(width / 2.0f) + 2;
    for (int row = y - half; row <= y + half; ++row)
        for (int x = fromX - half; x < toX + half; ++x)
        {
            const double along = std::clamp(double(x) + 0.5 - fromX, 0.0, double(toX - fromX));
            const double side = double(row) + 0.5 - y;
            BrushTouch touch;
            touch.along = along;
            touch.length = double(toX - fromX);
            touch.side = side;
            touch.half = 0.5 * double(width);
            touch.distance = std::hypot(double(x) + 0.5 - (fromX + along), side);
            touch.coverage = std::clamp(touch.half - touch.distance + 0.5, 0.0, 1.0);
            touch.key = 7;
            if (touch.coverage > 0.0)
                laid += double(wash->lay(isUpright ? row : x, isUpright ? x : row, pigment, look, 1.0, touch));
        }
    return laid;
}

void testWater()
{
    std::printf("-- water\n");
    const std::shared_ptr<const Sheet> sheet = findSheet(coldPressed());
    const Pigment grey = pigmentOf(GfVec3f(0.5f), 0.5f);
    const double absorbs = double(grey.absorb[0] + grey.absorb[1] + grey.absorb[2]);
    const auto total = [&](const Wash& wash) {
        double sum = 0.0;
        for (int y = 0; y < kHeight; ++y)
            for (int x = 0; x < kWidth; ++x)
                sum += double(wash.pigmentAt(x, y));
        return sum / absorbs;
    };
    // The pigment of each row across a strip, as a part of an even wash.
    const auto across = [&](const Wash& wash, int y, int half) {
        std::vector<double> rows;
        for (int row = y - half; row <= y + half; ++row)
        {
            double sum = 0.0;
            for (int x = 120; x < 520; ++x)
                sum += double(wash.pigmentAt(x, row)) / absorbs / 400.0;
            rows.push_back(sum);
        }
        return rows;
    };

    Wash wash(sheet, 0, 0, kWidth - 1, kHeight - 1);
    wash.begin({grey});
    const double laid = layStrip(&wash, Watercolor(), 30.0f, 150);
    check(wash.dry({}), "a coat dries");
    check(wash.steps() > 20 && wash.steps() <= 320, "in this many steps: " + std::to_string(wash.steps()));
    check(isNear(total(wash), laid, 1e-3 * laid), "and leaves all of its pigment: " + std::to_string(total(wash) / laid));
    const std::vector<double> rows = across(wash, 150, 18);
    const double middle = (rows[16] + rows[17] + rows[18] + rows[19] + rows[20]) / 5.0;
    const double border = std::max({rows[3], rows[4], rows[5]}), other = std::max({rows[31], rows[32], rows[33]});
    check(border > 1.2 * middle && other > 1.2 * middle,
          "most of it along the borders: " + std::to_string(border) + " and " + std::to_string(other) + " to " +
              std::to_string(middle));
    check(rows[0] == 0.0 && rows[1] == 0.0 && rows[36] == 0.0, "and none beyond them");
    check(wash.pigmentAt(300, 40) == 0.0f, "nor anywhere else");

    Wash again(sheet, 0, 0, kWidth - 1, kHeight - 1);
    again.begin({grey});
    layStrip(&again, Watercolor(), 30.0f, 150);
    again.dry({});
    bool isSame = true;
    for (int y = 120; y < 180; ++y)
        for (int x = 0; x < kWidth; ++x)
            isSame = isSame && again.pigmentAt(x, y) == wash.pigmentAt(x, y);
    check(isSame, "the same each time");

    // Another coat lies on the dry one and does not move it.
    again.begin({grey});
    layStrip(&again, Watercolor(), 30.0f, 150, 300, 500);
    again.dry({});
    bool isMore = true, isLeft = true;
    for (int y = 130; y < 170; ++y)
        for (int x = 60; x < 580; ++x)
        {
            isMore = isMore && again.pigmentAt(x, y) >= wash.pigmentAt(x, y);
            isLeft = isLeft && (x > 270 || again.pigmentAt(x, y) == wash.pigmentAt(x, y));
        }
    check(isMore && isLeft && again.pigmentAt(400, 150) > 1.5f * wash.pigmentAt(400, 150), "a coat over a dry one");

    int narrow = 0;
    {
        Wash thin(sheet, 0, 0, kWidth - 1, kHeight - 1);
        thin.begin({grey});
        layStrip(&thin, Watercolor(), 8.0f, 150);
        thin.dry({});
        narrow = thin.steps();
    }
    check(narrow < wash.steps(), "a thin line dries sooner: " + std::to_string(narrow));

    Wash stopped(sheet, 0, 0, kWidth - 1, kHeight - 1);
    stopped.begin({grey});
    layStrip(&stopped, Watercolor(), 30.0f, 150);
    int asked = 0;
    check(!stopped.dry([&] { return ++asked > 3; }) && stopped.steps() < wash.steps(), "it can be stopped");

    // A stroke that crosses while both are wet takes pigment along. Its own can't be seen here.
    Wash crossed(sheet, 0, 0, kWidth - 1, kHeight - 1);
    crossed.begin({grey, Pigment()});
    const double first = layStrip(&crossed, Watercolor(), 30.0f, 150);
    layStrip(&crossed, Watercolor(), 30.0f, 320, 30, 270, 1, true);
    crossed.dry({});
    double carried = 0.0, furthest = 0.0;
    for (int y = 0; y < kHeight; ++y)
        for (int x = 300; x < 340; ++x)
            if (std::abs(y - 150) > 18 && double(crossed.pigmentAt(x, y)) > 0.05 * absorbs)
            {
                carried += double(crossed.pigmentAt(x, y)) / absorbs;
                furthest = std::max(furthest, double(std::abs(y - 150)) - 15.0);
            }
    check(carried > 1.0 && furthest > 5.0 && furthest < 60.0,
          "water of another stroke takes pigment along: " + std::to_string(carried) + " of it, as far as " +
              std::to_string(furthest) + " pixels");
    check(isNear(total(crossed), first, 1e-3 * first), "and none is lost");

    std::printf("-- granulation\n");
    // How much pigment and the height of the paper have to do with each other inside a strip.
    const auto withPaper = [&](float granulation) {
        Wash grainy(sheet, 0, 0, kWidth - 1, kHeight - 1);
        grainy.begin({pigmentOf(GfVec3f(0.5f), granulation)});
        layStrip(&grainy, Watercolor(), 40.0f, 150);
        grainy.dry({});
        double n = 0.0, sumP = 0.0, sumH = 0.0, sumPP = 0.0, sumHH = 0.0, sumPH = 0.0;
        for (int y = 140; y < 160; ++y)
            for (int x = 120; x < 520; ++x)
            {
                const double p = double(grainy.pigmentAt(x, y)), h = partBelow(sheet->at(x, y));
                n += 1.0, sumP += p, sumH += h, sumPP += p * p, sumHH += h * h, sumPH += p * h;
            }
        return (sumPH - sumP * sumH / n) / std::sqrt((sumPP - sumP * sumP / n) * (sumHH - sumH * sumH / n));
    };
    const double none = withPaper(0.0f), all = withPaper(1.0f);
    check(all < -0.4 && all < none - 0.1,
          "pigment that granulates lies in the hollows: " + std::to_string(all) + " to " + std::to_string(none));
}

void testBrush()
{
    std::printf("-- a brush\n");
    StyleSettings settings = watercolor(24.0f);
    Strokes strokes;
    add(GfVec2d(40, 150), GfVec2d(600, 150), 24.0f, &strokes);
    const Image wet = draw(strokes, settings);
    bool isColor = true;
    for (size_t p = 0; p < wet.color.size(); p += 4)
        for (int i = 0; i < 3; ++i)
            isColor = isColor && wet.color[p + i] >= 0.0f && wet.color[p + i] <= wet.color[p + 3] &&
                      wet.color[p + 3] <= 1.0f;
    check(isColor, "a picture has colors that are some");
    check(meanOf(wet, 3, 80, 560, 143, 157) > 0.5 && meanOf(wet, 3, 0, kWidth, 0, 120) == 0.0,
          "a stroke, and nothing beside it");
    check(draw(strokes, settings).color == wet.color, "the same each time");
    check(wet.primId[size_t(150) * kWidth + 300] == 3 + kCrease && wet.primId[size_t(60) * kWidth + 300] == -1,
          "which can be picked");

    // On the paper it has the colors it had without it.
    StyleSettings shown = settings;
    shown.paper.show = true;
    shown.paper.grain = 0.2f;
    settings.paper.grain = 0.2f;
    const Image clear = draw(strokes, settings), sheet = draw(strokes, shown);
    double worst = 0.0;
    bool isOpaque = true;
    for (int y = 0; y < kHeight; ++y)
        for (int x = 0; x < kWidth; ++x)
        {
            isOpaque = isOpaque && at(sheet, x, y)[3] == 1.0f;
            for (int i = 0; i < 3; ++i)
                worst = std::max(worst, std::abs(double(at(clear, x, y)[i]) +
                                                 (1.0 - double(at(clear, x, y)[3])) * double(shown.paper.color[i]) -
                                                 double(at(sheet, x, y)[i])));
        }
    check(isOpaque && worst < 0.03, "the same on the sheet as over its color: " + std::to_string(worst));
    const float* const middle = at(sheet, 300, 150);
    check(middle[2] > middle[0] + 0.1f && middle[2] < shown.paper.color[2], "which the wash filters");
    settings.paper.grain = 6.0f;

    const auto cover = [](const Image& image, int fromX, int toX) { return meanOf(image, 3, fromX, toX, 143, 157); };
    settings.line.watercolor.load = 0.6f;
    const Image dry = draw(strokes, settings);
    float least = 1.0f;
    for (int x = 80; x < 560; ++x)
        for (int y = 143; y < 157; ++y)
            least = std::min(least, at(dry, x, y)[3]);
    check(cover(dry, 80, 560) < 0.8 * cover(wet, 80, 560) && least == 0.0f,
          "a brush that is nearly dry skips the hollows: " + std::to_string(cover(dry, 80, 560) / cover(wet, 80, 560)));
    settings.line.watercolor.load = 1.0f;
    settings.line.watercolor.runOut = 0.6f;
    const Image spent = draw(strokes, settings);
    check(cover(spent, 400, 560) < 0.8 * cover(spent, 80, 240) && isNear(cover(wet, 400, 560), cover(wet, 80, 240), 0.05),
          "and one that runs out leaves less at the end");
    settings.line.watercolor.runOut = 0.0f;

    settings.line.opacity = 0.3f;
    const Image pale = draw(strokes, settings);
    check(cover(pale, 80, 560) < 0.7 * cover(wet, 80, 560) && cover(pale, 80, 560) > 0.1,
          "less pigment in the water is a paler wash: " + std::to_string(cover(pale, 80, 560) / cover(wet, 80, 560)));
}

// A brush whose hairs part.
void testHairs()
{
    std::printf("-- hairs\n");
    StyleSettings settings = watercolor(30.0f);
    settings.paper = Paper();
    settings.line.watercolor.runOut = 0.6f;
    Strokes strokes;
    add(GfVec2d(40, 150), GfVec2d(600, 150), 30.0f, &strokes);
    const Image even = draw(strokes, settings);
    settings.line.watercolor.bristles = 0.8f;
    const Image parted = draw(strokes, settings);
    check(draw(strokes, settings).color == parted.color, "the same each time");
    const auto cover = [](const Image& image, int fromX, int toX) { return meanOf(image, 3, fromX, toX, 138, 162); };
    check(cover(parted, 80, 200) > 0.3 && cover(parted, 440, 560) < 0.6 * cover(parted, 80, 200) &&
              cover(parted, 440, 560) < 0.8 * cover(even, 440, 560),
          "hairs part where the brush gets dry: " + std::to_string(cover(parted, 80, 200)) + ", " +
              std::to_string(cover(parted, 440, 560)));
    // Means over 12 pixels, which the paper does not show in.
    double along = 0.0, across = 0.0;
    for (int x = 320; x < 500; x += 12)
        for (int y = 140; y < 156; y += 4)
        {
            const double here = meanOf(parted, 3, x, x + 12, y, y + 2);
            along += std::abs(meanOf(parted, 3, x + 12, x + 24, y, y + 2) - here);
            across += std::abs(meanOf(parted, 3, x, x + 12, y + 4, y + 6) - here);
        }
    check(across > 1.3 * along, "in streaks along the stroke: " + std::to_string(across / along));
    check(meanOf(parted, 3, 0, kWidth, 0, 130) == 0.0, "and nothing beside it");

    // The dry end of one line on the wet start of another.
    Strokes wet;
    add(GfVec2d(560, 40), GfVec2d(560, 290), 30.0f, &wet);
    const double before = meanOf(draw(wet, settings), 3, 552, 568, 142, 158);
    Strokes both = wet;
    add(GfVec2d(40, 150), GfVec2d(600, 150), 30.0f, &both);
    const double after = meanOf(draw(both, settings), 3, 552, 568, 142, 158);
    check(after > 0.98 * before, "a dry stroke takes nothing from a wet one: " + std::to_string(before) + ", " +
                                     std::to_string(after));
}

void testCoats()
{
    std::printf("-- coats\n");
    // Two colors that cross: creases in blue, an outline in yellow.
    StyleSettings settings = watercolor(22.0f);
    settings.paper.show = true;
    settings.types[size_t(kLineOutline)].color = GfVec3f(0.9f, 0.75f, 0.1f);
    Strokes blue, yellow, both;
    add(GfVec2d(40, 150), GfVec2d(600, 150), 22.0f, &blue);
    add(GfVec2d(320, 30), GfVec2d(320, 270), 22.0f, &yellow, kOutline);
    add(GfVec2d(40, 150), GfVec2d(600, 150), 22.0f, &both);
    add(GfVec2d(320, 30), GfVec2d(320, 270), 22.0f, &both, kOutline);
    const Image first = draw(blue, settings), second = draw(yellow, settings), glazed = draw(both, settings);
    // How much two pictures differ at most in a box.
    const auto differ = [](const Image& a, const Image& b, int fromX, int toX, int fromY, int toY) {
        double worst = 0.0;
        for (int y = fromY; y < toY; ++y)
            for (int x = fromX; x < toX; ++x)
                for (int i = 0; i < 3; ++i)
                    worst = std::max(worst, std::abs(double(at(a, x, y)[i]) - double(at(b, x, y)[i])));
        return worst;
    };
    check(differ(glazed, first, 0, 300, 100, 200) == 0.0 && differ(glazed, second, 300, 340, 0, 130) == 0.0,
          "a coat over a dry one leaves it as it was");
    const float* const crossing = at(glazed, 320, 150);
    check(crossing[2] < at(second, 320, 150)[2] + 0.02f && crossing[0] < at(second, 320, 150)[0] &&
              crossing[0] < at(first, 320, 150)[0] + 0.02f,
          "and both filter the light where they cross");

    settings.types[size_t(kLineOutline)].wetInWet = true;
    const Image wet = draw(both, settings);
    check(differ(wet, glazed, 280, 360, 110, 190) > 0.05, "wet in wet they run into each other");
    check(differ(wet, glazed, 0, 200, 100, 200) < 0.01 && differ(wet, glazed, 300, 340, 0, 60) < 0.01,
          "but not far");

    std::printf("-- under the lines\n");
    StyleSettings mixed = watercolor(22.0f);
    mixed.paper.show = true;
    mixed.types[size_t(kLineOutline)].medium = Medium::kInk;
    mixed.types[size_t(kLineOutline)].color = GfVec3f(1.0f, 0.0f, 0.0f);
    mixed.types[size_t(kLineOutline)].width = 8.0f;
    Strokes crossed;
    add(GfVec2d(320, 30), GfVec2d(320, 270), 8.0f, &crossed, kOutline);
    add(GfVec2d(40, 150), GfVec2d(600, 150), 22.0f, &crossed);
    const Image inked = draw(crossed, mixed);
    bool isRed = true;
    for (int y = 40; y < 260; ++y)
        isRed = isRed && at(inked, 320, y)[0] == 1.0f && at(inked, 320, y)[2] == 0.0f;
    check(isRed && at(inked, 200, 150)[2] > at(inked, 200, 150)[0], "ink lies over a wash, whichever is drawn first");
}

void testStyles()
{
    std::printf("-- styles\n");
    StyleSettings settings = watercolor(12.0f);
    check(table(settings).hasHand(), "watercolor is never a plain line");
    LineStyle a = settings.line, b = a;
    check(a.hasHandOf(b), "the same paint");
    b.watercolor.granulation = 0.9f;
    check(!a.hasHandOf(b), "another one");
    settings.types[size_t(kLineOutline)].granulation = 0.9f;
    settings.types[size_t(kLineBorder)].medium = Medium::kInk;
    size_t layers = 0;
    for (const StyleLayer& layer : table(settings).layers())
    {
        ++layers;
        check(!layer.buildup, "a layer whose strokes are wet together");
    }
    check(layers == 4, "a layer for each paint between the others: " + std::to_string(layers));

    std::printf("-- in a file\n");
    Strokes strokes;
    add(GfVec2d(10, 100), GfVec2d(630, 100), 12.0f, &strokes);
    StyleSettings pale = watercolor(12.0f);
    pale.line.opacity = 0.4f;
    const std::string svg = toSvg(strokes, table(pale), kWindow, 0.1);
    const size_t opacity = svg.find(" opacity=\"");
    check(svg.find("<g stroke=\"#") != std::string::npos && opacity != std::string::npos &&
              isNear(std::atof(svg.c_str() + opacity + 10), 0.4, 0.01),
          "a line has its color, and is as clear as its wash is pale");
}

}  // namespace

int main()
{
    testPigments();
    testWater();
    testBrush();
    testHairs();
    testCoats();
    testStyles();
    std::printf("%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
