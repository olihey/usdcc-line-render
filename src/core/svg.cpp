#include "core/svg.h"

#include "core/curve.h"
#include "core/paint.h"
#include "core/pencil.h"
#include "core/ribbon.h"
#include "core/spray.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

constexpr size_t kLinesPerTask = 512;

// Thousandths, without a needless zero, and with a point whatever the user's language has.
void append(double value, std::string* text)
{
    int64_t thousandths = std::llround(value * 1000.0);
    if (thousandths < 0)
    {
        *text += '-';
        thousandths = -thousandths;
    }
    *text += std::to_string(thousandths / 1000);
    if (int64_t rest = thousandths % 1000)
    {
        *text += '.';
        for (int64_t digit = 100; rest > 0; digit /= 10)
        {
            *text += char('0' + rest / digit);
            rest %= digit;
        }
    }
}

std::string toText(double value)
{
    std::string text;
    append(value, &text);
    return text;
}

// "#rrggbb", which is in sRGB.
std::string toHex(const GfVec3f& linear)
{
    std::string text = "#";
    for (int i = 0; i < 3; ++i)
    {
        const float c = std::clamp(linear[i], 0.0f, 1.0f);
        const float encoded = c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
        const int byte = int(std::lround(encoded * 255.0f));
        text += "0123456789abcdef"[byte / 16];
        text += "0123456789abcdef"[byte % 16];
    }
    return text;
}

// Pixels. A shorter line is a dot.
constexpr double kNoLength = 0.02;

// One line as the data of up to three paths.
class LineWriter
{
public:
    LineWriter(const GfRect2i& window, float width, const std::vector<double>& pattern, double tolerance)
        : _left(window.GetMinX()), _top(window.GetMaxY() + 1), _width(window.GetWidth()),
          _height(window.GetHeight()), _lineWidth(width), _pattern(pattern), _tolerance(tolerance)
    {
    }

    void add(const Strokes& strokes, const Stroke& stroke)
    {
        Run line;
        line.isClosed = stroke.closed;
        line.isFlatAtStart = stroke.flatStart;
        line.isFlatAtEnd = stroke.flatEnd;
        double widest = _lineWidth;
        bool isEven = true;
        for (size_t i = stroke.begin; i < stroke.end; ++i)
        {
            const double width = strokes.points[i].width;
            widest = std::max(widest, width);
            isEven = isEven && std::abs(width - _lineWidth) < 1e-3;
        }
        _reach = 0.5 * widest + 0.5;
        for (size_t i = stroke.begin; i < stroke.end; ++i)
        {
            if (!isEven)
                line.widths.push_back(strokes.points[i].width);
            line.points.push_back(_place(strokes.points[i]));
            line.distances.push_back(strokes.points[i].distance);
        }
        const GfVec2d first = line.points[0];
        if (std::all_of(line.points.begin(), line.points.end(), [&](const GfVec2d& p) { return p == first; }))
            return isEven ? _addDot(first) : _addCircle(first, widest);
        // The dots of marks have a length that no one can see, for what draws along them.
        if (!isEven && !line.isClosed && line.points.size() == 2 && line.widths[0] == line.widths[1] &&
            (line.points[1] - first).GetLength() < kNoLength)
            return _addCircle(first, line.widths[0]);
        if (_pattern.empty() && line.isClosed && isEven)
            _startOutside(&line);
        for (Run& run : _cut(line))
            _add(std::move(run));
    }

    const std::string& round() const { return _round; }
    const std::string& flat() const { return _flat; }
    // To be filled.
    const std::string& border() const { return _border; }

private:
    // What is left of a line within the window.
    struct Run
    {
        std::vector<GfVec2d> points;
        std::vector<double> distances;
        std::vector<double> widths;  // empty if they are the line's
        bool isClosed = false;
        bool isFlatAtStart = false, isFlatAtEnd = false;
        bool isCutAtStart = false, isCutAtEnd = false;
    };

