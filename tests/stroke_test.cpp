// Joins segments into strokes, takes away what others cover, joins what meets and cuts strokes into
// dashes, and checks every point of them.
#include "core/outline.h"
#include "core/overlap.h"
#include "core/rasterizer.h"
#include "core/stroke.h"

#include <pxr/base/arch/math.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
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

bool isNear(double a, double b) { return std::abs(a - b) < 1e-3; }

struct Corner
{
    int id;  // -1 for the end of a cut piece
    float x, y;
};

Segment segment(Corner a, Corner b, int group = 0, int style = StyleTable::index(kLineCrease, false))
{
    Segment s{};
    s.p[0] = GfVec2f(a.x, a.y);
    s.p[1] = GfVec2f(b.x, b.y);
    s.depth[0] = a.x / 100.0f;
    s.depth[1] = b.x / 100.0f;
    s.point[0] = a.id;
    s.point[1] = b.id;
    s.group = group;
    s.style = style;
    return s;
}

StyleTable table(std::vector<float> dashes, float width = 1.0f)
{
    StyleSettings settings;
    settings.line.width = width;
    settings.line.dashes = std::move(dashes);
    StyleTable styles(settings, [](const SdfPath&) { return nullptr; });
    styles.add({});
    return styles;
}

Strokes join(const std::vector<Segment>& segments, const StyleTable& styles)
{
    Strokes strokes;
    joinSegments(segments, styles, &strokes);
    return strokes;
}

float length(const Strokes& strokes, const Stroke& stroke)
{
    return strokes.points[stroke.end - 1].distance - strokes.points[stroke.begin].distance;
}

void testJoining()
{
    std::printf("-- joining\n");
    const StyleTable solid = table({});
    const Corner a{0, 0, 0}, b{1, 10, 0}, c{2, 10, 10}, d{3, 0, 10};

    // Each edge the other way round than the one before.
    Strokes s = join({segment(a, b), segment(c, b), segment(c, d)}, solid);
    check(s.strokes.size() == 1 && s.points.size() == 4 && !s.strokes[0].closed,
          "three edges in a row are one stroke");
    check(isNear(length(s, s.strokes[0]), 30), "its distance adds up");

    s = join({segment(a, b), segment(b, c), segment(c, d), segment(d, a)}, solid);
    check(s.strokes.size() == 1 && s.strokes[0].closed && s.points.size() == 5, "a square is one closed stroke");
    check(s.points.front().p == s.points.back().p && isNear(length(s, s.strokes[0]), 40), "that ends where it began");

    s = join({segment(a, b), segment({-1, 10, 0}, c)}, solid);
    check(s.strokes.size() == 2, "a cut end joins nothing, also at the same place");
    s = join({segment(a, b, 0), segment(b, c, 1)}, solid);
    check(s.strokes.size() == 2, "two instances stay apart");
    s = join({segment(a, b, 0, 4), segment(b, c, 0, 5)}, solid);
    check(s.strokes.size() == 2, "two styles stay apart");

    // A cross, and a T.
    const Corner m{9, 0, 0}, east{1, 10, 0}, west{2, -10, 1}, north{3, 0, 10}, south{4, 1, -10};
    s = join({segment(m, east), segment(m, north), segment(m, west), segment(south, m)}, solid);
    check(s.strokes.size() == 2, "four lines that meet are two strokes");
    bool straight = true;
    for (const Stroke& stroke : s.strokes)
    {
        const GfVec2f along = s.points[stroke.end - 1].p - s.points[stroke.begin].p;
        straight = straight && stroke.end - stroke.begin == 3 && along.GetLength() > 19.0f;
    }
    check(straight, "each goes straight on");
    s = join({segment(m, east), segment(m, north), segment(m, west)}, solid);
    check(s.strokes.size() == 2, "three lines that meet are two strokes");

    // Many instances, over more than one task.
    std::vector<Segment> many;
    for (int i = 0; i < 9000; ++i)
        for (const Segment& piece : {segment(a, b, i), segment(b, c, i)})
            many.push_back(piece);
    s = join(many, solid);
    bool ordered = s.strokes.size() == 9000;
    for (size_t i = 0; ordered && i < s.strokes.size(); ++i)
        ordered = s.strokes[i].begin == 3 * i && s.strokes[i].end == 3 * i + 3;
    check(ordered, "9000 instances give 9000 strokes in order");
    check(join({}, solid).strokes.empty(), "nothing gives nothing");
}

