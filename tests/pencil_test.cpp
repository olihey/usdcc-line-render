// The pencil and its paper, without Hydra.
#include "core/pencil.h"
#include "core/rasterizer.h"
#include "core/svg.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

using namespace pxr;
using namespace usdcc_npr;

namespace {

constexpr int kWidth = 640, kHeight = 300;
const int kCrease = StyleTable::index(kLineCrease, false);
const int kOutline = StyleTable::index(kLineOutline, false);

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

StyleSettings pencil(float width)
{
    StyleSettings settings;
    settings.line.width = width;
    settings.line.medium = Medium::kPencil;
    return settings;
}

// A straight line. On its object it goes from `place` on along the x axis, a unit for each pixel.
void add(const GfVec2d& a, const GfVec2d& b, float width, Strokes* strokes, int style = kCrease, double place = 0.0)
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
        point.place = GfVec4d(place + length * t, 0.0, 0.0, 1.0);
        strokes->points.push_back(point);
    }
    stroke.end = strokes->points.size();
    strokes->strokes.push_back(stroke);
}

Image draw(const Strokes& strokes, const StyleSettings& settings)
{
    Image image;
    image.reset(kWidth, kHeight);
    rasterize(strokes, table(settings), GfRect2i(GfVec2i(0), kWidth, kHeight), &image);
    return image;
}

double alphaAt(const Image& image, int x, int y)
{
    return double(image.color[4 * (size_t(y) * size_t(image.width) + size_t(x)) + 3]);
}

double sumOf(const Image& image, int fromY = 0, int toY = kHeight)
{
    double sum = 0.0;
    for (int y = fromY; y < toY; ++y)
        for (int x = 0; x < image.width; ++x)
            sum += alphaAt(image, x, y);
    return sum;
}

void testPaper()
{
    std::printf("-- paper\n");
    for (const float grain : {0.3f, 1.5f, 6.0f, 60.0f})
    {
        Paper paper;
        paper.grain = grain;
        const Sheet sheet(paper);
        double sum = 0.0, squares = 0.0;
        const int count = 1500;
        for (int y = 0; y < count; ++y)
            for (int x = 0; x < count; ++x)
            {
                const double height = sheet.at(x - 700, y - 300).height;
                sum += height;
                squares += height * height;
            }
        const double lost = sheet.at(0, 0).lost, all = squares / (count * count) + lost * lost;
        check(isNear(sum / (count * count), 0.0, 0.05) && isNear(all, 1.0, 0.1),
              "grain of " + std::to_string(grain) + " pixels, and what is lost of it: " + std::to_string(all));
    }
    Paper paper;
    const std::shared_ptr<const Sheet> sheet = findSheet(paper);
    check(findSheet(paper) == sheet, "the same sheet again");
    paper.seed = 1;
    check(findSheet(paper) != sheet, "and another one");
}

void testTone()
{
    std::printf("-- tone\n");
    for (const bool isOnLines : {false, true})
        for (const float touch : {0.1f, 0.4f, 0.8f})
        {
            StyleSettings settings = pencil(24.0f);
            settings.line.pencil.touch = touch;
            settings.paper.isOnLines = isOnLines;
            // What a line of this width leaves, by the formula that SVG files use.
            const double expected = pencilTone(settings.line.pencil);
            double worst = 0.0;
            for (const float grain : {0.3f, 1.0f, 2.0f, 5.0f})
            {
                settings.paper.grain = grain;
                Strokes strokes;
                for (int i = 0; i < 8; ++i)
                    add(GfVec2d(-20, 20 + 36 * i), GfVec2d(kWidth + 20, 20 + 36 * i), 24.0f, &strokes, kCrease,
                        1000.0 * i);
                const double tone = sumOf(draw(strokes, settings)) / (8.0 * kWidth * 24.0);
                worst = std::max(worst, std::abs(tone - expected));
            }
            check(worst < 0.02, "touch " + std::to_string(touch) + (isOnLines ? " on lines" : " on paper") + ": " +
                                    std::to_string(expected) + ", at most " + std::to_string(worst) + " off");
        }

    StyleSettings settings = pencil(8.0f);
    const auto lineOf = [&](float width) {
        Strokes strokes;
        add(GfVec2d(10, 100), GfVec2d(630, 100), width, &strokes);
        return sumOf(draw(strokes, settings)) / double(width);
    };
    check(lineOf(4.0f) < 0.6 * lineOf(8.0f), "where a hand makes a line thinner it is lighter too");
    settings.line.pencil.darkness = 0.44f;
    const double half = lineOf(8.0f);
    settings.line.pencil.darkness = 0.88f;
    check(isNear(lineOf(8.0f), 2.0 * half, 0.05 * half), "half as dark");
}