    // SVG counts from the top.
    GfVec2d _place(const StrokePoint& point) const { return GfVec2d(point.p[0] - _left, _top - point.p[1]); }

    bool _isInside(const GfVec2d& p) const
    {
        return p[0] >= -_reach && p[1] >= -_reach && p[0] <= _width + _reach && p[1] <= _height + _reach;
    }

    static void _append(const GfVec2d& p, std::string* path)
    {
        append(p[0], path);
        *path += ' ';
        append(p[1], path);
    }

    // A ring that leaves the window has its ends there, and not also where it happens to start.
    void _startOutside(Run* ring) const
    {
        std::vector<GfVec2d>& points = ring->points;
        const auto outside =
            std::find_if(points.begin(), points.end(), [&](const GfVec2d& p) { return !_isInside(p); });
        if (outside == points.end() || outside == points.begin())
            return;
        points.pop_back();
        std::rotate(points.begin(), outside, points.end());
        points.push_back(points[0]);
        for (size_t i = 1; i < points.size(); ++i)
            ring->distances[i] = ring->distances[i - 1] + (points[i] - points[i - 1]).GetLength();
    }

    // The parts that can leave a mark in the window. The lines go on for a while beyond it, which an SVG
    // viewer hides, but an editor does not.
    std::vector<Run> _cut(const Run& line) const
    {
        if (std::all_of(line.points.begin(), line.points.end(), [&](const GfVec2d& p) { return _isInside(p); }))
            return {line};
        std::vector<Run> runs;
        bool goesOn = false;
        for (size_t i = 0; i + 1 < line.points.size(); ++i)
        {
            const GfVec2d a = line.points[i], along = line.points[i + 1] - a;
            const double distance = line.distances[i], length = line.distances[i + 1] - distance;
            const auto addWidth = [&](double t, Run* run) {
                if (!line.widths.empty())
                    run->widths.push_back(line.widths[i] + (line.widths[i + 1] - line.widths[i]) * t);
            };
            double from = 0.0, to = 1.0;
            if (!_cut(a, line.points[i + 1], &from, &to))
            {
                // A piece without a length does not end a line.
                goesOn = goesOn && along == GfVec2d(0.0);
                continue;
            }
            if (!goesOn || from > 0.0)
            {
                Run run;
                run.points.push_back(a + along * from);
                run.distances.push_back(distance + length * from);
                addWidth(from, &run);
                run.isCutAtStart = from > 0.0;
                run.isFlatAtStart = line.isFlatAtStart && i == 0 && from == 0.0;
                runs.push_back(run);
            }
            runs.back().points.push_back(to < 1.0 ? a + along * to : line.points[i + 1]);
            runs.back().distances.push_back(distance + length * to);
            addWidth(to, &runs.back());
            runs.back().isCutAtEnd = to < 1.0;
            runs.back().isFlatAtEnd = line.isFlatAtEnd && i + 2 == line.points.size() && to == 1.0;
            goesOn = to >= 1.0;
        }
        return runs;
    }

    bool _cut(const GfVec2d& a, const GfVec2d& b, double* from, double* to) const
    {
        const GfVec2d along = b - a, size(_width, _height);
        for (int i = 0; i < 2; ++i)
        {
            const double low = -_reach - a[i], high = size[i] + _reach - a[i];
            if (along[i] == 0.0)
            {
                if (low > 0.0 || high < 0.0)
                    return false;
                continue;
            }
            const double x = low / along[i], y = high / along[i];
            *from = std::max(*from, std::min(x, y));
            *to = std::min(*to, std::max(x, y));
        }
        return *from < *to;
    }