void testDashes()
{
    std::printf("-- dashes\n");
    const Corner a{0, 0, 0}, b{1, 10, 0}, c{2, 10, 10}, d{3, 0, 10};
    const std::vector<Segment> corner = {segment(a, b), segment(b, c)};

    // On 0-8, 12-20: the second one starts after the corner at 10.
    StyleTable styles = table({4, 2}, 2.0f);
    Strokes s = join(corner, styles);
    const Strokes before = s;
    cutDashes(styles, &s);
    check(s.strokes.size() == 2, "a 20 pixel line has two dashes of 8 and gaps of 4");
    Strokes own = before;
    own.strokes[0].color = GfVec3f(0.7f, 0.1f, 0.2f);
    cutDashes(styles, &own);
    check(own.strokes.size() == 2 && own.strokes[0].color == GfVec3f(0.7f, 0.1f, 0.2f) &&
              own.strokes[1].color == own.strokes[0].color && !s.strokes[0].color,
          "each has the color of its stroke, if that has one");
    if (s.strokes.size() == 2)
    {
        const Stroke first = s.strokes[0], second = s.strokes[1];
        check(isNear(length(s, first), 8) && !first.flatStart && first.flatEnd,
              "the first is round at the line's own end");
        check(isNear(length(s, second), 8) && second.flatStart && !second.flatEnd, "the last one too");
        check(isNear(s.points[second.begin].p[0], 10) && isNear(s.points[second.begin].p[1], 2),
              "the pattern goes round the corner");
        check(isNear(s.points[first.end - 1].depth, 0.08), "depth is that of the place");
    }

    // 0-7, 10-17: the second starts right at the corner, and one of 0-12 goes round it.
    styles = table({12, 3});
    s = join(corner, styles);
    cutDashes(styles, &s);
    check(s.strokes.size() == 2 && s.strokes[0].end - s.strokes[0].begin == 3, "a dash bends round a corner");
    if (s.strokes.size() == 2)
        check(isNear(length(s, s.strokes[1]), 5) && !s.strokes[1].flatEnd, "the last dash is cut by the line's end");

    styles = table({3});
    s = join(corner, styles);
    cutDashes(styles, &s);
    check(s.strokes.size() == 4, "one length is dash and gap: " + std::to_string(s.strokes.size()));
    styles = table({0, 4});
    s = join(corner, styles);
    cutDashes(styles, &s);
    check(s.strokes.size() == 5 && length(s, s.strokes[1]) == 0.0f && !s.strokes[1].flatStart,
          "dashes of no length are dots");

    const std::vector<std::vector<float>> solid = {{}, {5, 0}, {0, 0}, {-1, 2}, {NAN, 2}, {0.1f, 0.1f}};
    for (const std::vector<float>& same : solid)
    {
        styles = table(same);
        s = join(corner, styles);
        cutDashes(styles, &s);
        check(s.strokes.size() == 1 && s.points.size() == 3 && !s.strokes[0].flatEnd,
              "a pattern without gaps to see is solid");
    }

    styles = table({4, 2});
    s = join({segment(a, b), segment(b, c), segment(c, d), segment(d, a)}, styles);
    cutDashes(styles, &s);
    double drawn = 0.0;
    for (const Stroke& stroke : s.strokes)
        drawn += length(s, stroke);
    check(s.strokes.size() == 7 && isNear(drawn, 28), "a ring of 40 has seven dashes of 4");

    // Only the style that is dashed.
    StyleSettings settings;
    settings.types[kLineCrease].dashes = std::vector<float>{1, 1};
    settings.line.width = 1.0f;
    StyleTable mixed(settings, [](const SdfPath&) { return nullptr; });
    mixed.add({});
    const int crease = StyleTable::index(kLineCrease, false), outline = StyleTable::index(kLineOutline, false);
    s = join({segment(a, b, 0, crease), segment(b, c, 0, outline)}, mixed);
    cutDashes(mixed, &s);
    int creases = 0, outlines = 0;
    for (const Stroke& stroke : s.strokes)
        ++(stroke.style == crease ? creases : outlines);
    check(creases == 5 && outlines == 1, "a dashed style leaves the others alone");
}

