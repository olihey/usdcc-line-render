// Writes SVG files, reads them again and draws them, and compares that with the picture.
#include "viewport.h"

#include "core/rasterizer.h"
#include "core/svg.h"

#include <pxr/base/arch/math.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usdGeom/cube.h>
#include <pxr/usd/usdGeom/cylinder.h>
#include <pxr/usd/usdGeom/pointInstancer.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdRender/product.h>
#include <pxr/usd/usdRender/settings.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>

namespace {

namespace fs = std::filesystem;

fs::path folder;
std::string scenePath;

std::string read(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

size_t countOf(const std::string& text, const std::string& what)
{
    size_t count = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + what.size()))
        ++count;
    return count;
}

// What a file says, as far as the writer uses SVG.
struct Drawing
{
    // A path that is filled.
    struct Border
    {
        std::vector<std::vector<GfVec2f>> polygons;
        std::string color;
    };
    // The paths that are transparent as one, of a layer where each lies over the ones before it.
    struct Mark
    {
        float opacity = 1.0f;
        usdcc_npr::Strokes strokes;
        std::vector<Border> borders;
    };
    struct Group
    {
        std::string id;
        float width = 0.0f;
        usdcc_npr::Strokes strokes;
        std::vector<Border> borders;
        std::vector<Mark> marks;  // all paths once more
    };
    struct Layer
    {
        GfVec3f color{0.0f};  // linear
        float opacity = 1.0f;
        std::vector<Group> groups;
    };
    int width = 0, height = 0;
    std::vector<Layer> layers;
    bool isGood = true;

    size_t lineCount() const
    {
        size_t count = 0;
        for (const Layer& layer : layers)
            for (const Group& group : layer.groups)
                count += group.strokes.strokes.size() + group.borders.size();
        return count;
    }
};

std::string attribute(const std::string& tag, const std::string& name)
{
    const size_t at = tag.find(" " + name + "=\"");
    if (at == std::string::npos)
        return "";
    const size_t begin = at + name.size() + 3;
    return tag.substr(begin, tag.find('"', begin) - begin);
}

GfVec3f toLinear(const std::string& hex)
{
    GfVec3f color;
    for (int i = 0; i < 3; ++i)
    {
        const float c = float(std::strtol(hex.substr(size_t(1 + 2 * i), 2).c_str(), nullptr, 16)) / 255.0f;
        color[i] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    }
    return color;
}

// False when the data has something the writer does not write.
bool addPath(const std::string& data, bool flat, int height, float width, usdcc_npr::Strokes* strokes)
{
    const char* at = data.c_str();
    const auto point = [&](usdcc_npr::StrokePoint* p) {
        char* end = nullptr;
        const float x = std::strtof(at, &end);
        if (end == at)
            return false;
        at = end;
        const float y = std::strtof(at, &end);
        if (end == at)
            return false;
        at = end;
        *p = {GfVec2f(x, float(height) - y), 0.5f, width, 0.0f, 1, 0, 0};
        return true;
    };
    while (*at)
    {
        if (*at++ != 'M')
            return false;
        usdcc_npr::Stroke stroke{strokes->points.size(),
                                 0,
                                 usdcc_npr::StyleTable::index(usdcc_npr::kLineCrease, false),
                                 strokes->strokes.size(),
                                 false,
                                 flat,
                                 flat};
        usdcc_npr::StrokePoint p;
        if (!point(&p))
            return false;
        strokes->points.push_back(p);
        if (std::string(at, std::min<size_t>(2, std::strlen(at))) == "h0")
        {
            at += 2;
            strokes->points.push_back(p);
        }
        else if (*at == 'L' || *at == 'C')
        {
            char letter = 'L';
            while (*at && *at != 'M' && *at != 'Z')
            {
                if (*at == 'L' || *at == 'C')
                    letter = *at++;
                usdcc_npr::StrokePoint q[4] = {strokes->points.back()};
                for (int i = letter == 'C' ? 1 : 3; i < 4; ++i)
                    if (!point(&q[i]))
                        return false;
                constexpr int kSteps = 32;
                for (int i = letter == 'C' ? 1 : kSteps; i < kSteps; ++i)
                {
                    const float t = float(i) / float(kSteps), s = 1.0f - t;
                    p = q[0];
                    p.p = q[0].p * (s * s * s) + q[1].p * (3 * s * s * t) + q[2].p * (3 * s * t * t) +
                          q[3].p * (t * t * t);
                    strokes->points.push_back(p);
                }
                strokes->points.push_back(q[3]);
            }
            if (*at == 'Z')
            {
                ++at;
                stroke.closed = true;
                strokes->points.push_back(strokes->points[stroke.begin]);
            }
        }
        else
            return false;
        stroke.end = strokes->points.size();
        strokes->strokes.push_back(stroke);
    }
    return true;
}

float opacityOf(const std::string& tag)
{
    const std::string opacity = attribute(tag, "opacity");
    return opacity.empty() ? 1.0f : std::strtof(opacity.c_str(), nullptr);
}