    void _add(Run run)
    {
        const double first = run.distances.front(), last = run.distances.back();
        std::vector<WidthAt> widths;
        for (size_t i = 0; i < run.widths.size(); ++i)
            widths.push_back({run.distances[i], run.widths[i]});
        const SmoothLine line(std::move(run.points), std::move(run.distances), run.isClosed, _tolerance);
        if (_pattern.empty())
        {
            if (!widths.empty())
                return _addRibbon(line.pieces(), widths, run.isFlatAtStart, run.isFlatAtEnd);
            if (run.isFlatAtStart == run.isFlatAtEnd)
                return _addPieces(line.pieces(), run.isClosed, run.isFlatAtStart ? &_flat : &_round);
        }
        // What is flat at one end only is a dash too.
        for (Dash dash : _pattern.empty() ? std::vector<Dash>{{first, last, false, false}}
                                          : findDashes(_pattern, first, last))
        {
            const bool isDot = dash.begin == dash.end;
            dash.flatStart = dash.flatStart || (run.isFlatAtStart && !isDot && dash.begin <= first);
            dash.flatEnd = dash.flatEnd || (run.isFlatAtEnd && !isDot && dash.end >= last);
            if (!widths.empty())
            {
                _addRibbon(line, widths, dash);
                continue;
            }
            // Nobody sees the ends outside the window.
            dash.flatStart = dash.flatStart || (run.isCutAtStart && dash.begin <= first);
            dash.flatEnd = dash.flatEnd || (run.isCutAtEnd && dash.end >= last);
            const double length = dash.end - dash.begin;
            const bool isFlat = dash.flatStart || dash.flatEnd;
            if (length > 0.0)
                _addPieces(line.cut(dash.begin, dash.end), false, isFlat ? &_flat : &_round);
            else if (!isFlat)
                _addDot(line.at(dash.begin));
            if (length <= 0.0 || !isFlat || (dash.flatStart && dash.flatEnd))
                continue;
            // A path has one kind of end, so the round one comes once more. It goes back into the dash for a
            // bit: no gap shows there then. The other end is round too, so it must stay within the dash.
            const double back = std::min(length - 0.5 * _lineWidth, std::max(_lineWidth, 1.0));
            if (back <= 0.0)
                _addDot(line.at(dash.flatStart ? dash.end : dash.begin));
            else if (dash.flatStart)
                _addPieces(line.cut(dash.end - back, dash.end), false, &_round);
            else
                _addPieces(line.cut(dash.begin, dash.begin + back), false, &_round);
        }
    }

    void _addRibbon(const std::vector<Bezier>& pieces, const std::vector<WidthAt>& widths, bool flatStart,
                    bool flatEnd)
    {
        for (const std::vector<Bezier>& curves : findRibbon(pieces, widths, flatStart, flatEnd, _tolerance))
            _addPieces(curves, true, &_border);
    }

    void _addRibbon(const SmoothLine& line, const std::vector<WidthAt>& widths, const Dash& dash)
    {
        const auto widthAt = [&](double distance) {
            size_t i = 1;
            while (i + 1 < widths.size() && widths[i].distance < distance)
                ++i;
            const WidthAt &a = widths[i - 1], &b = widths[i];
            const double length = b.distance - a.distance;
            const double t = length > 0.0 ? std::clamp((distance - a.distance) / length, 0.0, 1.0) : 0.0;
            return WidthAt{distance, a.width + (b.width - a.width) * t};
        };
        std::vector<WidthAt> part = {widthAt(dash.begin)};
        for (const WidthAt& at : widths)
            if (at.distance > dash.begin && at.distance < dash.end)
                part.push_back(at);
        part.push_back(widthAt(dash.end));
        std::vector<Bezier> pieces = line.cut(dash.begin, dash.end);
        if (pieces.empty())
        {
            const GfVec2d dot = line.at(dash.begin);
            pieces.push_back({{dot, dot, dot, dot}, true});
        }
        _addRibbon(pieces, part, dash.flatStart, dash.flatEnd);
    }

    void _addDot(const GfVec2d& p)
    {
        if (!_isInside(p))
            return;
        _round += 'M';
        _append(p, &_round);
        _round += "h0";
    }

