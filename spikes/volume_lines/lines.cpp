#include "lines.h"

#include "core/paint.h"
#include "core/rasterizer.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>

using namespace pxr;
using namespace usdcc_npr;

namespace {

constexpr float kHides = 0.5f;  // smoke has its border where it hides so much, as in the renderer
constexpr float kPoints = 2.5f;  // pixels from one point of a line to the next
constexpr double kLeastArea = 120.0;
const GfVec3f kDark(0.012f, 0.014f, 0.022f), kPale(0.93f, 0.92f, 0.88f);

float smoothly(float from, float to, float x)
{
    const float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

GfVec2f slopeAt(const Field& field, const GfVec2f& p)
{
    const float h = 2.0f;
    return GfVec2f(field.sample(p + GfVec2f(h, 0.0f)) - field.sample(p - GfVec2f(h, 0.0f)),
                   field.sample(p + GfVec2f(0.0f, h)) - field.sample(p - GfVec2f(0.0f, h))) / (2.0f * h);
}

// Numbers that count as much as there is smoke. Without any it is the nearest that spreads there.
Field blurWithin(const Field& field, const Field& weight, double sigma, float outside)
{
    Field sum = field, all = weight;
    for (size_t i = 0; i < sum.values.size(); ++i)
        sum.values[i] *= all.values[i];
    sum = blur(sum, sigma);
    all = blur(all, sigma);
    for (size_t i = 0; i < sum.values.size(); ++i)
        sum.values[i] = all.values[i] > 1e-4f ? sum.values[i] / all.values[i] : outside;
    return sum;
}

}  // namespace

Range rangeOf(const ToneMap& map)
{
    std::vector<float> lit;
    for (size_t i = 0; i < map.lit.values.size(); ++i)
        if (map.alpha.values[i] > kHides)
            lit.push_back(map.lit.values[i]);
    if (lit.size() < 100)
        return {};
    std::sort(lit.begin(), lit.end());
    return {lit[lit.size() * 3 / 100], lit[lit.size() * 97 / 100]};
}

SmokeView viewOf(const ToneMap& map, const Frame& frame, const GfVec3d& middle, const Range& range, const Blurs& blurs)
{
    SmokeView view;
    view.alpha = blur(map.alpha, blurs.border);
    view.lit = blurWithin(map.lit, map.whole, blurs.tone, range.low);
    for (float& value : view.lit.values)
        value = std::clamp((value - range.low) / std::max(range.high - range.low, 1e-4f), 0.0f, 1.0f);
    // From the depth of an image to a distance, and to pixels where the middle of the smoke is.
    const GfMatrix4d toView = frame.projection.GetInverse();
    const double far = -frame.view.Transform(middle)[2];
    const double pixels = 1.0 / (pixelSize(frame) * (frame.projection[2][3] == 0.0 ? 1.0 : far));
    Field height(map.depth.width, map.depth.height);
    for (size_t i = 0; i < height.values.size(); ++i)
        if (map.alpha.values[i] > 0.0f)
            height.values[i] = float((far + toView.Transform(GfVec3d(0.0, 0.0, 2.0 * map.depth.values[i] - 1.0))[2]) * pixels);
    view.height = blurWithin(height, map.alpha, blurs.height, 0.0f);
    return view;
}

Pen::Pen(double height) : _styles(StyleSettings(), [](const SdfPath&) { return nullptr; }, height) {}

int Pen::ink(const GfVec3f& color)
{
    LineStyle look;
    look.color = color;
    return _styles.addArea(look, _order++);
}

void Pen::add(const std::vector<GfVec2f>& points, const std::vector<float>& widths, int ink, int line)
{
    if (points.size() < 2)
        return;
    std::vector<GfVec2f>& all = _lines[line];
    all.insert(all.end(), points.begin(), points.end());
    Stroke stroke{_strokes.points.size(), 0, ink, _strokes.strokes.size(), false, false, false};
    float distance = 0.0f;
    for (size_t i = 0; i < points.size(); ++i)
    {
        if (i > 0)
            distance += (points[i] - points[i - 1]).GetLength();
        StrokePoint point;
        point.p = points[i];
        point.depth = 0.5f;
        point.width = widths[i];
        point.distance = distance;
        point.primId = 1;
        point.instanceId = 0;
        point.elementId = int(stroke.line);
        _strokes.points.push_back(point);
    }
    stroke.end = _strokes.points.size();
    _strokes.strokes.push_back(stroke);
}

void Pen::draw(const Frame& frame, Image* image) const
{
    Image lines;
    lines.reset(frame.width, frame.height);
    rasterize(_strokes, _styles, GfRect2i(GfVec2i(0), frame.width, frame.height), &lines);
    for (size_t i = 0; i < lines.depth.size(); ++i)
        for (int c = 0; c < 4; ++c)
            image->color[4 * i + size_t(c)] = lines.color[4 * i + size_t(c)] + (1.0f - lines.color[4 * i + 3]) * image->color[4 * i + size_t(c)];
}

void drawContours(const SmokeView& view, const Contours& look, Pen* pen)
{
    const bool isHeight = look.of == Contours::Of::kHeight;
    const Field& field = isHeight ? view.height : view.lit;
    float low = 1e30f, high = -1e30f;
    for (size_t i = 0; i < field.values.size(); ++i)
        if (view.alpha.values[i] > kHides)
        {
            low = std::min(low, field.values[i]);
            high = std::max(high, field.values[i]);
        }
    if (low > high)
        return;
    // Levels are the same numbers in every frame, so a line stays where its smoke stays.
    std::vector<float> levels = {-1e29f};
    for (float level = std::ceil(low / look.interval) * look.interval; level < high; level += look.interval)
        levels.push_back(level);
    std::vector<std::vector<Border>> borders(levels.size());
    WorkParallelForN(levels.size(), [&](size_t begin, size_t end) {
        for (size_t k = begin; k < end; ++k)
        {
            Field shape(field.width, field.height);
            // As steep as the field is near a level, or the border of the smoke would draw the line to itself.
            for (size_t i = 0; i < shape.values.size(); ++i)
                shape.values[i] = std::min((k == 0 ? 1.0f : 40.0f * look.interval) * (view.alpha.values[i] - kHides), field.values[i] - levels[k]);
            borders[k] = findBorders(shape, 0.0f, kLeastArea, kPoints);
        }
    });
    const int dark = pen->ink(kDark), pale = pen->ink(kPale);
    const GfVec2f light = GfVec2f(kLight[0], kLight[1]).GetNormalized();
    for (size_t k = 0; k < levels.size(); ++k)
        for (const Border& border : borders[k])
        {
            const size_t count = border.size();
            // For each point a width, below 0 for a pale line, and 0 where there is none.
            std::vector<float> widths(count);
            for (size_t i = 0; i < count; ++i)
            {
                const GfVec2f& p = border[i];
                if (k > 0 && view.alpha.sample(p) < kHides + 0.04f)
                    continue;  // along the border of the smoke, which has a line already
                const GfVec2f along = border[(i + 4) % count] - border[(i + count - 4) % count];
                const float facing = GfDot(GfVec2f(along[1], -along[0]).GetNormalized(), light);
                float width = look.width;
                if (look.hasLight)
                    width *= std::abs(facing);
                else if (!look.isEven)
                    width *= 0.12f + 0.88f * smoothly(-0.7f, 0.9f, -facing);
                if (k > 0)
                {
                    // Where it is steep there is no room for wide ones.
                    const float room = look.interval / std::max(slopeAt(field, p).GetLength(), 1e-4f);
                    width = std::min(width, 0.55f * room);
                }
                widths[i] = look.hasLight && facing > 0.0f ? -width : width;
            }
            // Pieces of one color, from where there is none, if that is anywhere.
            const auto kind = [&](size_t i) { return std::abs(widths[i % count]) < 0.25f ? 0 : widths[i % count] < 0.0f ? -1 : 1; };
            size_t first = 0;
            while (first < count && kind(first) == kind(first + count - 1))
                ++first;
            first %= count;
            std::vector<GfVec2f> points;
            std::vector<float> piece;
            int now = 0;
            const auto finish = [&]() {
                if (now != 0 && points.size() >= 4)
                    pen->add(points, piece, now < 0 ? pale : dark, k == 0 ? -1000000 : int(std::lround(levels[k] / look.interval)));
                points.clear();
                piece.clear();
            };
            for (size_t i = first; i <= first + count; ++i)
            {
                if (kind(i) != now)
                {
                    finish();
                    now = kind(i);
                }
                points.push_back(border[i % count]);
                piece.push_back(std::abs(widths[i % count]));
            }
            finish();
        }
}

void drawEngraving(const SmokeView& view, const Engraving& look, Pen* pen)
{
    const int width = view.lit.width, height = view.lit.height;
    const int ink = pen->ink(look.isWhite ? kPale : kDark);
    // Only the billows bend the lines, not how the whole smoke leans: that would push them out of the picture.
    Field inside = view.alpha;
    for (float& value : inside.values)
        value = smoothly(0.3f, 0.7f, value);
    const Field broad = blurWithin(view.height, inside, 70.0, 0.0f);
    Field shift(width, height);
    for (size_t i = 0; i < shift.values.size(); ++i)
        shift.values[i] = look.bend * inside.values[i] * (view.height.values[i] - broad.values[i]);

    // How wide a line is at a place, as a part of the spacing.
    const auto partAt = [&](const GfVec2f& p, bool isCross) {
        const float lit = view.lit.sample(p), hides = view.alpha.sample(p);
        const float much = look.isWhite ? lit : 1.0f - lit;
        float part = look.most * (isCross ? smoothly(0.62f, 1.0f, much) * 0.8f : std::pow(much, 1.25f));
        if (part < look.least)
            part = 0.0f;
        const float is = smoothly(kHides - 0.03f, kHides + 0.1f, hides);
        return part * is + (isCross ? 0.0f : look.ground) * (1.0f - is);
    };
    const auto addLine = [&](const std::vector<GfVec2f>& line, bool isCross, int key) {
        std::vector<GfVec2f> points;
        std::vector<float> widths;
        const auto finish = [&]() {
            if (points.size() >= 4)
                pen->add(points, widths, ink, key);
            points.clear();
            widths.clear();
        };
        for (const GfVec2f& p : line)
        {
            const float w = look.spacing * partAt(p, isCross);
            if (w < 0.3f || p[0] < -look.spacing || p[1] < -look.spacing || p[0] > float(width) + look.spacing || p[1] > float(height) + look.spacing)
            {
                finish();
                continue;
            }
            points.push_back(p);
            widths.push_back(w);
        }
        finish();
    };

    if (look.lines == Engraving::Lines::kSpiral)
    {
        // Around the middle of the picture, so it stays where it is.
        const GfVec2f middle(0.5f * float(width), 0.5f * float(height));
        const float reach = 0.5f * std::hypot(float(width), float(height));
        std::vector<GfVec2f> line;
        for (double turn = 0.0;;)
        {
            const double r = double(look.spacing) * (0.25 + turn / (2.0 * M_PI));
            if (r > double(reach))
                break;
            const GfVec2f p = middle + GfVec2f(float(r * std::cos(turn)), float(r * std::sin(turn)));
            line.push_back(p + GfVec2f(0.0f, shift.sample(p)));
            turn += double(kPoints) / std::max(r, 2.5);
        }
        addLine(line, false, 0);
        return;
    }
    const auto addFamily = [&](float degrees, float spacing, bool isCross) {
        const float angle = degrees * float(M_PI) / 180.0f;
        const GfVec2f along(std::cos(angle), std::sin(angle)), across(-along[1], along[0]);
        // Counted from the corner of the picture. A part of it would count from the same place.
        float low = 1e30f, high = -1e30f, left = 1e30f, right = -1e30f;
        for (const GfVec2f corner : {GfVec2f(0.0f), GfVec2f(float(width), 0.0f), GfVec2f(0.0f, float(height)), GfVec2f(float(width), float(height))})
        {
            low = std::min(low, GfDot(corner, across)), high = std::max(high, GfDot(corner, across));
            left = std::min(left, GfDot(corner, along)), right = std::max(right, GfDot(corner, along));
        }
        const int count = int((right - left) / kPoints) + 2;
        std::vector<float> before(size_t(count), -1e30f);
        for (int k = int(std::floor(low / spacing)) - 12; float(k) * spacing < high + 12.0f * spacing; ++k)
        {
            std::vector<GfVec2f> line(static_cast<size_t>(count));
            for (int i = 0; i < count; ++i)
            {
                const GfVec2f p = along * (left + float(i) * kPoints) + across * (float(k) * spacing);
                // Lines never run through each other.
                float& last = before[size_t(i)];
                last = std::max(float(k) * spacing + shift.sample(p), last + 0.3f * spacing);
                line[size_t(i)] = along * (left + float(i) * kPoints) + across * last;
            }
            addLine(line, isCross, 2 * k + (isCross ? 1 : 0));
        }
    };
    addFamily(look.angle, look.spacing, false);
    if (look.crosses)
        addFamily(look.angle - 58.0f, look.spacing, true);
}