Drawing parse(const std::string& svg)
{
    Drawing drawing;
    std::vector<char> open;
    for (size_t at = svg.find('<'); at != std::string::npos; at = svg.find('<', at + 1))
    {
        const std::string tag = svg.substr(at, svg.find('>', at) - at);
        if (tag.rfind("<?xml", 0) == 0)
            continue;
        if (tag.rfind("<svg", 0) == 0)
        {
            drawing.width = std::atoi(attribute(tag, "width").c_str());
            drawing.height = std::atoi(attribute(tag, "height").c_str());
            open.push_back('s');
        }
        else if (tag.rfind("</", 0) == 0)
        {
            drawing.isGood = drawing.isGood && !open.empty() && open.back() == tag[2];
            if (!open.empty())
                open.pop_back();
        }
        else if (tag.rfind("<g", 0) == 0 && open.size() == 1)
        {
            drawing.layers.push_back({toLinear(attribute(tag, "stroke")), opacityOf(tag), {}});
            open.push_back('g');
        }
        else if (tag.rfind("<g", 0) == 0 && open.size() == 2)
        {
            drawing.layers.back().groups.push_back(
                {attribute(tag, "id"), std::strtof(attribute(tag, "stroke-width").c_str(), nullptr), {}});
            open.push_back('g');
        }
        else if (tag.rfind("<g", 0) == 0 && open.size() == 3)
        {
            drawing.layers.back().groups.back().marks.push_back({opacityOf(tag), {}, {}});
            open.push_back('g');
        }
        else if (tag.rfind("<path", 0) == 0 && (open.size() == 3 || open.size() == 4))
        {
            Drawing::Group& group = drawing.layers.back().groups.back();
            if (open.size() == 3)
                group.marks.push_back({opacityOf(tag), {}, {}});
            const std::string data = attribute(tag, "d");
            usdcc_npr::Strokes paths;
            const bool isFlat = attribute(tag, "stroke-linecap") == "butt";
            drawing.isGood = drawing.isGood && addPath(data, isFlat, drawing.height, group.width, &paths);
            if (attribute(tag, "stroke") == "none")
            {
                Drawing::Border border;
                border.color = attribute(tag, "fill");
                for (const usdcc_npr::Stroke& stroke : paths.strokes)
                {
                    border.polygons.emplace_back();
                    for (size_t i = stroke.begin; i < stroke.end; ++i)
                        border.polygons.back().push_back(paths.points[i].p);
                    drawing.isGood = drawing.isGood && stroke.closed;
                }
                group.borders.push_back(border);
                group.marks.back().borders.push_back(border);
            }
            else
            {
                drawing.isGood = drawing.isGood && addPath(data, isFlat, drawing.height, group.width, &group.strokes) &&
                                 addPath(data, isFlat, drawing.height, group.width, &group.marks.back().strokes);
            }
        }
        else
            drawing.isGood = false;
    }
    drawing.isGood = drawing.isGood && open.empty();
    return drawing;
}

usdcc_npr::StyleTable table(const std::vector<float>& dashes, float width, float opacity = 1.0f)
{
    usdcc_npr::StyleSettings settings;
    settings.line.width = width;
    settings.line.dashes = dashes;
    settings.line.opacity = opacity;
    usdcc_npr::StyleTable styles(settings, [](const SdfPath&) { return nullptr; });
    styles.add({});
    return styles;
}

// How much of each pixel is within a path by the nonzero rule: exact along a row, in thin rows.
void fill(const Drawing::Border& border, int width, int height, std::vector<float>* coverage)
{
    constexpr int kRows = 16;
    std::vector<float> covered(coverage->size(), 0.0f);
    std::vector<std::pair<float, int>> crossings;
    for (int row = 0; row < height * kRows; ++row)
    {
        const float y = (float(row) + 0.5f) / kRows;
        crossings.clear();
        for (const std::vector<GfVec2f>& polygon : border.polygons)
            for (size_t i = 0; i < polygon.size(); ++i)
            {
                const GfVec2f &a = polygon[i], &b = polygon[(i + 1) % polygon.size()];
                if ((a[1] <= y) != (b[1] <= y))
                    crossings.push_back({a[0] + (b[0] - a[0]) * (y - a[1]) / (b[1] - a[1]), a[1] <= y ? 1 : -1});
            }
        std::sort(crossings.begin(), crossings.end());
        int winding = 0;
        for (size_t i = 0; i + 1 < crossings.size(); ++i)
        {
            winding += crossings[i].second;
            if (winding == 0)
                continue;
            const float from = std::max(crossings[i].first, 0.0f);
            const float to = std::min(crossings[i + 1].first, float(width));
            for (int x = int(from); x < width && float(x) < to; ++x)
                covered[size_t(row / kRows) * size_t(width) + size_t(x)] +=
                    std::max(std::min(to, float(x + 1)) - std::max(from, float(x)), 0.0f) / kRows;
        }
    }
    for (size_t p = 0; p < covered.size(); ++p)
        (*coverage)[p] = std::max((*coverage)[p], covered[p]);
}

// The file as a picture. A group's lines look like one where they overlap, and so do a layer's
// groups: SVG draws a layer whole before it makes it transparent. Marks lie over each other.
std::vector<float> draw(const Drawing& drawing)
{
    std::vector<float> color(size_t(drawing.width) * size_t(drawing.height) * 4, 0.0f);
    const auto add = [&](const usdcc_npr::Strokes& strokes, const std::vector<Drawing::Border>& borders, float width,
                         std::vector<float>* coverage) {
        usdcc_npr::Image image;
        image.reset(drawing.width, drawing.height);
        usdcc_npr::rasterize(strokes, table({}, width), GfRect2i(GfVec2i(0), drawing.width, drawing.height), &image);
        for (size_t p = 0; p < coverage->size(); ++p)
            (*coverage)[p] = std::max((*coverage)[p], image.color[4 * p + 3]);
        for (const Drawing::Border& border : borders)
            fill(border, drawing.width, drawing.height, coverage);
    };
    const auto blend = [&](const Drawing::Layer& layer, const std::vector<float>& coverage, float opacity) {
        for (size_t p = 0; p < coverage.size(); ++p)
        {
            const float alpha = coverage[p] * opacity;
            for (size_t i = 0; i < 4; ++i)
                color[4 * p + i] = (i < 3 ? layer.color[int(i)] : 1.0f) * alpha + color[4 * p + i] * (1.0f - alpha);
        }
    };
    for (const Drawing::Layer& layer : drawing.layers)
    {
        std::vector<float> coverage(color.size() / 4, 0.0f);
        bool isWhole = true;
        for (const Drawing::Group& group : layer.groups)
            for (const Drawing::Mark& mark : group.marks)
                isWhole = isWhole && mark.opacity == 1.0f;
        for (const Drawing::Group& group : layer.groups)
        {
            if (isWhole)
            {
                add(group.strokes, group.borders, group.width, &coverage);
                continue;
            }
            for (const Drawing::Mark& mark : group.marks)
            {
                std::vector<float> own(coverage.size(), 0.0f);
                add(mark.strokes, mark.borders, group.width, &own);
                blend(layer, own, mark.opacity);
            }
        }
        if (isWhole)
            blend(layer, coverage, layer.opacity);
    }
    return color;
}