    // One that is not as wide as the line.
    void _addCircle(const GfVec2d& p, double width)
    {
        if (!_isInside(p) || !(width > 0.0))
            return;
        const GfVec2d radii(0.5 * width), over(width, 0.0);
        _border += 'M';
        _append(p - GfVec2d(radii[0], 0.0), &_border);
        for (const GfVec2d& way : {over, -over})
        {
            _border += 'a';
            _append(radii, &_border);
            _border += " 0 1 0 ";
            _append(way, &_border);
        }
        _border += 'Z';
    }

    static void _addPieces(const std::vector<Bezier>& pieces, bool isClosed, std::string* path)
    {
        if (pieces.empty())
            return;
        *path += 'M';
        _append(pieces[0].p[0], path);
        for (size_t i = 0; i < pieces.size(); ++i)
        {
            const Bezier& piece = pieces[i];
            // The way back to the start is what Z draws.
            if (isClosed && piece.straight && i + 1 == pieces.size() && i > 1)
                break;
            // A letter counts until the next one.
            const bool isNew = i == 0 || piece.straight != pieces[i - 1].straight;
            *path += isNew ? (piece.straight ? 'L' : 'C') : ' ';
            for (int p = piece.straight ? 3 : 1; p < 4; ++p)
            {
                _append(piece.p[p], path);
                if (p < 3)
                    *path += ' ';
            }
        }
        if (isClosed)
            *path += 'Z';
    }

    double _left, _top, _width, _height, _lineWidth;
    double _reach = 0.0;  // how far outside the window a line can still be seen inside
    const std::vector<double>& _pattern;
    double _tolerance;
    std::string _round, _flat, _border;
};

// How dark the shadow of a sheet of paper is.
constexpr double kPaperShadow = 0.35;
// How wide a cut is, in units of the file.
constexpr double kCutWidth = 0.25;

std::string headOf(const GfRect2i& window, const std::string& more = {})
{
    const std::string width = std::to_string(window.GetWidth()), height = std::to_string(window.GetHeight());
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<svg xmlns=\"http://www.w3.org/2000/svg\"" + more + " width=\"" + width +
           "\" height=\"" + height + "\" viewBox=\"0 0 " + width + " " + height +
           "\" fill=\"none\" stroke-linecap=\"round\" stroke-linejoin=\"round\">\n";
}

// How far a border of paper may be off at least: it is cut by hand, and a file with all of its pixels would be large.
constexpr double kPaperTolerance = 0.3;

// Borders as one path. What goes around the other way is a hole.
std::string pathOf(const std::vector<Border>& borders, const GfRect2i& window, double tolerance)
{
    std::string path;
    const auto add = [&](const GfVec2d& p) {
        append(p[0] - window.GetMinX(), &path);
        path += ' ';
        append(window.GetMaxY() + 1 - p[1], &path);
    };
    for (const Border& border : borders)
    {
        if (border.size() < 3)
            continue;
        std::vector<GfVec2d> points(border.begin(), border.end());
        points.push_back(points.front());
        std::vector<double> distances(1, 0.0);
        for (size_t i = 1; i < points.size(); ++i)
            distances.push_back(distances.back() + (points[i] - points[i - 1]).GetLength());
        const SmoothLine line(std::move(points), std::move(distances), true, std::max(tolerance, kPaperTolerance));
        bool isFirst = true;
        for (const Bezier& piece : line.pieces())
        {
            if (isFirst)
            {
                path += 'M';
                add(piece.p[0]);
                isFirst = false;
            }
            path += piece.straight ? 'L' : 'C';
            for (int p = piece.straight ? 3 : 1; p < 4; ++p)
            {
                add(piece.p[p]);
                if (p < 3)
                    path += ' ';
            }
        }
        if (!isFirst)
            path += 'Z';
    }
    return path;
}