void testStyles()
{
    std::printf("-- styles\n");
    const SdfPath thick("/Thick"), red("/Red"), faint("/Faint");
    std::map<SdfPath, StyleEdits> prims;
    prims[thick].width = 5.0f;
    prims[red].color = GfVec3f(1, 0, 0);
    prims[faint].opacity = 0.25f;
    StyleSettings settings;
    settings.line.width = 2.0f;
    settings.types[kLineOutline].width = 3.0f;
    settings.types[kLineBorder].show = false;
    StyleTable styles(settings, [&](const SdfPath& path) {
        const auto found = prims.find(path);
        return found == prims.end() ? nullptr : &found->second;
    });
    const auto style = [&](int base, LineType type, bool hidden) {
        return styles.styles()[size_t(base + StyleTable::index(type, hidden))];
    };

    const int plain = styles.add({});
    check(style(plain, kLineCrease, false).width == 2.0f && style(plain, kLineOutline, false).width == 3.0f,
          "a type's setting wins over the line's");
    check(!styles.draws(plain + StyleTable::index(kLineBorder, false)), "a type can be off");
    check(!style(plain, kLineCrease, true).show, "hidden lines are off");

    StyleBinding binding;
    binding.all = thick;
    binding.types[kLineCrease] = red;
    const int bound = styles.add(binding);
    check(style(bound, kLineOutline, false).width == 5.0f, "a prim's style wins over the settings");
    const LineStyle crease = style(bound, kLineCrease, false);
    check(crease.width == 5.0f && crease.color == GfVec3f(1, 0, 0), "its style for a type adds to that");
    check(!style(bound, kLineCrease, true).show, "neither shows hidden lines");

    binding.hidden = faint;
    const int hidden = styles.add(binding);
    const LineStyle below = style(hidden, kLineCrease, true);

             check(below.show && below.opacity == 0.25f && below.width == 1.0f && !below.dashes.empty() &&
              below.color == GfVec3f(1, 0, 0),
          "a style for hidden lines shows them: thin, dashed, and in the line's color");
    check(!style(hidden, kLineBorder, true).show, "but not those of a type that is off");
    check(styles.add(binding) == hidden && styles.add({}) == plain, "one set of styles for a binding");
    binding = {};
    binding.all = SdfPath("/Nowhere");
    check(style(styles.add(binding), kLineCrease, false).width == 2.0f, "a style that is not there changes nothing");
}

using Line = std::vector<GfVec2f>;

Strokes strokesOf(const std::vector<Line>& lines, const StyleTable& styles, const std::vector<int>& ofLine = {})
{
    Strokes strokes;
    for (size_t i = 0; i < lines.size(); ++i)
    {
        const Line& line = lines[i];
        const int style = ofLine.empty() ? StyleTable::index(kLineCrease, false) : ofLine[i];
        Stroke stroke{strokes.points.size(), 0, style, i, line.size() > 2 && line.front() == line.back(), false, false};
        float distance = 0.0f;
        for (size_t p = 0; p < line.size(); ++p)
        {
            distance += p > 0 ? (line[p] - line[p - 1]).GetLength() : 0.0f;
            strokes.points.push_back(
                {line[p], line[p][0] / 100.0f, styles.styles()[size_t(style)].width, distance, int(i), 0, 0});
        }
        stroke.end = strokes.points.size();
        strokes.strokes.push_back(stroke);
    }
    return strokes;
}

// "id:x y,x y,..." for each stroke, with an "o" behind a closed one. The id is the line it was.
std::string toText(const Strokes& strokes)
{
    std::string text;
    for (const Stroke& stroke : strokes.strokes)
    {
        text += (text.empty() ? "" : " | ") + std::to_string(strokes.points[stroke.begin].primId) + ":";
        for (size_t p = stroke.begin; p < stroke.end; ++p)
        {
            char point[64];
            std::snprintf(point, sizeof point, "%s%.4g %.4g", p > stroke.begin ? "," : "", strokes.points[p].p[0],
                          strokes.points[p].p[1]);
            text += point;
        }
        text += stroke.closed ? "o" : "";
    }
    return text;
}