// How many values differ by more than `tolerance`.
int countDifferences(const std::vector<float>& a, const std::vector<float>& b, float tolerance)
{
    int count = 0;
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i)
        count += std::abs(a[i] - b[i]) > tolerance;
    return count;
}

// The largest difference.
float compare(const std::vector<float>& a, const std::vector<float>& b)
{
    if (a.size() != b.size())
        return INFINITY;
    float largest = 0.0f;
    for (size_t i = 0; i < a.size(); ++i)
        largest = std::max(largest, std::abs(a[i] - b[i]));
    return largest;
}

usdcc_npr::Strokes strokesOf(const std::vector<std::vector<GfVec2f>>& lines, const usdcc_npr::StyleTable& styles,
                             usdcc_npr::LineType type = usdcc_npr::kLineCrease, bool hidden = false)
{
    usdcc_npr::Strokes strokes;
    const int style = usdcc_npr::StyleTable::index(type, hidden);
    for (const std::vector<GfVec2f>& line : lines)
    {
        usdcc_npr::Stroke stroke{strokes.points.size(),
                                 0,
                                 style,
                                 strokes.strokes.size(),
                                 line.size() > 2 && line.front() == line.back(),
                                 false,
                                 false};
        float distance = 0.0f;
        for (size_t i = 0; i < line.size(); ++i)
        {
            distance += i > 0 ? (line[i] - line[i - 1]).GetLength() : 0.0f;
            strokes.points.push_back({line[i], 0.5f, styles.styles()[size_t(style)].width, distance, 0, 0, 0});
        }
        stroke.end = strokes.points.size();
        strokes.strokes.push_back(stroke);
    }
    return strokes;
}

void testWriter()
{
    const GfRect2i window(GfVec2i(0), 100, 50);
    const auto write = [&](const std::vector<std::vector<GfVec2f>>& lines, const usdcc_npr::StyleTable& styles) {
        return usdcc_npr::toSvg(strokesOf(lines, styles), styles, window, 0.1);
    };
    const auto has = [](const std::string& text, const std::string& what) {
        const bool found = text.find(what) != std::string::npos;
        check(found, "has " + what);
        if (!found)
            std::printf("%s\n", text.c_str());
    };

    const usdcc_npr::StyleTable solid = table({}, 2.0f);
    const std::string line = write({{GfVec2f(10, 10), GfVec2f(20.5f, 10), GfVec2f(20.5f, 30.1239f)}}, solid);
    has(line, "width=\"100\" height=\"50\" viewBox=\"0 0 100 50\"");
    has(line, "<g stroke=\"#000000\">");
    has(line, "<g id=\"crease\" stroke-width=\"2\">");
    has(line, "<path d=\"M10 40L20.5 40 20.5 19.876\"/>");

    has(write({{GfVec2f(10, 10), GfVec2f(20, 10), GfVec2f(15, 20), GfVec2f(10, 10)}}, solid), "d=\"M10 40L20 40 15 30Z\"");
    has(write({{GfVec2f(5, 5), GfVec2f(5, 5)}}, solid), "d=\"M5 45h0\"");
    // A line reaches half its width and half a pixel beyond the window. Its middle part is outside.
    has(write({{GfVec2f(-50, 25), GfVec2f(150, 25)}}, solid), "d=\"M-1.5 25L101.5 25\"");
    has(write({{GfVec2f(50, 25), GfVec2f(50, 80), GfVec2f(60, 80), GfVec2f(60, 25)}}, solid),
        "d=\"M50 25L50 -1.5M60 -1.5L60 25\"");
    // A ring that leaves the window is not closed any more.
    const std::string cut = write({{GfVec2f(50, 25), GfVec2f(150, 25), GfVec2f(50, 40), GfVec2f(50, 25)}}, solid);
    check(cut.find('Z') == std::string::npos && countOf(cut, "M") == 1, "a ring that is cut stays open");
    check(countOf(write({{GfVec2f(-9, -9), GfVec2f(-9, 90)}}, solid), "<path") == 0, "nothing of a line outside");
    check(countOf(write({}, solid), "<g") == 0, "no groups without lines");

    // One path for the dashes, and one for the round ends of the line itself.
    const std::string dashed = write({{GfVec2f(10, 10), GfVec2f(34, 10)}}, table({5, 2}, 2.0f));
    has(dashed, "<path stroke-linecap=\"butt\" d=\"M10 40L20 40M24 40L34 40\"/>\n<path d=\"M10 40L12 40M32 40L34 40\"/>");
    has(write({{GfVec2f(10, 10), GfVec2f(20, 10)}}, table({0, 2}, 2.0f)), "<path d=\"M10 40h0M14 40h0M18 40h0\"/>");
    has(write({{GfVec2f(10, 10), GfVec2f(20, 10)}}, table({}, 2.0f, 0.25f)), "<g stroke=\"#000000\" opacity=\"0.25\">");

    // Curves. This one is whole, then in dashes, then half outside.
    const auto circle = [](GfVec2f center) {
        std::vector<GfVec2f> points;
        for (int i = 0; i <= 48; ++i)
            points.push_back(center + GfVec2f(20.0f * std::cos(float(i % 48) * float(M_PI) / 24.0f),
                                              20.0f * std::sin(float(i % 48) * float(M_PI) / 24.0f)));
        return points;
    };
    const std::string ring = write({circle(GfVec2f(50, 25))}, solid);
    has(ring, "d=\"M70 25C");
    has(ring, " 70 25Z\"");
    check(countOf(ring, "M") == 1 && countOf(ring, "L") == 0 && ring.size() < 600, "a circle has only curves");
    const Drawing dashes = parse(write({circle(GfVec2f(50, 25))}, table({3, 1}, 2.0f)));
    double off = 0.0;
    size_t count = 0;
    for (const usdcc_npr::Stroke& stroke : dashes.layers.at(0).groups.at(0).strokes.strokes)
        count += stroke.flatStart;
    for (const usdcc_npr::StrokePoint& p : dashes.layers[0].groups[0].strokes.points)
        off = std::max(off, std::abs(double((p.p - GfVec2f(50, 25)).GetLength()) - 20.0));
    check(dashes.isGood && count == 16 && off < 0.05, "and dashes that follow it: " + std::to_string(off) + " off");
    const std::string part = write({circle(GfVec2f(100, 25))}, solid);
    check(countOf(part, "M") == 1 && countOf(part, "Z") == 0 && countOf(part, "L") == 0, "a half one in one piece");

    // The window need not start at the picture's corner.
    has(usdcc_npr::toSvg(strokesOf({{GfVec2f(10, 10), GfVec2f(20, 10)}}, solid), solid, GfRect2i(GfVec2i(5, 6), 40, 30),
                         0.1),
        "d=\"M5 26L15 26\"");

    // Two styles that look different and are of one type: each group has a name of its own.
    usdcc_npr::StyleEdits red;
    red.color = GfVec3f(1.0f, 0.0f, 0.2f);
    usdcc_npr::StyleSettings settings;
    settings.hidden.show = true;
    usdcc_npr::StyleTable two(settings, [&](const SdfPath&) { return &red; });
    two.add({});
    usdcc_npr::StyleBinding binding;
    binding.all = SdfPath("/Red");
    const int base = two.add(binding);
    usdcc_npr::Strokes strokes =
        strokesOf({{GfVec2f(10, 10), GfVec2f(20, 10)}, {GfVec2f(10, 20), GfVec2f(20, 20)}}, two);
    strokes.strokes[1].style += base;
    usdcc_npr::Stroke hidden = strokes.strokes[0];
    hidden.style = usdcc_npr::StyleTable::index(usdcc_npr::kLineCrease, true);
    hidden.line = 2;
    strokes.strokes.push_back(hidden);
    const std::string names = usdcc_npr::toSvg(strokes, two, window, 0.1);
    const size_t first = names.find("id=\"hidden-crease\""), second = names.find("id=\"crease\""),
                 third = names.find("id=\"crease-2\"");
    check(first < second && second < third && third != std::string::npos, "hidden lines first, and no name twice");
    has(names, "#ff007c");

    // Black comes before red by color, but not if it has a higher order.
    settings.line.order = 1;
    red.order = 0;
    usdcc_npr::StyleTable coats(settings, [&](const SdfPath&) { return &red; });
    coats.add({});
    coats.add(binding);
    const std::string ordered = usdcc_npr::toSvg(strokes, coats, window, 0.1);
    check(names.find("stroke=\"#000000\"", second - 60) < names.find("#ff007c"), "by color");
    check(ordered.find("#ff007c") < ordered.rfind("stroke=\"#000000\"") &&
              ordered.find("id=\"hidden-crease\"") < ordered.find("#ff007c"),
          "or in the order that the styles say, with hidden lines first all the same");
}