void testCoats()
{
    std::printf("-- one over the other\n");
    StyleSettings settings = pencil(30.0f);
    settings.paper.grain = 6.0f;
    std::vector<double> sums;
    double darkest = 0.0, white = 0.0;
    for (const int coats : {1, 2, 3, 40})
    {
        Strokes strokes;
        for (int i = 0; i < coats; ++i)
            add(GfVec2d(10, 100), GfVec2d(630, 100), 30.0f, &strokes);
        const Image image = draw(strokes, settings);
        sums.push_back(sumOf(image));
        darkest = white = 0.0;
        for (int x = 20; x < 620; ++x)
        {
            darkest = std::max(darkest, alphaAt(image, x, 100));
            white += alphaAt(image, x, 100) < 0.2 ? 1.0 / 600.0 : 0.0;
        }
    }
    check(sums[1] > 1.1 * sums[0] && sums[2] > sums[1], "darker each time");
    check(sums[2] - sums[1] < sums[1] - sums[0], "but by less");
    check(darkest < 0.95, "never black: " + std::to_string(darkest));
    check(white > 0.05, "and the hollows stay white: " + std::to_string(white));

    // Ink in the same picture does not notice.
    StyleSettings ink = settings;
    ink.types[size_t(kLineOutline)].medium = Medium::kInk;
    Strokes strokes;
    add(GfVec2d(10, 200), GfVec2d(630, 220), 5.0f, &strokes, kOutline);
    const Image alone = draw(strokes, ink);
    add(GfVec2d(10, 60), GfVec2d(630, 60), 30.0f, &strokes);
    const Image both = draw(strokes, ink);
    check(sumOf(alone, 150) > 0.0 && sumOf(alone, 150) == sumOf(both, 150) && sumOf(both, 0, 150) > 0.0,
          "ink beside it stays as it is");
    check(isNear(sumOf(alone, 150), 5.0 * 620.3 + 0.25 * M_PI * 25.0, 10.0), "and even");
}

// How alike two rows of numbers are: 1 is the same, 0 has nothing in common.
double likeness(std::vector<double> a, std::vector<double> b)
{
    for (std::vector<double>* const row : {&a, &b})
    {
        double mean = 0.0;
        for (const double value : *row)
            mean += value / double(row->size());
        for (double& value : *row)
            value -= mean;
    }
    double ab = 0.0, aa = 0.0, bb = 0.0;
    for (size_t i = 0; i < a.size(); ++i)
    {
        ab += a[i] * b[i];
        aa += a[i] * a[i];
        bb += b[i] * b[i];
    }
    return ab / std::sqrt(aa * bb);
}