void testOverlap()
{
    std::printf("-- lines on each other\n");
    const StyleTable solid = table({});
    const auto expect = [](const char* what, Strokes strokes, const StyleTable& styles, const std::string& expected) {
        removeCovered(styles, 0.1, &strokes);
        const std::string text = toText(strokes);
        check(text == expected, std::string(what) + ": " + text);
    };
    const auto lines = [&](const char* what, const std::vector<Line>& given, const std::string& expected) {
        expect(what, strokesOf(given, solid), solid, expected);
    };
    lines("the same line", {{{0, 0}, {10, 0}}, {{10, 0}, {0, 0}}}, "0:0 0,10 0");
    lines("a longer one stays", {{{2, 0}, {8, 0}}, {{0, 0}, {10, 0}}}, "1:0 0,10 0");
    lines("one that goes on", {{{0, 0}, {10, 0}}, {{6, 0}, {14, 0}}}, "0:0 0,10 0 | 1:10 0,14 0");
    lines("one in the middle of another's path", {{{0, 0}, {20, 0}}, {{5, 9}, {5, 0}, {15, 0}, {15, 9}}},
          "0:0 0,5 0 | 0:15 0,20 0 | 1:5 9,5 0,15 0,15 9");
    lines("in pieces", {{{0, 0}, {20, 0}}, {{3, 0}, {7, 0}, {9, 0}, {11, 0}}}, "0:0 0,20 0");
    lines("covered by several", {{{0, 0}, {6, 0}, {6, 9}}, {{12, 0}, {6, 0}, {6, -9}}, {{0, 0}, {12, 0}}},
          "0:0 0,6 0,6 9 | 1:12 0,6 0,6 -9");
    lines("close, but not the same", {{{0, 0}, {10, 0}}, {{0, 0.15f}, {10, 0.15f}}}, "0:0 0,10 0 | 1:0 0.15,10 0.15");
    lines("closer", {{{0, 0}, {10, 0}}, {{0, 0.05f}, {9, 0.05f}}}, "0:0 0,10 0");
    lines("crossing", {{{0, 0}, {10, 0}}, {{5, -5}, {5, 5}}, {{0, -1}, {10, 1}}},
          "0:0 0,10 0 | 1:5 -5,5 5 | 2:0 -1,10 1");
    lines("meeting", {{{0, 0}, {10, 0}}, {{10, 0}, {20, 0}}, {{10, 0}, {10, 5}}},
          "0:0 0,10 0 | 1:10 0,20 0 | 2:10 0,10 5");
    // Each is as close to the next as lines on each other are. Only what stays covers anything.
    std::vector<Line> row;
    for (int i = 0; i < 7; ++i)
        row.push_back({{0, 0.06f * float(i)}, {20.0f - float(i), 0.06f * float(i)}});
    lines("a row", row, "0:0 0,20 0 | 2:0 0.12,18 0.12 | 4:0 0.24,16 0.24 | 6:0 0.36,14 0.36");

    lines("a ring", {{{0, 0}, {10, 0}, {10, 10}, {0, 0}}, {{10, 10}, {0, 0}, {10, 0}, {10, 10}}},
          "0:0 0,10 0,10 10,0 0o");
    lines("a ring in part", {{{0, 0}, {10, 0}, {10, 10}, {0, 10}, {0, 0}}, {{10, -20}, {10, 0}, {10, 10}, {10, 30}}},
          "0:10 10,0 10,0 0,10 0 | 1:10 -20,10 0,10 10,10 30");
    lines("a ring across its start", {{{0, 0}, {10, 0}, {10, 10}, {0, 0}}, {{-20, 0}, {30, 0}}},
          "0:10 0,10 10,0 0 | 1:-20 0,30 0");
    lines("points", {{{5, 0}, {5, 0}}, {{0, 0}, {10, 0}}, {{5, 5}, {5, 5}}}, "1:0 0,10 0 | 2:5 5,5 5");

    // Circles of other pieces, each 0.1 off at the most.
    std::vector<Line> circles(2);
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i <= 45; ++i)
        {
            const double angle = 2.0 * M_PI * (i % 45 + 0.37 * c) / 45.0;
            circles[size_t(c)].push_back(GfVec2f(float(40.0 * std::cos(angle)), float(40.0 * std::sin(angle))));
        }
    Strokes strokes = strokesOf(circles, solid);
    removeCovered(solid, 0.1, &strokes);
    check(strokes.strokes.size() == 1 && strokes.strokes[0].closed && strokes.points.size() == 46, "one circle of two");

    std::printf("-- of different looks\n");
    StyleEdits edits;
    StyleSettings settings;
    settings.line.width = 2.0f;
    settings.hidden.show = true;
    StyleTable styles(settings, [&](const SdfPath&) { return &edits; });
    styles.add({});
    // Black lines come before red ones of the same type, so they are below.
    const auto addStyle = [&](const char* path, float red, float width, float opacity, std::vector<float> dashes) {
        edits.color = GfVec3f(red, 0, 0);
        edits.width = width;
        edits.opacity = opacity;
        edits.dashes = std::move(dashes);
        StyleBinding binding;
        binding.all = SdfPath(path);
        return styles.add(binding) + StyleTable::index(kLineCrease, false);
    };
    const int plain = StyleTable::index(kLineCrease, false), hidden = StyleTable::index(kLineCrease, true),
              outline = StyleTable::index(kLineOutline, false), red = addStyle("/Red", 1, 2, 1, {}),
              thin = addStyle("/Thin", 0, 1, 1, {}), thinRed = addStyle("/ThinRed", 1, 1, 1, {}),
              clear = addStyle("/Clear", 1, 2, 0.5f, {}), dashed = addStyle("/Dashed", 0, 2, 1, {3, 1}),
              dotted = addStyle("/Dotted", 0, 2, 1, {0, 1});
    const auto pair = [&](const char* what, int first, int second, const char* expected) {
        // The second one is shorter.
        const std::string all = "0:0 0,40 0 | 1:0 0,30 0", one = "0:0 0,40 0", rest = "0:30 0,40 0 | 1:0 0,30 0";
        const std::string wanted = expected;
        expect(what, strokesOf({{{0, 0}, {40, 0}}, {{0, 0}, {30, 0}}}, styles, {first, second}), styles,
               wanted == "all" ? all : wanted == "one" ? one : rest);
    };
    pair("the one above covers", plain, red, "rest");
    pair("not the one below", red, plain, "one");
    pair("types are above each other", plain, outline, "rest");
    pair("a thin one covers no wide one", plain, thinRed, "all");
    pair("the wide one covers it", plain, thin, "one");
    pair("also when it is the shorter one", thin, plain, "rest");
    pair("a wide one below a thin one shows", thinRed, plain, "all");
    pair("nothing hides behind a clear one", plain, clear, "all");
    pair("clear ones of one color look like one", clear, clear, "one");
    pair("hidden behind visible", hidden, plain, "rest");
    pair("dashes behind a line", plain, dashed, "one");
    pair("no line behind dashes", dashed, plain, "rest");
    pair("the same dashes", dashed, dashed, "one");
    pair("other dashes", dashed, dotted, "all");

    // The dashes of what is left are where they were: here 6 and a gap of 2, from 0 on.
    strokes = strokesOf({{{0, 0}, {40, 0}}, {{0, 0}, {12.5f, 0}}, {{20, 0}, {31, 0}}}, styles, {dashed, plain, plain});
    removeCovered(styles, 0.1, &strokes);
    check(toText(strokes) == "0:12.5 0,20 0 | 0:31 0,40 0 | 1:0 0,12.5 0 | 2:20 0,31 0",
          "what is left: " + toText(strokes));
    check(isNear(strokes.points[0].distance, 12.5) && isNear(strokes.points[0].depth, 0.125), "with its depth and place");
    cutDashes(styles, &strokes);
    check(toText(strokes) == "0:12.5 0,14 0 | 0:16 0,20 0 | 0:32 0,38 0 | 1:0 0,12.5 0 | 2:20 0,31 0",
          "its dashes: " + toText(strokes));
    check(!strokes.strokes[0].flatStart && strokes.strokes[0].flatEnd && strokes.strokes[2].flatStart &&
              strokes.strokes[2].flatEnd,
          "round only where the line ends");
}