void testPicture()
{
    const UsdStageRefPtr stage = UsdStage::Open(scenePath);
    if (!stage)
        return check(false, "opens " + scenePath);
    std::vector<SdfPath> cameras;
    for (const UsdPrim& prim : stage->Traverse())
        if (prim.IsA<UsdGeomCamera>())
            cameras.push_back(prim.GetPath());
    check(!cameras.empty(), "has a camera");
    const std::string file = (folder / "picture.svg").string();
    size_t hiddenLines = 0;
    for (const SdfPath& camera : cameras)
        for (const bool dashes : {false, true})
        {
            std::printf("-- %s%s\n", camera.GetText(), dashes ? ", hidden lines and dashes" : "");
            std::string texts[2];
            for (const char* const visibility : {"clip", "rounding"})
            {
                method = visibility;
                const bool isClip = method == "clip";
                Viewport viewport(stage, camera);
                if (dashes)
                {
                    viewport.set("npr:hidden:show", VtValue(true));
                    viewport.set("npr:hidden:opacity", VtValue(0.5f));
                    viewport.set("npr:outline:width", VtValue(3.0f));
                    viewport.set("npr:outline:color", VtValue(GfVec3f(0.6f, 0.1f, 0.0f)));
                    viewport.set("npr:crease:dashes", VtValue(std::string("5 3 0 3")));
                }
                viewport.render();
                fs::remove(file);
                check(viewport.invoke("writeSvg", {{"file", VtValue(file)}}), "writes a file");
                texts[isClip] = read(file);
                if (!isClip)
                    continue;
                const Drawing drawing = parse(texts[isClip]);
                check(drawing.isGood && drawing.width == kSize && drawing.height == kSize, "is as the reader knows it");
                check(drawing.lineCount() > 0, "has lines: " + std::to_string(drawing.lineCount()));
                // The file has curves where the picture has straight pieces, so those must be tiny here.
                viewport.set("npr:curveTolerance", VtValue(0.01f));
                const Result picture = viewport.render();
                // A color has 8 bits in the file. Of two lines closer than the tolerance for curves the
                // file has one, which can leave as much of a pixel empty. And when the last dash of a line is shorter than half
                // the line's width, the file has a whole dot there and the picture only part of one.
                const std::vector<float> drawn = draw(drawing);
                float difference = compare(drawn, picture.color);
                // Where a mesh has a polygon that is a circle but for the tolerance, the file has the circle.
                const bool hasCurves = texts[isClip].find('C') != std::string::npos;
                const float allowed = hasCurves ? 0.1f : 0.01f;
                int others = countDifferences(drawn, picture.color, allowed);
                if (dashes)
                {
                    // In the file dashes run on from one object to the next, and those of two lines do
                    // not fill each other's gaps. So they are elsewhere, but nowhere beside a line.
                    viewport.set("npr:crease:dashes", VtValue(std::string("1 0")));
                    viewport.set("npr:hidden:dashes", VtValue(std::string("1 0")));
                    const Result lines = viewport.render();
                    difference = 0.0f;
                    others = 0;
                    for (size_t p = 3; p < drawn.size(); p += 4)
                    {
                        difference = std::max(difference, drawn[p] - lines.color[p]);
                        others += drawn[p] > lines.color[p] + allowed;
                    }
                }
                check(difference < (dashes || hasCurves ? 0.25f : 0.12f) && others < kSize * kSize / (hasCurves ? 50 : 100),
                      "looks like the picture: at most " + std::to_string(difference) + " off, " +
                          std::to_string(others) + " values by more than " + std::to_string(allowed));
                hiddenLines += countOf(texts[isClip], "id=\"hidden-");
            }
            check(texts[0] == texts[1], "is the same whatever the viewport uses");
        }
    check(hiddenLines > 0, "some have hidden lines");
}

