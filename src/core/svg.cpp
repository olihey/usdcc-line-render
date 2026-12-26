#include "core/svg.h"

#include "core/curve.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <utility>

using namespace pxr;

namespace ulr {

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

// One line as two paths' data.
class LineWriter
{
public:
    LineWriter(const GfRect2i& window, float width, const std::vector<double>& pattern, double tolerance)
        : _left(window.GetMinX()), _top(window.GetMaxY() + 1), _width(window.GetWidth()),
          _height(window.GetHeight()), _lineWidth(width), _reach(0.5 * width + 0.5), _pattern(pattern),
          _tolerance(tolerance)
    {
    }

    void add(const Strokes& strokes, const Stroke& stroke)
    {
        Run line;
        line.isClosed = stroke.closed;
        for (size_t i = stroke.begin; i < stroke.end; ++i)
        {
            line.points.push_back(_place(strokes.points[i]));
            line.distances.push_back(strokes.points[i].distance);
        }
        const GfVec2d first = line.points[0];
        if (std::all_of(line.points.begin(), line.points.end(), [&](const GfVec2d& p) { return p == first; }))
            return _addDot(first);
        if (_pattern.empty() && line.isClosed)
            _startOutside(&line);
        for (Run& run : _cut(line))
            _add(std::move(run));
    }

    const std::string& round() const { return _round; }
    const std::string& flat() const { return _flat; }

private:
    // What is left of a line within the window.
    struct Run
    {
        std::vector<GfVec2d> points;
        std::vector<double> distances;
        bool isClosed = false;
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
                run.isCutAtStart = from > 0.0;
                runs.push_back(run);
            }
            runs.back().points.push_back(to < 1.0 ? a + along * to : line.points[i + 1]);
            runs.back().distances.push_back(distance + length * to);
            runs.back().isCutAtEnd = to < 1.0;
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
        const SmoothLine line(std::move(run.points), std::move(run.distances), run.isClosed, _tolerance);
        if (_pattern.empty())
            return _addPieces(line.pieces(), run.isClosed, &_round);
        for (Dash dash : findDashes(_pattern, first, last))
        {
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

    void _addDot(const GfVec2d& p)
    {
        if (!_isInside(p))
            return;
        _round += 'M';
        _append(p, &_round);
        _round += "h0";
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
    double _reach;  // how far outside the window a line can still be seen inside
    const std::vector<double>& _pattern;
    double _tolerance;
    std::string _round, _flat;
};

}  // namespace

std::string toSvg(const Strokes& strokes, const StyleTable& styles, const GfRect2i& window, double tolerance)
{
    const std::string width = std::to_string(window.GetWidth()), height = std::to_string(window.GetHeight());
    std::string text = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" +
                       width + "\" height=\"" + height + "\" viewBox=\"0 0 " + width + " " + height +
                       "\" fill=\"none\" stroke-linecap=\"round\" stroke-linejoin=\"round\">\n";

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
            const int order = StyleTable::drawOrder(style);
            const float strokeWidth = styles.styles()[size_t(style)].width;
            const auto [found, isNew] = known.emplace(std::make_pair(order, strokeWidth), groups.size());
            if (isNew)
            {
                const std::string type = lineTypeName(LineType(order % kLineTypeCount));
                groups.push_back({(order < kLineTypeCount ? "hidden-" : "") + type, strokeWidth, {}});
            }
            std::vector<size_t>& lines = groups[found->second].lines;
            lines.insert(lines.end(), linesOf[size_t(style)].begin(), linesOf[size_t(style)].end());
        }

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
                        if (!line.flat().empty())
                            part += "<path stroke-linecap=\"butt\" d=\"" + line.flat() + "\"/>\n";
                        if (!line.round().empty())
                            part += "<path d=\"" + line.round() + "\"/>\n";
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
        text += "<g stroke=\"" + toHex(layer.color) + "\"";
        if (layer.opacity < 1.0f)
            text += " opacity=\"" + toText(layer.opacity) + "\"";
        text += ">\n" + content + "</g>\n";
    }
    return text + "</svg>\n";
}

}  // namespace ulr