// Many lines at a few places, so that they lie on each other in every way there is.
void testOverlapOfMany()
{
    std::printf("-- many lines on each other\n");
    std::mt19937 random(5);
    const auto pick = [&](int count) { return int(random() % unsigned(count)); };
    StyleEdits edits;
    StyleTable styles(StyleSettings{}, [&](const SdfPath&) { return &edits; });
    std::vector<int> looks;
    for (int i = 0; i < 6; ++i)
    {
        edits.color = GfVec3f(float(i % 2), 0, 0);
        edits.width = 1.0f + float(i % 3);
        edits.opacity = i < 4 ? 1.0f : 0.5f;
        StyleBinding binding;
        binding.all = SdfPath("/Style" + std::to_string(i));
        looks.push_back(styles.add(binding) + StyleTable::index(kLineCrease, false));
    }
    constexpr int kWidth = 90;
    const GfRect2i window(GfVec2i(0), kWidth, kWidth);
    const auto draw = [&](const Strokes& strokes) {
        Image image;
        image.reset(kWidth, kWidth);
        rasterize(strokes, styles, window, &image);
        return image.color;
    };
    int removed = 0, doubles = 0;
    float largest[2] = {0.0f, 0.0f};
    for (int round = 0; round < 60; ++round)
    {
        std::vector<Line> lines;
        std::vector<int> ofLine;
        for (int i = 0; i < 40; ++i)
        {
            int x = 1 + pick(8), y = 1 + pick(8);
            Line line = {GfVec2f(float(10 * x), float(10 * y))};
            const int count = 1 + pick(6);
            for (int step = 0; step < count; ++step)
            {
                const int along = pick(2), by = pick(2) ? 1 : -1;
                int& at = along ? x : y;
                at = at + by < 1 || at + by > 8 ? at - by : at + by;
                line.push_back(GfVec2f(float(10 * x), float(10 * y)));
            }
            lines.push_back(line);
            ofLine.push_back(looks[size_t(round % 2 ? pick(6) : 0)]);
        }
        const Strokes before = strokesOf(lines, styles, ofLine);
        Strokes after = before;
        removeCovered(styles, 0.1, &after);
        removed += after.points.size() < before.points.size();
        const std::vector<float> a = draw(before), b = draw(after);
        for (size_t i = 0; i < a.size(); ++i)
            largest[round % 2] = std::max(largest[round % 2], std::abs(a[i] - b[i]));

        // Of lines with one look only one is at each place, unless a line comes back to it.
        if (round % 2)
            continue;
        std::map<std::pair<int, int>, int> owners;
        for (const Stroke& stroke : after.strokes)
            for (size_t p = stroke.begin; p + 1 < stroke.end; ++p)
            {
                const GfVec2f a = after.points[p].p, b = after.points[p + 1].p;
                for (int k = 0; k < 10; ++k)
                {
                    const GfVec2f at = a + (b - a) * ((float(k) + 0.5f) / 10.0f);
                    const int id = after.points[p].primId;
                    const auto [found, isNew] =
                        owners.emplace(std::make_pair(int(at[0] * 8.0f), int(at[1] * 8.0f)), id);
                    doubles += !isNew && found->second != id;
                }
            }
    }
    check(removed == 60, "something goes every time: " + std::to_string(removed));
    check(largest[0] < 0.01f, "and the picture stays: at most " + std::to_string(largest[0]) + " off");
    // Two colors at the border of a line, where each fills half a pixel, give three quarters of one.
    check(largest[1] < 0.26f, "also with many looks: at most " + std::to_string(largest[1]) + " off");
    check(doubles == 0, "nothing is left twice: " + std::to_string(doubles));
}