// The ink styles, one after the other, and one whose width follows the distance and the shape: the file shows
// what the picture does.
void testInk()
{
    for (const char* const name :
         {"TechnicalPen", "GPen", "CalligraphyNib", "BrushPen", "ArchitectSketch", "FeltMarker", "Weight"})
        for (const bool dashes : {false, true})
        {
            std::printf("-- %s%s\n", name, dashes ? ", hidden lines and dashes" : "");
            const UsdStageRefPtr stage = UsdStage::CreateInMemory();
            stage->GetRootLayer()->SetSubLayerPaths({scenePath});
            const UsdPrim world = stage->OverridePrim(SdfPath("/World"));
            const bool isWeight = std::string(name) == "Weight";
            if (!isWeight)
                check(world.GetReferences().AddReference(USDCC_NPR_STYLES_DIR "/ink.usda",
                                                         SdfPath("/" + std::string(name))),
                      "has the style");
            method = "clip";
            Viewport viewport(stage, SdfPath("/Camera"));
            if (isWeight)
            {
                viewport.set("npr:width", VtValue(4.0f));
                viewport.set("npr:distanceWeight", VtValue(1.0f));
                viewport.set("npr:shapeWeight", VtValue(-0.7f));
                viewport.set("npr:crease:shapeWeight", VtValue(0.7f));
            }
            if (dashes)
                viewport.set("npr:hidden:show", VtValue(true));
            viewport.set("npr:curveTolerance", VtValue(0.03f));
            const Result picture = viewport.render();
            const std::string file = (folder / (std::string(name) + ".svg")).string();
            check(viewport.invoke("writeSvg", {{"file", VtValue(file)}}), "writes a file");
            const std::string text = read(file);
            const Drawing drawing = parse(text);
            check(drawing.isGood && drawing.lineCount() > 5, "has lines: " + std::to_string(drawing.lineCount()));
            check((countOf(text, "stroke=\"none\"") > 0) == (std::string(name) != "TechnicalPen"),
                  "has borders only where the width changes");
            for (const Drawing::Layer& layer : drawing.layers)
                for (const Drawing::Group& group : layer.groups)
                    for (const Drawing::Border& border : group.borders)
                        check(toLinear(border.color) == layer.color, "a border has the layer's color");
            const std::vector<float> drawn = draw(drawing);
            const float difference = compare(drawn, picture.color);
            const int others = countDifferences(drawn, picture.color, 0.1f);
            // Where a dash is shorter than the line is wide the file has a whole round end.
            check(difference < (dashes ? 0.5f : 0.35f) && others < 100,
                  "looks like the picture: at most " + std::to_string(difference) + " off, " + std::to_string(others) +
                      " values by more than 0.1");
        }
}

// The length of all lines in a file, without the ends of dashes.
double inkOf(const std::string& svg)
{
    const Drawing drawing = parse(svg);
    check(drawing.isGood, "is as the reader knows it");
    double length = 0.0;
    for (const Drawing::Layer& layer : drawing.layers)
        for (const Drawing::Group& group : layer.groups)
            for (const usdcc_npr::Stroke& stroke : group.strokes.strokes)
                for (size_t p = stroke.begin; p + 1 < stroke.end; ++p)
                    length += (group.strokes.points[p + 1].p - group.strokes.points[p].p).GetLength();
    return length;
}

void testShared()
{
    const std::string file = (folder / "shared.svg").string();
    const auto write = [&](Viewport& viewport) {
        viewport.render();
        fs::remove(file);
        check(viewport.invoke("writeSvg", {{"file", VtValue(file)}}), "writes a file");
        return read(file);
    };
    const auto expect = [](const char* what, double found, double expected, double tolerance) {
        check(std::abs(found - expected) < tolerance,
              std::string(what) + ": " + std::to_string(found) + " of " + std::to_string(expected));
    };

    std::printf("-- two panels beside each other\n");
    UsdStageRefPtr stage = newStage();
    // 40 pixels each way, with a side at the origin.
    UsdGeomMesh left = addPanel(stage, "/Left", 1.0f, 0.0f), right = addPanel(stage, "/Right", 1.0f, 0.0f);
    UsdGeomXformCommonAPI(left).SetTranslate(GfVec3d(-1, 0, 0));
    UsdGeomXformCommonAPI(right).SetTranslate(GfVec3d(1, 0, 0));
    Viewport panels(stage, SdfPath("/Camera"));
    expect("one line between them", inkOf(write(panels)), 280.0, 0.5);
    UsdGeomXformCommonAPI(right).SetTranslate(GfVec3d(1, 0.5, 0));
    expect("where they share it", inkOf(write(panels)), 290.0, 0.5);
    UsdGeomXformCommonAPI(right).SetTranslate(GfVec3d(1.1, 0, 0));
    expect("two lines with a gap", inkOf(write(panels)), 320.0, 0.5);

    std::printf("-- round parts on each other, then one of them turned\n");
    stage = newStage();
    UsdGeomXform tilted = UsdGeomXform::Define(stage, SdfPath("/Tilted"));
    UsdGeomXformCommonAPI(tilted).SetRotate(GfVec3f(-60, 0, 0));
    const double radius = 2.0, height = 1.5;
    for (const int i : {0, 1})
    {
        const SdfPath path("/Tilted/Part" + std::to_string(i));
        UsdGeomCylinder part = UsdGeomCylinder::Define(stage, path);
        part.CreateRadiusAttr().Set(radius);
        part.CreateHeightAttr().Set(height);
        UsdGeomXformCommonAPI(part).SetTranslate(GfVec3d(0, 0, height * (i - 0.5)));
    }
    // Of a circle that leans away: the whole one at the top, a half between the parts and one at the
    // bottom. And two sides.
    const double slant = 60.0 * M_PI / 180.0;
    double half = 0.0;
    for (int i = 0; i < 1000; ++i)
    {
        const double angle = M_PI * (i + 0.5) / 1000.0;
        half += M_PI / 1000.0 * radius * std::hypot(std::sin(angle), std::cos(angle) * std::cos(slant));
    }
    Viewport round(stage, SdfPath("/Camera"));
    const double sides = 4.0 * height * std::sin(slant);
    expect("one line between them", inkOf(write(round)), 20.0 * (4.0 * half + sides), 1.5);
    // Now their circles have other pieces, and each part hides bits of the other one's.
    UsdGeomXformCommonAPI(stage->GetPrimAtPath(SdfPath("/Tilted/Part1"))).SetRotate(GfVec3f(0, 0, 3.7f));
    const std::string turned = write(round);
    expect("still one line", inkOf(turned), 20.0 * (4.0 * half + sides), 4.0);
    check(countOf(turned, "<path") <= 3, "in one piece: " + std::to_string(countOf(turned, "<path")) + " paths");

    std::printf("-- hidden lines\n");
    stage = newStage();
    left = addPanel(stage, "/Left", 1.0f, 0.0f);
    right = addPanel(stage, "/Right", 1.0f, 0.0f);
    UsdGeomXformCommonAPI(left).SetTranslate(GfVec3d(-1, 0, 0));
    UsdGeomXformCommonAPI(right).SetTranslate(GfVec3d(1, 0, 0));
    addPanel(stage, "/Front", 3.0f, 1.0f);
    Viewport behind(stage, SdfPath("/Camera"));
    behind.set("npr:hidden:show", VtValue(true));
    const std::string dashed = write(behind);
    check(countOf(dashed, "id=\"hidden-border\"") == 1, "has hidden lines");
    const double ink = inkOf(dashed) - 480.0;
    behind.set("npr:hidden:dashes", VtValue(std::string("1 0")));
    expect("solid ones", inkOf(write(behind)) - 480.0, 280.0, 0.5);
    check(ink > 140.0 && ink < 250.0, "the dashes of two lines do not fill the gaps: " + std::to_string(ink));
}

