#include "core/hiding.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Pixels of the picture between two places where a line is looked at, and how often a change is looked for more
// closely.
constexpr double kLookEvery = 4.0;
constexpr int kBisections = 8;

}  // namespace

void hideWhere(const std::function<bool(const GfVec2f& p, double depth)>& isHidden, const StyleTable& styles,
               Strokes* strokes)
{
    if (strokes->strokes.empty())
        return;
    // Where each stroke gets hidden or comes into sight again: a number of a point, and the part of the way to the next.
    struct Looked
    {
        bool startsHidden = false;
        std::vector<double> changes;
    };
    std::vector<Looked> looked(strokes->strokes.size());
    WorkParallelForN(looked.size(), [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i)
        {
            const Stroke& stroke = strokes->strokes[i];
            if (StyleTable::isHidden(stroke.style))
                continue;
            const auto hiddenAt = [&](double place) {
                const size_t first = std::min(size_t(place), stroke.end - 2);
                const StrokePoint &a = strokes->points[first], &b = strokes->points[first + 1];
                const double t = place - double(first);
                return isHidden(a.p + (b.p - a.p) * float(t), a.depth + (b.depth - a.depth) * t);
            };
            bool was = looked[i].startsHidden = hiddenAt(double(stroke.begin));
            double before = double(stroke.begin);
            for (size_t p = stroke.begin; p + 1 < stroke.end; ++p)
            {
                const double length = double((strokes->points[p + 1].p - strokes->points[p].p).GetLength());
                const int count = std::max(1, int(std::ceil(length / kLookEvery)));
                for (int k = 1; k <= count; ++k)
                {
                    const double here = double(p) + double(k) / count;
                    if (const bool is = hiddenAt(here); is != was)
                    {
                        double low = before, high = here;
                        for (int step = 0; step < kBisections; ++step)
                        {
                            const double middle = 0.5 * (low + high);
                            (hiddenAt(middle) == was ? low : high) = middle;
                        }
                        looked[i].changes.push_back(0.5 * (low + high));
                        was = is;
                    }
                    before = here;
                }
            }
        }
    });

    Strokes out;
    out.points.reserve(strokes->points.size());
    out.strokes.reserve(strokes->strokes.size());
    // The points of a stroke between two places on it, which are those of another turn of a closed one if `turned`.
    const auto addPoints = [&](double from, double to, float turned) {
        const auto add = [&](StrokePoint point) {
            point.distance += turned;
            // Where two parts of a closed one meet there would be two of them.
            if (out.points.empty() || out.strokes.empty() || out.points.size() == out.strokes.back().begin ||
                out.points.back().p != point.p)
                out.points.push_back(point);
        };
        const auto at = [&](double place, size_t last) {
            const size_t first = std::min(size_t(place), last - 1);
            const double t = place - double(first);
            return t == 0.0 ? strokes->points[first] : mix(strokes->points[first], strokes->points[first + 1], t);
        };
        const size_t last = size_t(std::ceil(to));
        add(at(from, last));
        for (size_t p = size_t(from) + 1; double(p) < to; ++p)
            add(strokes->points[p]);
        add(double(last) == to ? strokes->points[last] : at(to, last));
    };
    for (size_t i = 0; i < looked.size(); ++i)
    {
        const Stroke& stroke = strokes->strokes[i];
        const std::vector<double>& changes = looked[i].changes;
        const int hiddenStyle = StyleTable::isReflection(stroke.style) ? -1 : StyleTable::hiddenOf(stroke.style);
        const auto begin = [&](bool hidden) {
            const int style = hidden ? hiddenStyle : stroke.style;
            if (style < 0 || !styles.draws(style))
                return false;
            Stroke part = stroke;
            part.begin = out.points.size();
            part.style = style;
            out.strokes.push_back(part);
            return true;
        };
        const auto finish = [&](bool hidden) {
            Stroke& part = out.strokes.back();
            part.end = out.points.size();
            if (part.end - part.begin < 2)
            {
                out.points.resize(part.begin);
                out.strokes.pop_back();
                return;
            }
            if (hidden)
                for (size_t p = part.begin; p < part.end; ++p)
                    out.points[p].width = styles.styles()[size_t(part.style)].width;
        };
        if (changes.empty())
        {
            if (looked[i].startsHidden && !begin(true))
                continue;
            if (!looked[i].startsHidden)
            {
                // As it was, whatever its style.
                Stroke same = stroke;
                same.begin = out.points.size();
                out.strokes.push_back(same);
            }
            out.points.insert(out.points.end(), strokes->points.begin() + std::ptrdiff_t(stroke.begin),
                              strokes->points.begin() + std::ptrdiff_t(stroke.end));
            finish(looked[i].startsHidden);
            continue;
        }
        const double first = double(stroke.begin), last = double(stroke.end - 1);
        const float around = strokes->points[stroke.end - 1].distance - strokes->points[stroke.begin].distance;
        bool hidden = looked[i].startsHidden;
        // The first part of a closed stroke is the end of its last one.
        const bool isRound = stroke.closed && changes.size() % 2 == 0;
        for (size_t k = 0; k <= changes.size(); ++k, hidden = !hidden)
        {
            if (k == 0 && isRound)
                continue;
            const double from = k == 0 ? first : changes[k - 1], to = k == changes.size() ? last : changes[k];
            if (!begin(hidden))
                continue;
            Stroke& part = out.strokes.back();
            part.closed = false;
            part.flatStart = k == 0 && stroke.flatStart;
            part.flatEnd = k == changes.size() && stroke.flatEnd;
            part.ends[0] = k == 0 ? stroke.ends[0] : kEndHidden;
            part.ends[1] = k == changes.size() && !isRound ? stroke.ends[1] : kEndHidden;
            addPoints(from, to, 0.0f);
            if (k == changes.size() && isRound)
                addPoints(first, changes[0], around);
            finish(hidden);
        }
    }
    *strokes = std::move(out);
}

}  // namespace usdcc_npr