// The paths of all sheets, and of their shadows.
std::vector<std::pair<std::string, std::string>> pathsOf(const CutPaper& paper, const GfRect2i& window, double tolerance)
{
    std::vector<std::pair<std::string, std::string>> paths(paper.sheets.size());
    WorkParallelForN(
        paths.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                paths[i] = {pathOf(paper.sheets[i].borders, window, tolerance), pathOf(paper.sheets[i].shadow, window, tolerance)};
        },
        1);
    return paths;
}

}  // namespace

std::string toCuts(const CutPaper& paper, const GfRect2i& window, double tolerance)
{
    std::string text = headOf(window, " xmlns:inkscape=\"http://www.inkscape.org/namespaces/inkscape\"");
    const auto paths = pathsOf(paper, window, tolerance);
    for (size_t i = 0; i < paths.size(); ++i)
    {
        if (paths[i].first.empty())
            continue;
        const PaperSheet& sheet = paper.sheets[i];
        const std::string name = "sheet-" + std::to_string(sheet.piece + 1) + "-" + std::to_string(sheet.tone + 1);
        text += "<g id=\"" + name + "\" inkscape:groupmode=\"layer\" inkscape:label=\"" + name + "\" stroke=\"" +
                toHex(sheet.color) + "\" stroke-width=\"" + toText(kCutWidth) + "\">\n<path d=\"" + paths[i].first + "\"/>\n</g>\n";
    }
    return text + "</svg>\n";
}