// USD numbers the prototypes of instances in any order, which may not show in a file.
void testRepeat()
{
    const std::string file = (folder / "repeat.svg").string();
    // Two kinds of parts that share edges, with an instancer in one of them. `again` is instanced last.
    const auto draw = [&](const char* again, std::string* prototype) {
        UsdStageRefPtr stage = newStage();
        for (const char* const name : {"/Plate", "/Brick"})
        {
            stage->CreateClassPrim(SdfPath(name));
            UsdGeomCube::Define(stage, SdfPath(name + std::string("/Body"))).CreateSizeAttr().Set(1.0);
        }
        UsdGeomPointInstancer studs = UsdGeomPointInstancer::Define(stage, SdfPath("/Brick/Studs"));
        for (const char* const name : {"/Brick/Studs/Low", "/Brick/Studs/High"})
            UsdGeomCube::Define(stage, SdfPath(name)).CreateSizeAttr().Set(0.5);
        studs.CreatePrototypesRel().SetTargets({SdfPath("/Brick/Studs/Low"), SdfPath("/Brick/Studs/High")});
        studs.CreateProtoIndicesAttr().Set(VtIntArray{0, 1});
        studs.CreatePositionsAttr().Set(VtVec3fArray{GfVec3f(0, 0.75f, 0), GfVec3f(0, 1.25f, 0)});
        const auto place = [&](const char* name, const char* part, const GfVec3d& where) {
            UsdGeomXform placed = UsdGeomXform::Define(stage, SdfPath(name));
            placed.GetPrim().GetReferences().AddInternalReference(SdfPath(part));
            placed.GetPrim().SetInstanceable(true);
            UsdGeomXformCommonAPI(placed).SetTranslate(where);
        };
        UsdGeomXform world = UsdGeomXform::Define(stage, SdfPath("/World"));
        UsdGeomXformCommonAPI(world).SetRotate(GfVec3f(25, 35, 0));
        place("/World/A", "/Plate", GfVec3d(0, 0, 0));
        place("/World/B", "/Brick", GfVec3d(1, 0, 0));
        place("/World/C", "/Plate", GfVec3d(1, -1, 0));
        const UsdPrim last = stage->GetPrimAtPath(SdfPath(again));
        std::vector<UsdPrim> prims;
        for (const UsdPrim& prim : stage->GetPrimAtPath(SdfPath("/World")).GetChildren())
            if (prim.GetPrototype() == last.GetPrototype())
                prims.push_back(prim);
        for (const bool instanceable : {false, true})
            for (const UsdPrim& prim : prims)
                prim.SetInstanceable(instanceable);
        *prototype = stage->GetPrimAtPath(SdfPath("/World/A")).GetPrototype().GetName() <
                             stage->GetPrimAtPath(SdfPath("/World/B")).GetPrototype().GetName()
                         ? "A"
                         : "B";
        Viewport viewport(stage, SdfPath("/Camera"));
        viewport.set("npr:hidden:show", VtValue(true));
        viewport.render();
        fs::remove(file);
        check(viewport.invoke("writeSvg", {{"file", VtValue(file)}}), "writes a file");
        return read(file);
    };
    std::printf("-- prototypes in another order\n");
    std::string first, second;
    const std::string one = draw("/World/A", &first), other = draw("/World/B", &second);
    check(first != second, "the first is of " + first + ", then of " + second);
    check(countOf(one, "<path") > 5, "draws the parts: " + std::to_string(countOf(one, "<path")) + " paths");
    check(one == other, "the same file");
}