void testEnds()
{
    std::printf("-- lines that meet\n");
    const StyleTable solid = table({});
    const auto lines = [&](const char* what, const std::vector<Line>& given, const std::string& expected) {
        Strokes strokes = strokesOf(given, solid);
        joinEnds(solid, 0.1, &strokes);
        const std::string text = toText(strokes);
        check(text == expected, std::string(what) + ": " + text);
    };
    lines("one after the other", {{{0, 0}, {5, 0}}, {{5, 0}, {9, 1}}, {{9, 1}, {12, 3}}}, "0:0 0,5 0,9 1,12 3");
    lines("either way round", {{{5, 0}, {0, 0}}, {{9, 1}, {5, 0}}, {{9, 1}, {12, 3}}}, "0:0 0,5 0,9 1,12 3");
    lines("from the middle one", {{{5, 0}, {9, 0}}, {{0, 0}, {5, 0}}, {{12, 0}, {9, 0}}}, "1:0 0,5 0,9 0,12 0");
    lines("nearly", {{{0, 0}, {5, 0}}, {{5.08f, 0}, {9, 0}}}, "0:0 0,5.04 0,9 0");
    lines("not quite", {{{0, 0}, {5, 0}}, {{5.12f, 0}, {9, 0}}}, "0:0 0,5 0 | 1:5.12 0,9 0");
    lines("around a corner", {{{0, 0}, {5, 0}}, {{5, 5}, {5, 0}}}, "0:0 0,5 0,5 5");
    lines("three: the straightest", {{{5, 5}, {5, 0}}, {{0, 0}, {5, 0}}, {{5, 0}, {9, 1}}},
          "0:5 5,5 0 | 1:0 0,5 0,9 1");
    lines("four that cross", {{{0, 5}, {5, 5}}, {{5, 0}, {5, 5}}, {{5, 5}, {9, 5}}, {{5, 5}, {5, 9}}},
          "0:0 5,5 5,9 5 | 1:5 0,5 5,5 9");
    lines("three that go one way", {{{5, 0}, {9, 0}}, {{5, 0}, {9, 1}}, {{5, 0}, {9, -1}}},
          "0:5 0,9 0 | 1:5 0,9 1 | 2:5 0,9 -1");
    lines("a ring", {{{0, 0}, {5, 0}}, {{5, 5}, {5, 0}}, {{0, 0}, {5, 5}}}, "0:0 0,5 0,5 5,0 0o");
    lines("a ring of one", {{{0, 0}, {5, 0}, {5, 5}, {0, 0.06f}}}, "0:0 0.03,5 0,5 5,0 0.03o");
    lines("a ring and a line", {{{0, 0}, {5, 0}, {5, 5}, {0, 0}}, {{0, 0}, {-5, 0}}},
          "0:0 0,5 0,5 5,0 0o | 1:0 0,-5 0");
    lines("a point", {{{5, 5}, {5, 5}}, {{0, 0}, {0.05f, 0}}}, "0:5 5,5 5 | 1:0 0,0.05 0");
    lines("a meeting along the way", {{{0, 0}, {10, 0}}, {{5, 0}, {5, 5}}}, "0:0 0,10 0 | 1:5 0,5 5");
    // The last bit of a line does not say where it goes.
    lines("a crooked end", {{{0, 0}, {5, 0}, {5, 0.05f}}, {{5, 0}, {9, 0}}, {{5, 0}, {5, -5}}},
          "0:0 0,5 0,5 0.025,9 0 | 2:5 0,5 -5");
    std::vector<Line> fan;
    for (int i = 0; i < 80; ++i)
        fan.push_back({{50, 50}, {50 + 9 * float(std::cos(i * 0.0785)), 50 + 9 * float(std::sin(i * 0.0785))}});
    Strokes strokes = strokesOf(fan, solid);
    joinEnds(solid, 0.1, &strokes);
    check(strokes.strokes.size() == 80, "a fan stays as it is");

    std::printf("-- with looks, dashes and ids\n");
    StyleEdits edits;
    StyleTable styles(StyleSettings{}, [&](const SdfPath&) { return &edits; });
    styles.add({});
    const auto addStyle = [&](const char* path, const StyleEdits& wanted) {
        edits = wanted;
        StyleBinding binding;
        binding.all = SdfPath(path);
        return styles.add(binding) + StyleTable::index(kLineCrease, false);
    };
    StyleEdits red, wide, same;
    red.color = GfVec3f(1, 0, 0);
    wide.width = 3.0f;
    same.width = 1.5f;
    const int plain = StyleTable::index(kLineCrease, false);
    const auto countPair = [&](int second) {
        Strokes pair = strokesOf({{{0, 0}, {5, 0}}, {{5, 0}, {9, 0}}}, styles, {plain, second});
        joinEnds(styles, 0.1, &pair);
        return pair.strokes.size();
    };
    check(countPair(addStyle("/Red", red)) == 2 && countPair(addStyle("/Wide", wide)) == 2 &&
              countPair(StyleTable::index(kLineOutline, false)) == 2,
          "not of another color, width or type");
    check(countPair(addStyle("/Same", same)) == 1, "another style that looks the same");

    const StyleTable dashed = table({5, 2});
    strokes = strokesOf({{{0, 0}, {4, 0}}, {{10, 0}, {4, 0}}, {{10, 0}, {16, 0}}}, dashed);
    joinEnds(dashed, 0.1, &strokes);
    check(strokes.strokes.size() == 1 && isNear(strokes.points[0].distance, 0.0) &&
              isNear(strokes.points[3].distance, 16.0),
          "a length of its own");
    check(strokes.points[0].primId == 0 && strokes.points[1].primId == 1 && strokes.points[2].primId == 2,
          "each piece knows whose it was");
    cutDashes(dashed, &strokes);
    check(strokes.strokes.size() == 3 && isNear(strokes.points[strokes.strokes[1].begin].p[0], 7.0) &&
              isNear(strokes.points[strokes.strokes[2].begin].p[0], 14.0),
          "dashes run on");
}