std::string toSvg(const Strokes& strokes, const StyleTable& styles, const GfRect2i& window, double tolerance, const CutPaper* paper)
{
    std::string text = headOf(window);
    if (paper && !paper->sheets.empty())
    {
        const auto paths = pathsOf(*paper, window, tolerance);
        text += "<g id=\"paper\">\n";
        for (size_t i = 0; i < paths.size(); ++i)
        {
            const PaperSheet& sheet = paper->sheets[i];
            if (i == 0 || paper->sheets[i - 1].piece != sheet.piece)
                text += std::string(i == 0 ? "" : "</g>\n") + "<g id=\"paper-" + std::to_string(sheet.piece + 1) + "\">\n";
            if (!paths[i].second.empty())
                text += "<path fill=\"#000000\" opacity=\"" + toText(kPaperShadow) + "\" d=\"" + paths[i].second + "\"/>\n";
            if (!paths[i].first.empty())
                text += "<path fill=\"" + toHex(sheet.color) + "\" d=\"" + paths[i].first + "\"/>\n";
        }
        text += "</g>\n</g>\n";
    }

    // The strokes of each style, and its dashes.
    const std::vector<Stroke>& all = strokes.strokes;
    std::vector<std::vector<size_t>> linesOf(styles.styles().size());
    for (size_t i = 0; i < all.size(); ++i)
        linesOf[size_t(all[i].style)].push_back(i);
    std::vector<std::vector<double>> patterns;
    for (const LineStyle& style : styles.styles())
        patterns.push_back(dashPattern(style));

    std::set<std::string> ids;
    for (const StyleLayer& layer : styles.layers())
    {
        // Prims ask for styles one by one, and many of those look the same. Hidden before visible and
        // then by type, as the styles are in order.
        struct Group
        {
            std::string name;
            float width;
            std::vector<size_t> lines;
        };
        std::vector<Group> groups;
        std::map<std::pair<int, float>, size_t> known;
        for (const int style : layer.styles)
        {
            if (linesOf[size_t(style)].empty())
                continue;
            // Behind clear surfaces, all levels that look the same are one group.
            const bool isMarks = styles.isArea(style);
            const int order = isMarks                        ? -1 - kLineTypeCount
                              : StyleTable::isThrough(style) ? -1 - int(StyleTable::typeOf(style))
                                                             : StyleTable::drawOrder(style);
            const float strokeWidth = styles.styles()[size_t(style)].width;
            const auto [found, isNew] = known.emplace(std::make_pair(order, strokeWidth), groups.size());
            if (isNew)
            {
                const std::string type = lineTypeName(StyleTable::typeOf(style));
                const char* const part = StyleTable::isHidden(style)       ? "hidden-"
                                         : StyleTable::isUnder(style)      ? "under-"
                                         : StyleTable::isReflection(style) ? "reflection-"
                                         : StyleTable::isThrough(style)    ? "through-"
                                                                           : "";
                // The only areas in a file are marks on surfaces and painted fur, as it has no smoke.
                groups.push_back({isMarks ? "marks" : part + type, strokeWidth, {}});
            }
            std::vector<size_t>& lines = groups[found->second].lines;
            lines.insert(lines.end(), linesOf[size_t(style)].begin(), linesOf[size_t(style)].end());
        }

        // A file has no grain and no hairs, so the line of a stick has its mean tone, and paint its mean color.
        const auto hexOf = [&layer](const GfVec3f& color, const GfVec3f& mixColor) {
            return toHex(layer.medium == Medium::kOil ? oilTone(layer.oil, mixColor, color) : color);
        };
        const std::string color = hexOf(layer.color, layer.oil.mixColor);
        const double tone =
            double(layer.opacity) * (stickOf(layer)                       ? pencilTone(*stickOf(layer))
                                     : layer.medium == Medium::kAirbrush ? sprayTone(layer.spray)
                                                                         : 1.0);
        const std::string opacity = tone < 1.0 ? " opacity=\"" + toText(tone) + "\"" : "";
        std::string content;
        for (const Group& group : groups)
        {
            std::vector<std::string> parts((group.lines.size() + kLinesPerTask - 1) / kLinesPerTask);
            WorkParallelForN(
                parts.size(),
                [&](size_t begin, size_t end) {
                    const size_t last = std::min(end * kLinesPerTask, group.lines.size());
                    for (size_t i = begin * kLinesPerTask; i < last; ++i)
                    {
                        const Stroke& stroke = all[group.lines[i]];
                        LineWriter line(window, group.width, patterns[size_t(stroke.style)], tolerance);
                        line.add(strokes, stroke);
                        std::string& part = parts[i / kLinesPerTask];
                        const bool isPair = !line.flat().empty() && !line.round().empty();
                        const bool isOwn = stroke.color || stroke.mixColor;
                        const std::string tint = isOwn ? hexOf(stroke.color.value_or(layer.color),
                                                               stroke.mixColor.value_or(layer.oil.mixColor))
                                                       : color;
                        const std::string look = (layer.buildup ? opacity : std::string()) +
                                                 (isOwn ? " stroke=\"" + tint + "\"" : std::string());
                        const std::string own = isPair ? std::string() : look;
                        const bool isGroup = isPair && !look.empty();
                        if (isGroup)
                            part += "<g" + look + ">\n";
                        if (!line.flat().empty())
                            part += "<path stroke-linecap=\"butt\"" + own + " d=\"" + line.flat() + "\"/>\n";
                        if (!line.round().empty())
                            part += "<path" + own + " d=\"" + line.round() + "\"/>\n";
                        if (!line.border().empty())
                            part += "<path fill=\"" + tint + "\" stroke=\"none\"" +
                                    (layer.buildup && !isGroup ? opacity : std::string()) + " d=\"" + line.border() +
                                    "\"/>\n";
                        if (isGroup)
                            part += "</g>\n";
                    }
                },
                1);
            std::string paths;
            for (const std::string& part : parts)
                paths += part;
            if (paths.empty())
                continue;
            // Editors show an id as the name of a group, and two groups may not share one.
            std::string id = group.name;
            for (int i = 2; !ids.insert(id).second; ++i)
                id = group.name + "-" + std::to_string(i);
            content += "<g id=\"" + id + "\" stroke-width=\"" + toText(group.width) + "\">\n" + paths + "</g>\n";
        }
        if (content.empty())
            continue;
        // A line that lies over the ones before it is transparent by itself.
        text += "<g stroke=\"" + color + "\"" + (layer.buildup ? "" : opacity) + ">\n" + content + "</g>\n";
    }
    return text + "</svg>\n";
}

}  // namespace usdcc_npr