// A prism that stands for a cylinder: its rims are round in the file unless its sides have creases between them.
void testRound()
{
    constexpr int kSides = 16;
    const UsdStageRefPtr stage = newStage();
    const UsdGeomMesh prism = UsdGeomMesh::Define(stage, SdfPath("/Prism"));
    VtVec3fArray points;
    VtIntArray counts(kSides, 4), corners;
    for (const float z : {-1.0f, 1.0f})
        for (int i = 0; i < kSides; ++i)
            points.push_back({float(2.0 * std::cos(2.0 * M_PI * i / kSides)),
                              float(2.0 * std::sin(2.0 * M_PI * i / kSides)), z});
    for (int i = 0; i < kSides; ++i)
        for (const int corner : {i, (i + 1) % kSides, kSides + (i + 1) % kSides, kSides + i})
            corners.push_back(corner);
    counts.push_back(kSides);
    counts.push_back(kSides);
    for (int i = 0; i < kSides; ++i)
        corners.push_back(kSides - 1 - i);
    for (int i = 0; i < kSides; ++i)
        corners.push_back(kSides + i);
    prism.CreatePointsAttr().Set(points);
    prism.CreateFaceVertexCountsAttr().Set(counts);
    prism.CreateFaceVertexIndicesAttr().Set(corners);
    prism.CreateSubdivisionSchemeAttr().Set(UsdGeomTokens->none);
    UsdGeomXformCommonAPI(prism).SetRotate(GfVec3f(-60, 0, 0));

    const std::string file = (folder / "round.svg").string();
    Viewport viewport(stage, SdfPath("/Camera"));
    const auto write = [&](float crease) {
        viewport.set("npr:creaseAngle", VtValue(crease));
        viewport.render();
        fs::remove(file);
        check(viewport.invoke("writeSvg", {{"file", VtValue(file)}}), "writes a file");
        return read(file);
    };
    const std::string round = write(30.0f), angular = write(10.0f);
    // Of circles that lean away: the whole one at the top and a half at the bottom, and two sides.
    double half = 0.0;
    for (int i = 0; i < 1000; ++i)
    {
        const double angle = M_PI * (i + 0.5) / 1000.0;
        half += M_PI / 1000.0 * 2.0 * std::hypot(std::sin(angle), 0.5 * std::cos(angle));
    }
    const double expected = 20.0 * (3.0 * half + 4.0 * std::sin(M_PI / 3.0)), found = inkOf(round);
    check(std::abs(found - expected) < 0.7,
          "is as long as circles: " + std::to_string(found) + " of " + std::to_string(expected));
    check(countOf(round, "C") > 0, "has curves: " + std::to_string(countOf(round, "C")));
    check(countOf(angular, "C") == 0, "has none if the sides have creases between them");

    // Only the file has them unless the setting says so.
    viewport.set("npr:creaseAngle", VtValue(30.0f));
    std::vector<float> plain;
    for (const char* const where : {"", "svg", "never", "always", "maybe"})
    {
        const std::string name = where;
        if (!name.empty())
            viewport.set("npr:roundMeshes", VtValue(TfToken(name)));
        const Result picture = viewport.render();
        fs::remove(file);
        check(viewport.invoke("writeSvg", {{"file", VtValue(file)}}), "writes a file");
        const std::string text = read(file);
        check((countOf(text, "C") > 0) == (name != "never"), "the file with '" + name + "'");
        if (plain.empty())
            plain = picture.color;
        // The circles are up to 0.8 pixels beside the polygons.
        const int changed = countDifferences(plain, picture.color, 0.2f);
        check(name == "always" ? changed > 100 : changed == 0,
              "the picture: " + std::to_string(changed) + " values changed");
        const int others = countDifferences(draw(parse(text)), picture.color, 0.2f);
        if (name == "always" || name == "never")
            check(others < 40, "is like the file: " + std::to_string(others) + " values differ");
    }
}

UsdRenderProduct addProduct(const UsdStageRefPtr& stage, const char* path, const std::string& file)
{
    UsdRenderProduct product = UsdRenderProduct::Define(stage, SdfPath(path));
    product.CreateProductNameAttr().Set(TfToken(file));
    product.GetPrim().CreateAttribute(TfToken("npr:productType"), SdfValueTypeNames->Token, true).Set(TfToken("svg"));
    UsdRenderSettings(stage->GetPrimAtPath(SdfPath("/Render"))).GetProductsRel().AddTarget(SdfPath(path));
    return product;
}