// Lines in pieces come back whole, and in any case the picture is the same.
void testEndsOfMany()
{
    std::printf("-- many lines in pieces\n");
    std::mt19937 random(9);
    const auto pick = [&](int count) { return int(random() % unsigned(count)); };
    const StyleTable solid = table({}, 2.0f);
    constexpr int kWidth = 100;
    const auto draw = [&](const Strokes& strokes) {
        Image image;
        image.reset(kWidth, kWidth);
        rasterize(strokes, solid, GfRect2i(GfVec2i(0), kWidth, kWidth), &image);
        return image.color;
    };
    float largest = 0.0f;
    bool isWhole = true;
    for (int round = 0; round < 60; ++round)
    {
        // Every other time no two lines have a point in common.
        const bool isApart = round % 2 == 0;
        std::vector<Line> lines, pieces;
        for (int i = 0; i < 9; ++i)
        {
            Line line;
            const int count = 3 + pick(6);
            for (int p = 0; p < count; ++p)
            {
                const int y = pick(9), any = pick(9);
                line.push_back(GfVec2f(float(5 + 10 * (isApart ? p : any)), float(5 + 10 * i + (isApart ? y : 0))));
            }
            lines.push_back(line);
            for (int p = 0; p + 1 < count;)
            {
                const int last = std::min(p + 1 + pick(3), count - 1);
                Line piece(line.begin() + p, line.begin() + last + 1);
                if (pick(2))
                    std::reverse(piece.begin(), piece.end());
                pieces.push_back(piece);
                p = last;
            }
        }
        for (size_t i = pieces.size() - 1; i > 0; --i)
            std::swap(pieces[i], pieces[size_t(pick(int(i) + 1))]);
        const Strokes before = strokesOf(pieces, solid);
        Strokes after = before;
        joinEnds(solid, 0.1, &after);
        const std::vector<float> a = draw(before), b = draw(after);
        for (size_t i = 0; i < a.size(); ++i)
            largest = std::max(largest, std::abs(a[i] - b[i]));
        if (isApart)
            isWhole = isWhole && after.strokes.size() == lines.size();
    }
    check(isWhole, "all are whole again");
    check(largest < 0.01f, "and the picture stays: at most " + std::to_string(largest) + " off");
}

// Outlines of curved surfaces, with a hidden piece between visible ones.
void testGaps()
{
    std::printf("-- gaps in outlines\n");
    const int visible = StyleTable::index(kLineOutline, false);
    // A closed one of four.
    for (const bool folded : {true, false})
    {
        std::vector<OutlinePiece> pieces;
        for (int i = 0; i < 4; ++i)
            pieces.push_back({size_t(i), true, 0, i, {i, (i + 1) % 4}, visible, i != 1, false, 0.0, 1.0});
        // A piece that is hidden and next to no visible one is not worth a question.
        pieces.push_back({4, false, 0, 4, {8, 9}, visible, false, false, 0.0, 1.0});
        std::vector<int> asked;
        closeGaps(&pieces, [&](const OutlinePiece& piece) {
            asked.push_back(piece.edge);
            return folded;
        });
        check(pieces[1].visible == folded,
              folded ? "one that only a rim hides is closed" : "one that something else hides is not");
        check(pieces[0].visible && pieces[2].visible && pieces[3].visible && !pieces[4].visible, "and the others stay");
        check(!asked.empty() && std::all_of(asked.begin(), asked.end(), [](int edge) { return edge == 1; }),
              "only the one between visible ones is looked at");
    }
}

