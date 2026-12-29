// The test card, drawn by the pencil, and what else helps to look at pictures.
//   card draw <out.png> [<pencil>] [<steady>]  the card; "steady" leaves out the hand's pressure
//   card over <in.png> <out.png>               a picture of lines on white paper
//   card motion <frame.png>...                 how much changes from one picture to the next
#include "lead.h"
#include "picture.h"

#include "core/hand.h"
#include "core/rasterizer.h"

#include <cstring>

using namespace pxr;
using namespace usdcc_npr;

namespace {

void add(const std::vector<GfVec2d>& mm, double ppmm, int style, Strokes* strokes, bool isClosed = false)
{
    Stroke stroke{strokes->points.size(), 0, style, strokes->strokes.size(), isClosed, false, false};
    float distance = 0.0f;
    for (size_t i = 0; i < mm.size(); ++i)
    {
        StrokePoint point;
        point.p = GfVec2f(mm[i] * ppmm);
        if (i > 0)
            distance += (point.p - strokes->points.back().p).GetLength();
        point.distance = distance;
        point.depth = 0.5f;
        point.width = 1.0f;
        // Each line is an object, as if seen from the front. A unit is a millimetre.
        point.primId = int(strokes->strokes.size());
        point.instanceId = point.elementId = 0;
        point.place = GfVec4d(mm[i][0], mm[i][1], 0.0, 1.0);
        strokes->points.push_back(point);
    }
    stroke.end = strokes->points.size();
    strokes->strokes.push_back(stroke);
}

// One table for each width, since a pencil's line gets wider with the pressure.
Image draw(const Lead& base, bool isSteady)
{
    const double ppmm = base.pixelsPerMm;
    Image image;
    image.reset(int(std::lround(90 * ppmm)), int(std::lround(86 * ppmm)));
    const GfRect2i window(GfVec2i(0), image.width, image.height);
    const auto stroke = [&](const std::vector<GfVec2d>& mm, double pressure, bool isClosed = false) {
        StyleSettings settings;
        LineStyle& line = settings.line;
        line.width = float((0.35 + 0.35 * pressure) * ppmm);
        line.taper = 6.0f;
        line.tip = 0.45f;
        line.wobble = 0.35f;
        line.wobbleLength = 45.0f;
        line.breakAngle = 45.0f;
        line.extend = 0.6f;
        line.pressure = isSteady ? 0.0f : 0.3f;
        Lead lead = base;
        lead.touch = pressure;
        lead.apply(&settings);
        StyleTable styles(settings, [](const SdfPath&) { return nullptr; });
        styles.add({});
        static int lines = 0;
        Strokes strokes;
        add(mm, ppmm, StyleTable::index(kLineCrease, false), &strokes, isClosed);
        for (StrokePoint& point : strokes.points)
            point.primId = lines;
        ++lines;
        drawByHand(styles, 1.0 / ppmm, &strokes);
        rasterize(strokes, styles, window, &image);
    };
    // Eight lines from light to heavy.
    for (int i = 0; i < 8; ++i)
        stroke({GfVec2d(5, 5 + 5 * i), GfVec2d(85, 5 + 5 * i)}, 0.12 + 0.12 * i);
    // Short ones, a square, a circle, and two directions over each other.
    for (int i = 0; i < 6; ++i)
        stroke({GfVec2d(6 + 3 * i, 62), GfVec2d(9 + 3 * i, 48)}, 0.55);
    stroke({GfVec2d(30, 48), GfVec2d(44, 48), GfVec2d(44, 62), GfVec2d(30, 62), GfVec2d(30, 48)}, 0.55, true);
    std::vector<GfVec2d> circle;
    for (int i = 0; i <= 90; ++i)
        circle.push_back(GfVec2d(57, 55) + 7.0 * GfVec2d(std::cos(i * M_PI / 45), std::sin(i * M_PI / 45)));
    stroke(circle, 0.55, true);
    for (int i = 0; i < 14; ++i)
        stroke({GfVec2d(69 + i, 63), GfVec2d(70 + i, 47)}, 0.45);
    for (int i = 0; i < 9; ++i)
        stroke({GfVec2d(68, 48.5 + 1.6 * i), GfVec2d(85, 49.5 + 1.6 * i)}, 0.45);
    // Filled by going to and fro.
    std::vector<GfVec2d> zigzag;
    for (int i = 0; i < 60; ++i)
        zigzag.push_back(GfVec2d(6 + 0.45 * i + (i % 2) * 1.5, i % 2 ? 68 : 81));
    for (size_t i = 0; i + 1 < zigzag.size(); ++i)
        stroke({zigzag[i], zigzag[i + 1]}, 0.35 + 0.3 * double(i) / 60.0);
    for (int i = 0; i < 5; ++i)
        stroke({GfVec2d(42, 69 + 3 * i), GfVec2d(62, 68 + 3 * i), GfVec2d(84, 71 + 3 * i)}, 0.3 + 0.12 * i);
    return image;
}

Picture onPaper(const Image& image)
{
    Picture picture(image.width, image.height);
    for (size_t p = 0; p < picture.values.size(); ++p)
        picture.values[p] = 1.0f - image.color[4 * p + 3];
    return picture;
}

// The change between frames, as a part of all the ink: pixel by pixel, and in blocks of 8 x 8 that no longer
// show the grain.
int motion(int count, char** names)
{
    Picture last;
    double fine = 0.0, coarse = 0.0, worst = 0.0;
    int steps = 0;
    for (int i = 0; i < count; ++i)
    {
        Picture frame;
        if (!readPicture(names[i], &frame))
            return 1;
        if (i > 0)
        {
            double ink = 0.0, pixels = 0.0, blocks = 0.0;
            for (int y = 0; y + 8 <= frame.height; y += 8)
                for (int x = 0; x + 8 <= frame.width; x += 8)
                {
                    double sum = 0.0;
                    for (int k = 0; k < 64; ++k)
                    {
                        const double now = 1.0 - frame.at(x + k % 8, y + k / 8);
                        const double change = now - (1.0 - last.at(x + k % 8, y + k / 8));
                        ink += now;
                        pixels += std::abs(change);
                        sum += change;
                    }
                    blocks += std::abs(sum);
                }
            fine += pixels / ink;
            coarse += blocks / ink;
            worst = std::max(worst, blocks / ink);
            ++steps;
        }
        last = frame;
    }
    std::printf("pixels %.3f  blocks %.3f, at most %.3f\n", fine / steps, coarse / steps, worst);
    return 0;
}

}  // namespace

int main(int count, char** words)
{
    const std::string what = count > 1 ? words[1] : "";
    if (what == "draw" && count > 2)
    {
        const bool isSteady = count > 4 && !std::strcmp(words[4], "steady");
        return writePicture(words[2], onPaper(draw(parseLead(count > 3 ? words[3] : ""), isSteady))) ? 0 : 1;
    }
    if (what == "motion" && count > 3)
        return motion(count - 2, words + 2);
    Picture picture;
    if (what == "over" && count > 3)
        return readPicture(words[2], &picture) && writePicture(words[3], picture) ? 0 : 1;
    std::fprintf(stderr, "card draw out.png [pencil] [steady] | card over in.png out.png | card motion frames\n");
    return 2;
}