void testProducts()
{
    // The panel goes from -3 to 3, and the camera sees 10 units.
    const UsdStageRefPtr stage = newStage();
    addPanel(stage, "/World/Panel", 3.0f, 0.0f);
    UsdGeomCamera closer = UsdGeomCamera::Define(stage, SdfPath("/Near"));
    closer.CreateProjectionAttr().Set(UsdGeomTokens->orthographic);
    closer.CreateHorizontalApertureAttr().Set(80.0f);
    closer.CreateVerticalApertureAttr().Set(80.0f);
    closer.CreateClippingRangeAttr().Set(GfVec2f(1, 21));
    UsdGeomXformCommonAPI(closer).SetTranslate(GfVec3d(1, 0, 10));

    UsdRenderSettings settings = UsdRenderSettings::Define(stage, SdfPath("/Render"));
    settings.CreateCameraRel().SetTargets({SdfPath("/Camera")});
    settings.CreateResolutionAttr().Set(GfVec2i(400, 400));
    settings.CreateProductsRel();
    const std::string plain = (folder / "plain.svg").string(), other = (folder / "other.svg").string(),
                      part = (folder / "part.svg").string(), wide = (folder / "wide.svg").string(),
                      raster = (folder / "raster.png").string(), deep = (folder / "new" / "deep.svg").string();
    addProduct(stage, "/Render/Plain", plain);
    UsdRenderProduct second = addProduct(stage, "/Render/Other", other);
    second.CreateCameraRel().SetTargets({SdfPath("/Near")});
    second.CreateResolutionAttr().Set(GfVec2i(80, 80));
    addProduct(stage, "/Render/Part", part).CreateDataWindowNDCAttr().Set(GfVec4f(0.5f, 0.75f, 1.0f, 1.0f));
    addProduct(stage, "/Render/Wide", wide).CreateResolutionAttr().Set(GfVec2i(400, 200));
    addProduct(stage, "/Render/Deep", deep);
    // Not for this renderer.
    UsdRenderProduct image = addProduct(stage, "/Render/Raster", raster);
    image.GetPrim().RemoveProperty(TfToken("npr:productType"));

    const auto clear = [&] {
        for (const std::string& file : {plain, other, part, wide, raster, deep})
            fs::remove(file);
    };
    // The box around all lines, from the top left corner.
    const auto box = [&](const std::string& file, int width, int height, GfVec4f expected) {
        const Drawing drawing = parse(read(file));
        check(drawing.isGood && drawing.width == width && drawing.height == height, "size of " + file);
        GfRange2f range;
        for (const Drawing::Layer& layer : drawing.layers)
            for (const Drawing::Group& group : layer.groups)
                for (const usdcc_npr::StrokePoint& p : group.strokes.points)
                    range.UnionWith(GfVec2f(p.p[0], float(height) - p.p[1]));
        const GfVec4f found(range.GetMin()[0], range.GetMin()[1], range.GetMax()[0], range.GetMax()[1]);
        check((found - expected).GetLength() < 0.01f, "lines at " + TfStringify(found));
    };

    std::printf("-- a viewport\n");
    clear();
    Viewport viewport(stage, SdfPath("/Camera"));
    viewport.activate("/Render");
    viewport.render();
    check(!fs::exists(plain), "writes nothing while someone works in it");

    std::printf("-- a renderer of files\n");
    viewport.set("enableInteractive", VtValue(false));
    viewport.render();
    box(plain, 400, 400, GfVec4f(80, 80, 320, 320));
    box(other, 80, 80, GfVec4f(0, 10, 60, 70));
    // The upper right corner's 200 by 100 pixels: the panel leaves through the left and the bottom.
    box(part, 200, 100, GfVec4f(-1.25f, 80, 120, 101.25f));
    // Wider than the camera, which then sees more to the sides.
    box(wide, 400, 200, GfVec4f(140, 40, 260, 160));
    check(fs::exists(deep), "makes a folder that is not there");
    check(!fs::exists(raster), "leaves products of other types alone");

    std::printf("-- edits\n");
    clear();
    viewport.render();
    check(!fs::exists(plain), "writes nothing again when nothing has changed");
    UsdGeomXformCommonAPI(closer).SetTranslate(GfVec3d(0, 0, 10));
    viewport.render();
    box(other, 80, 80, GfVec4f(10, 10, 70, 70));
    const std::string renamed = (folder / "renamed.svg").string();
    fs::remove(renamed);
    second.GetProductNameAttr().Set(TfToken(renamed));
    viewport.render();
    check(fs::exists(renamed), "follows the name of a product");

    settings.GetPrim().CreateAttribute(TfToken("npr:width"), SdfValueTypeNames->Float, true).Set(3.0f);
    viewport.render();
    const Drawing thick = parse(read(plain));
    check(thick.layers.size() == 1 && thick.layers[0].groups[0].width == 3.0f, "has the settings of the prim");

    // Each product has a height of its own: 400 pixels, 200, and a part of 400.
    viewport.set("npr:referenceHeight", VtValue(200.0f));
    viewport.render();
    const auto widthIn = [&](const std::string& file) {
        const Drawing drawing = parse(read(file));
        return drawing.layers.size() == 1 ? drawing.layers[0].groups[0].width : 0.0f;
    };
    check(widthIn(plain) == 6.0f && widthIn(wide) == 3.0f && widthIn(part) == 6.0f,
          "widths go by the reference height and the height of the product's whole picture");
    viewport.set("npr:referenceHeight", VtValue(0.0f));
    viewport.render();

    std::printf("-- a file that can't be written\n");
    second.GetProductNameAttr().Set(TfToken((folder / "plain.svg" / "x.svg").string()));
    viewport.render();
    check(fs::exists(plain), "writes the others all the same");
}

void testCommand()
{
    const UsdStageRefPtr stage = newStage();
    addPanel(stage, "/World/Panel", 3.0f, 0.0f);
    const std::string file = (folder / "command.svg").string(), other = (folder / "other.svg").string();
    fs::remove(file);
    fs::remove(other);
    Viewport viewport(stage, SdfPath("/Camera"));
    check(!viewport.invoke("writeSvg", {{"file", VtValue(file)}}) && !fs::exists(file), "nothing before a picture");
    viewport.render();
    check(!viewport.invoke("writeSvg"), "needs a file");
    check(!viewport.invoke("paint"), "knows no other command");
    viewport.set("npr:svgFile", VtValue(file));
    check(viewport.invoke("writeSvg") && parse(read(file)).isGood, "writes to the file in the settings");
    check(viewport.invoke("writeSvg", {{"file", VtValue(other)}}) && read(other) == read(file), "or to another one");
    check(!viewport.invoke("writeSvg", {{"file", VtValue(file + "/x.svg")}}), "says when it can't write");

    // While the renderer is at work: neither spoils the other.
    const Result before = viewport.render();
    for (int i = 0; i < 20; ++i)
    {
        viewport.set("npr:width", VtValue(2.0f + float(i % 2)));
        viewport.step();
        check(viewport.invoke("writeSvg"), "writes during a render");
        const Drawing drawing = parse(read(file));
        check(drawing.isGood && drawing.layers.size() == 1 && drawing.layers[0].groups[0].width == 2.0f + float(i % 2),
              "has the new width");
    }
    viewport.set("npr:width", VtValue(1.5f));
    check(viewport.render().color == before.color, "the picture is as before");
}

}  // namespace

int main(int argc, char** argv)
{
    const std::string name = argc > 1 ? argv[1] : "";
    const std::map<std::string, std::function<void()>> cases = {
        {"writer", testWriter}, {"picture", testPicture},   {"shared", testShared},  {"ink", testInk},
        {"round", testRound},   {"repeat", testRepeat},     {"products", testProducts},
        {"command", testCommand}};
    const auto found = cases.find(name);
    if (found == cases.end() || argc < 3 || ((name == "picture" || name == "ink") && argc < 4))
    {
        std::printf("svg_test <case> <folder for files> [scene]\n");
        return 2;
    }
    folder = argv[2];
    fs::create_directories(folder);
    if (argc > 3)
        scenePath = argv[3];
    found->second();
    std::printf("%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