// Outlines that are too short to draw.
void testSpecks()
{
    std::printf("-- outlines that are only specks\n");
    // A ring of three, and a row of three with a gap in the numbers of its points.
    const std::vector<OutlineEdge> ring = {{4, {0, 1}, 1.0, false}, {2, {2, 1}, 1.0, false}, {9, {0, 2}, 1.0, false}};
    const std::vector<OutlineEdge> row = {
        {5, {20, 21}, 1.0, false}, {7, {22, 21}, 1.0, false}, {6, {22, 30}, 1.0, false}};
    check(findSpecks(ring, {}, 3.1) == std::vector<int>({2, 4, 9}), "a short ring is one, all the way round");
    check(findSpecks(ring, {}, 2.9).empty(), "a longer one is not, though each of its edges is short");
    check(findSpecks(row, {}, 3.1) == std::vector<int>({5, 6, 7}), "so is a short line by itself");

    std::vector<OutlineEdge> both = ring;
    both.insert(both.end(), row.begin(), row.end());
    both[4].length = 10.0;
    check(findSpecks(both, {}, 3.1) == std::vector<int>({2, 4, 9}), "a long one beside it stays");
    both.push_back({8, {1, 20}, 0.1, false});
    check(findSpecks(both, {}, 3.1).empty(), "and a short one that hangs on it does too");

    std::vector<OutlineEdge> open = row;
    open[1].isOpen = true;
    check(findSpecks(open, {}, 3.1).empty(), "one that goes on beyond the picture stays");
    check(findSpecks(row, {30, 3}, 3.1).empty(), "as does one that ends at another line");
    check(findSpecks(row, {21}, 3.1).size() == 3, "but not one that only touches a line on its way");
    check(findSpecks(ring, {0, 1, 2}, 3.1).size() == 3, "nor a ring, which has no ends");
    check(findSpecks({}, {1}, 3.1).empty(), "no outlines, no specks");
}

void testCovers()
{
    std::printf("-- outlines under another surface\n");
    const int outline = StyleTable::index(kLineOutline, false), meeting = StyleTable::index(kLineIntersection, false);
    const auto coveredBy = [&](std::vector<Cover> covers) {
        std::vector<Segment> segments = {segment({0, 0, 0}, {1, 100, 0}, 0, outline)};
        coverOutlines({{0, true, 0, 7, {0, 1}, outline, true, false, 0.0, 1.0}}, &covers, 0.4, &segments);
        std::sort(segments.begin(), segments.end(),
                  [](const Segment& x, const Segment& y) { return x.p[0][0] < y.p[0][0]; });
        return segments;
    };
    // The second one goes on where the first one ends, and the other way.
    const std::vector<Segment> parts = coveredBy(
        {{0, 7, {GfVec2d(20, 0.2), GfVec2d(40, 0.2)}, meeting},
         {0, 7, {GfVec2d(60, 0.1), GfVec2d(40.3, 0.2)}, meeting}});
    check(parts.size() == 3 && parts[0].style == outline && parts[1].style == meeting && parts[2].style == outline,
          "only the part next to the line changes");
    check(parts.size() == 3 && parts[0].p[1] == parts[1].p[0] && parts[1].p[1] == parts[2].p[0] &&
              std::abs(parts[1].p[0][0] - 20.0f) < 1e-3f && std::abs(parts[1].p[1][0] - 60.0f) < 1e-3f,
          "and the parts leave no gap");
    check(parts.size() == 3 && parts[0].point[0] == 0 && parts[0].point[1] == -1 && parts[1].point[0] == -1 &&
              parts[1].point[1] == -1 && parts[2].point[1] == 1,
          "only its ends are still points");
    const std::vector<Segment> whole = coveredBy({{0, 7, {GfVec2d(-5, 0), GfVec2d(99.8, 0)}, meeting}});
    check(whole.size() == 1 && whole[0].style == meeting && whole[0].point[1] == 1, "a whole one stays one");
    const std::vector<Segment> away = coveredBy({{0, 7, {GfVec2d(20, 0.2), GfVec2d(40, 5)}, meeting},
                                                 {0, 6, {GfVec2d(20, 0), GfVec2d(40, 0)}, meeting},
                                                 {1, 7, {GfVec2d(20, 0), GfVec2d(40, 0)}, meeting}});
    check(away.size() == 1 && away[0].style == outline, "one that leads away, or is next to another edge, does not count");
}

}  // namespace

int main()
{
    testJoining();
    testDashes();
    testOverlap();
    testOverlapOfMany();
    testEnds();
    testEndsOfMany();
    testStyles();
    testGaps();
    testSpecks();
    testCovers();
    std::printf("%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