void testMotion()
{
    std::printf("-- in motion\n");
    // The middle of a line of 8 pixels, in its own coordinates.
    const auto grainOf = [](const StyleSettings& settings, const GfVec2d& from, double angle, double zoom,
                            const std::function<void(Strokes*)>& more) {
        const GfVec2d along(std::cos(angle), std::sin(angle)), side(-along[1], along[0]);
        Strokes strokes;
        if (more)
            more(&strokes);
        add(from, from + along * 500.0 * zoom, 8.0f, &strokes);
        for (size_t i = strokes.strokes.back().begin; i < strokes.points.size(); ++i)
            strokes.points[i].place[0] /= zoom;
        const Image image = draw(strokes, settings);
        std::vector<double> grain;
        for (int s = 10; s < 490; ++s)
            for (int v = -2; v <= 2; ++v)
            {
                const GfVec2d p = from + along * (s * zoom) + side * double(v) - GfVec2d(0.5);
                const int x = int(p[0]), y = int(p[1]);
                const double fx = p[0] - x, fy = p[1] - y;
                grain.push_back((alphaAt(image, x, y) * (1 - fx) + alphaAt(image, x + 1, y) * fx) * (1 - fy) +
                                (alphaAt(image, x, y + 1) * (1 - fx) + alphaAt(image, x + 1, y + 1) * fx) * fy);
            }
        return grain;
    };
    StyleSettings settings = pencil(8.0f);
    settings.paper.grain = 3.0f;
    const auto alike = [&] {
        return likeness(grainOf(settings, GfVec2d(30, 40), 0.3, 1.0, nullptr),
                        grainOf(settings, GfVec2d(36.4, 51.7), 0.32, 1.0, nullptr));
    };
    const double onPaper = alike();
    settings.paper.isOnLines = true;
    const double onLines = alike();
    check(onPaper < 0.3, "grain on the paper stays behind when a line moves: " + std::to_string(onPaper));
    check(onLines > 0.9, "grain on the lines goes with it: " + std::to_string(onLines));

    // Lines come and go from frame to frame, so the number of a line may not matter.
    const std::vector<double> alone = grainOf(settings, GfVec2d(30, 40), 0.3, 1.0, nullptr);
    const std::vector<double> later = grainOf(settings, GfVec2d(30, 40), 0.3, 1.0, [](Strokes* strokes) {
        add(GfVec2d(10, 280), GfVec2d(300, 280), 8.0f, strokes);
    });
    check(alone == later, "whatever else is in the picture");

    double least = 1.0;
    std::vector<double> last = alone;
    for (int i = 1; i <= 24; ++i)
    {
        const std::vector<double> next = grainOf(settings, GfVec2d(30, 40), 0.3, std::exp2(-i / 24.0), nullptr);
        least = std::min(least, likeness(last, next));
        last = next;
    }
    check(least > 0.8, "a zoom changes it bit by bit: " + std::to_string(least));

    settings.paper.seed = 1;
    check(likeness(alone, grainOf(settings, GfVec2d(30, 40), 0.3, 1.0, nullptr)) < 0.2, "another seed is another sheet");
    // Without a place on an object there is still paper.
    Strokes lost;
    add(GfVec2d(10, 100), GfVec2d(630, 100), 8.0f, &lost);
    for (StrokePoint& point : lost.points)
        point.place = GfVec4d(0.0);
    check(sumOf(draw(lost, settings)) > 500.0, "a line without a place is drawn all the same");
}

void testStyles()
{
    std::printf("-- styles\n");
    StyleSettings settings = pencil(3.0f);
    check(table(settings).hasHand(), "a pencil is never a plain line");
    LineStyle a = settings.line, b = a;
    check(a.hasHandOf(b), "the same pencil");
    b.pencil.touch = 0.3f;
    check(!a.hasHandOf(b), "another one");
    a.medium = b.medium = Medium::kInk;
    check(a.hasHandOf(b) && !a.isByHand(), "which ink does not care about");
    settings.types[size_t(kLineOutline)].darkness = 0.5f;
    settings.types[size_t(kLineBorder)].medium = Medium::kInk;
    size_t layers = 0;
    for (const StyleLayer& layer : table(settings).layers())
    {
        ++layers;
        check(layer.buildup == (layer.medium == Medium::kPencil), "a layer");
    }
    check(layers == 4, "a layer for each pencil between the others: " + std::to_string(layers));

    std::printf("-- in a file\n");
    Strokes strokes;
    add(GfVec2d(10, 100), GfVec2d(630, 100), 3.0f, &strokes);
    add(GfVec2d(10, 200), GfVec2d(630, 200), 3.0f, &strokes);
    const std::string svg = toSvg(strokes, table(settings), GfRect2i(GfVec2i(0), kWidth, kHeight), 0.1);
    size_t marks = 0;
    double opacity = 0.0;
    for (size_t at = svg.find(" opacity=\""); at != std::string::npos; at = svg.find(" opacity=\"", at + 1), ++marks)
        opacity = std::atof(svg.c_str() + at + 10);
    check(marks == 2, "each line has its own opacity");
    check(isNear(opacity, pencilTone(settings.line.pencil), 0.01), "which is the pencil's: " + std::to_string(opacity));
}

}  // namespace

int main()
{
    testPaper();
    testTone();
    testCoats();
    testMotion();
    testStyles();
    std::printf("%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
