#include "core/cutPaper.h"

#include "core/noise.h"
#include "core/pencil.h"
#include "core/rasterizer.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <memory>
#include <numeric>
#include <set>
#include <tuple>

using namespace pxr;

namespace usdcc_npr {

namespace {

// As parts of the spacing: how far borders are smoothed, those of sheets of light, and the light itself, how far a piece goes
// on below another one at most and at least, and the side of the smallest sheet of light.
constexpr float kCutSoft = 0.25f, kLightCut = 0.45f, kLightSoft = 0.9f, kBelow = 1.5f, kLeastBelow = 0.6f, kLeastLight = 1.6f;
// The least of the first three, and of what thin parts get, in pixels of the view. One that is coarser than the picture needs
// more, or its pixels are seen as steps.
struct Least
{
    float cut, lightCut, light, thin;
};
constexpr Least kLeast = {0.5f, 0.5f, 0.5f, 0.7f}, kLeastCoarse = {1.2f, 1.8f, 4.0f, 0.9f};
// Light that differs by more than this from place to place is the edge of a shadow and no noise, and stays as it is.
constexpr float kLightNoise = 0.05f;
// How much a border is off by hand, as a part of the spacing, and how long its waves are.
constexpr float kHand = 0.1f, kHandLength = 5.0f;
// To the light, which is that of smoke.
const GfVec2f kToLight = GfVec2f(-0.66f, 0.75f);
// How dark a shadow is, how soft as a part of its length, and how much softer where edges bend up.
constexpr float kShadowDark = 0.5f, kShadowSoft = 0.3f, kCurlSoft = 0.9f;
// A piece whose middle is this far from its border has all of its shadow, as a part of the spacing, and a smaller one less.
constexpr float kWholeLift = 0.9f, kLeastLift = 0.15f;
// How far in an edge bends, in pixels of a setting, and how much brighter or darker it gets by that.
constexpr float kCurlWidth = 9.0f, kCurlLight = 0.55f;
// The white core of the paper, where it is cut: how wide it is, in pixels of a setting, and how much of it there is.
constexpr float kCoreWidth = 1.1f, kCore = 0.5f;
// Blotches in the paper: how much brighter and how large, in pixels of a setting.
constexpr float kBlotches = 0.05f, kBlotchSize = 2.6f;
// Pieces are cut together while they have no more pixels than this.
constexpr double kPixelsAtOnce = 24e6;
// Between two points of a border.
constexpr float kBorderSpacing = 2.5f;

float smoothly(float from, float to, float x)
{
    const float t = std::clamp((x - from) / std::max(to - from, 1e-6f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// How far each pixel is inside of where a mask is 1, and below 0 how far outside. The border is smoothed by so many pixels,
// but for parts of the mask that are too thin for that: those by `thin` pixels, if that isn't 0.
Field distanceOf(const Field& mask, float soft, float thin)
{
    constexpr float kToPixels = 2.5066f;  // how far a blurred step rises for each of its deviations
    Field close = blur(mask, double(soft));
    for (float& value : close.values)
        value = (value - 0.5f) * soft * kToPixels;
    // What is left of it after a round brush has gone over all that it fits in.
    const float brush = 1.3f * soft;
    if (thin > 0.0f)
    {
        Field solid = depthInside(mask, 0.5f, true);
        for (float& value : solid.values)
            value = value >= brush ? -1.0f : 1.0f;
        const Field away = depthInside(solid, 0.0f, true);
        Field notThin(mask.width, mask.height, 1.0f);
        bool isAny = false;
        for (size_t i = 0; i < notThin.values.size(); ++i)
            if (mask.values[i] > 0.5f && away.values[i] > 1.7f * brush)
            {
                notThin.values[i] = -1.0f;
                isAny = true;
            }
        if (isAny)
        {
            const Field toThin = depthInside(notThin, 0.0f, true);
            const float sharp = std::min(thin, soft);
            const Field own = blur(mask, double(sharp));
            for (size_t i = 0; i < close.values.size(); ++i)
                if (toThin.values[i] < 1.6f * brush)
                    close.values[i] = std::max(close.values[i], (own.values[i] - 0.5f) * sharp * kToPixels);
        }
    }
    Field other = close;
    for (float& value : other.values)
        value = value >= 0.0f ? -1.0f : 1.0f;
    const Field in = depthInside(close, 0.0f, true), out = depthInside(other, 0.0f, true);
    for (size_t i = 0; i < close.values.size(); ++i)
    {
        const float one = close.values[i], whole = one >= 0.0f ? in.values[i] : -out.values[i];
        close.values[i] = one + (whole - one) * smoothly(0.4f * soft, 1.0f * soft, std::abs(whole));
    }
    return close;
}

// The light of a piece without its noise, and as it goes on beyond the piece. Around each place it is taken for a multiple of
// what it is there and a number (a guided filter, He et al. 2010), so the edge of a shadow stays where it is, without a rim.
Field evenLight(const Field& light, const Field& own, double wide)
{
    const Field share = blur(own, wide), sum = blur(light, wide);
    Field square = light;
    for (float& value : square.values)
        value *= value;
    square = blur(square, wide);
    Field much = light, rest = light;
    for (size_t i = 0; i < light.values.size(); ++i)
    {
        much.values[i] = rest.values[i] = 0.0f;
        if (!(own.values[i] > 0.0f))
            continue;
        const float mean = sum.values[i] / share.values[i];
        const float differs = std::max(square.values[i] / share.values[i] - mean * mean, 0.0f);
        much.values[i] = differs / (differs + kLightNoise * kLightNoise);
        rest.values[i] = mean * (1.0f - much.values[i]);
    }
    much = blur(much, wide);
    rest = blur(rest, wide);
    Field out = light;
    for (size_t i = 0; i < light.values.size(); ++i)
    {
        const float part = share.values[i];
        out.values[i] = part <= 1e-5f            ? -1.0f
                        : own.values[i] > 0.0f ? (much.values[i] * light.values[i] + rest.values[i]) / part
                                                 : sum.values[i] / part;
    }
    return out;
}

// A piece that is cut. Its fields say how far pixels of the view are inside.
struct Cut
{
    GfVec2i low{0};
    Field whole;
    std::vector<Field> lights;  // from the largest to the smallest
    float lift = 1.0f;  // how much of its shadow it has: what is small lies flat
};

// The pixels that a piece has.
struct Box
{
    GfVec2i low{std::numeric_limits<int>::max()}, high{-1};
    size_t pixels = 0;
    bool isEmpty() const { return high[0] < 0; }
};

// Fills each hole in a mask that has nothing in it but what lies over the piece: nobody would cut that out.
void fillCovered(const Field& over, Field* mask)
{
    std::vector<char> isSeen(mask->values.size(), 0);
    std::vector<int> hole;
    for (size_t start = 0; start < isSeen.size(); ++start)
    {
        if (isSeen[start] || mask->values[start] > 0.0f)
            continue;
        hole.assign(1, int(start));
        isSeen[start] = 1;
        bool isCovered = true;
        for (size_t i = 0; i < hole.size(); ++i)
        {
            const int x = hole[i] % mask->width, y = hole[i] / mask->width;
            const bool isInside = x > 0 && y > 0 && x + 1 < mask->width && y + 1 < mask->height;
            isCovered = isCovered && isInside && over.values[size_t(hole[i])] > 0.0f;
            for (const int other : {x > 0 ? hole[i] - 1 : -1, x + 1 < mask->width ? hole[i] + 1 : -1,
                                    y > 0 ? hole[i] - mask->width : -1, y + 1 < mask->height ? hole[i] + mask->width : -1})
                if (other >= 0 && !isSeen[size_t(other)] && !(mask->values[size_t(other)] > 0.0f))
                {
                    isSeen[size_t(other)] = 1;
                    hole.push_back(other);
                }
        }
        for (const int pixel : hole)
            if (isCovered)
                mask->values[size_t(pixel)] = 1.0f;
    }
}

Cut cut(const PaperView& view, const PaperPiece& look, int piece, const Box& box, bool fillsHoles)
{
    const float finer = float(view.finer[1]), spacing = look.spacing * finer;
    const Least& least = finer < 1.0f ? kLeastCoarse : kLeast;
    // What is small needs no more of it than its own size.
    const float below = std::clamp(std::sqrt(float(box.pixels)), kLeastBelow * spacing, kBelow * spacing);
    const int room = int(std::ceil(below + (kShadowSoft + kCurlSoft * look.curl) * look.shadow * finer)) + 3;
    Cut out;
    out.low = box.low - GfVec2i(room);
    const GfVec2i size = box.high - box.low + GfVec2i(2 * room + 1);
    Field own(size[0], size[1]), notOwn = own, over = own, light = own;
    for (int y = 0; y < size[1]; ++y)
        for (int x = 0; x < size[0]; ++x)
        {
            // Beyond the view all goes on as at its border.
            const int atX = std::clamp(x + out.low[0], 0, view.width - 1), atY = std::clamp(y + out.low[1], 0, view.height - 1);
            const size_t pixel = size_t(atY) * size_t(view.width) + size_t(atX);
            const bool isOwn = view.pieces[pixel] == piece;
            own.set(x, y) = isOwn ? 1.0f : 0.0f;
            notOwn.set(x, y) = isOwn ? -1.0f : 1.0f;
            over.set(x, y) = view.pieces[pixel] > piece ? 1.0f : 0.0f;
            light.set(x, y) = isOwn ? view.light[pixel] : 0.0f;
        }
    const Field away = depthInside(notOwn, 0.0f, true);
    Field mask = own;
    for (size_t i = 0; i < mask.values.size(); ++i)
        if (over.values[i] > 0.0f && away.values[i] <= below)
            mask.values[i] = 1.0f;
    if (fillsHoles)
        fillCovered(over, &mask);
    const float soft = std::max(kCutSoft * spacing, least.cut);
    out.whole = distanceOf(mask, soft, least.thin);
    float deepest = 0.0f;
    for (size_t i = 0; i < own.values.size(); ++i)
        if (own.values[i] > 0.0f)
            deepest = std::max(deepest, out.whole.values[i]);
    out.lift = std::clamp(deepest / (kWholeLift * spacing), kLeastLift, 1.0f);
    if (look.colors.size() < 2)
        return out;
    const double wide = double(std::max(kLightSoft * spacing, least.light));
    const Field here = light;
    light = evenLight(here, own, wide);
    // In the middle of a hole that is none any more.
    for (double wider = 4.0 * wide; fillsHoles && wider < double(size[0] + size[1]); wider *= 4.0)
    {
        const auto isOpen = [&](size_t i) { return light.values[i] < 0.0f && mask.values[i] > 0.0f; };
        bool isAny = false;
        for (size_t i = 0; i < light.values.size() && !isAny; ++i)
            isAny = isOpen(i);
        if (!isAny)
            break;
        const Field sum = blur(here, wider), share = blur(own, wider);
        for (size_t i = 0; i < light.values.size(); ++i)
            if (isOpen(i) && share.values[i] > 1e-5f)
                light.values[i] = sum.values[i] / share.values[i];
    }
    const double leastArea = double(kLeastLight * spacing) * double(kLeastLight * spacing);
    for (size_t tone = 1; tone < look.colors.size(); ++tone)
    {
        const float from = float(tone) / float(look.colors.size());
        Field lit = light;
        for (float& value : lit.values)
            value -= from;
        lit = withoutSpecks(std::move(lit), leastArea);
        for (float& value : lit.values)
            value = value >= 0.0f ? 1.0f : 0.0f;
        lit = distanceOf(lit, std::max(kLightCut * spacing, least.lightCut), 0.0f);
        if (!out.lights.empty())
            for (size_t i = 0; i < lit.values.size(); ++i)
                lit.values[i] = std::min(lit.values[i], out.lights.back().values[i]);
        bool isAny = false;
        for (size_t i = 0; i < lit.values.size() && !isAny; ++i)
            isAny = lit.values[i] > 0.0f && mask.values[i] > 0.0f;
        if (!isAny)
            break;
        out.lights.push_back(std::move(lit));
    }
    return out;
}

// What a sheet of a piece looks like in the picture that is drawn, whose pixels all numbers are in.
class Shape
{
public:
    Shape(const PaperView& view, const PaperPiece& piece, const Cut& cut, const Field& field, uint32_t key)
        : _view(view), _piece(piece), _cut(cut), _field(field), _key(key)
    {
    }
    // How far a place is inside. By hand no border is quite where it should be.
    float at(const GfVec2f& p) const
    {
        const GfVec2f on(float(double(p[0]) * _view.finer[0] + _view.start[0]) - float(_cut.low[0]),
                         float(double(p[1]) * _view.finer[1] + _view.start[1]) - float(_cut.low[1]));
        const GfVec2f own = (p - _piece.anchor) / std::max(kHandLength * _piece.spacing, 1.0f);
        const float hand = kHand * _piece.spacing * float(2.0 * flatNoise(double(own[0]), double(own[1]), _key) - 1.0);
        return _field.sample(on) / float(_view.finer[1]) + hand;
    }
    GfVec2f slope(const GfVec2f& p) const
    {
        const float step = std::max(0.75f, 1.0f / float(_view.finer[1]));
        return GfVec2f(at(p + GfVec2f(step, 0)) - at(p - GfVec2f(step, 0)),
                       at(p + GfVec2f(0, step)) - at(p - GfVec2f(0, step))) /
               (2.0f * step);
    }

private:
    const PaperView& _view;
    const PaperPiece& _piece;
    const Cut& _cut;
    const Field& _field;
    uint32_t _key;
};

// For how the scissors are off. All sheets of light have the same: where two end together, there is one edge.
uint32_t handOf(const PaperPiece& piece, size_t sheet) { return scramble(piece.key + (sheet > 0 ? 7u : 3u)); }

// Where a sheet has its grain. Each one is cut from another place of the paper, and keeps that as its object moves.
struct Grain
{
    const Sheet* sheet;
    float depth;
    GfVec2i off;
    GfVec2f anchor;
    uint32_t key;
    float scale;

    float at(int x, int y) const
    {
        const float bright = sheetLight(*sheet, depth, x + off[0], y + off[1]);
        const GfVec2d p = GfVec2d(double(x), double(y)) - GfVec2d(anchor);
        const double fine = double(kBlotchSize * scale), wide = double(9.0f * kBlotchSize * scale);
        const double one = flatNoise(p[0] / fine, p[1] / fine, key), other = flatNoise(p[0] / wide, p[1] / wide, key + 1u);
        return bright * (1.0f + kBlotches * float(one + other - 1.0));
    }
};

// The color of a sheet at a place that is so far inside, with what its edge does to it.
GfVec3f colorAt(const PaperPiece& piece, const GfVec3f& color, const Shape& shape, const GfVec2f& p, float inside, float grain)
{
    const float core = std::max(kCoreWidth * piece.scale, 0.7f), bend = kCurlWidth * piece.scale;
    GfVec3f out = color * grain;
    if (inside < std::max(core + 1.0f, piece.curl > 0.0f ? bend : 0.0f))
    {
        const GfVec2f slope = shape.slope(p);
        const float length = slope.GetLength();
        const float toLight = length > 1e-4f ? -(slope * kToLight) / length : 0.0f;
        if (piece.curl > 0.0f)
        {
            const float much = std::max(1.0f - std::max(inside, 0.0f) / bend, 0.0f);
            out *= 1.0f - kCurlLight * piece.curl * toLight * much * much;
        }
        const float white = kCore * std::max(toLight, 0.0f) * (1.0f - smoothly(core - 0.5f, core + 0.5f, inside));
        out += (GfVec3f(0.95f) - out) * white;
    }
    return GfVec3f(std::clamp(out[0], 0.0f, 1.0f), std::clamp(out[1], 0.0f, 1.0f), std::clamp(out[2], 0.0f, 1.0f));
}

void lay(const PaperView& view, const PaperPiece& piece, const Cut& cut, const Sheet& sheet, float depth,
         const GfRect2i& window, CutPaper* out)
{
    const float falls = piece.shadow * cut.lift;
    const float shadowSoft = std::max((kShadowSoft + kCurlSoft * piece.curl) * falls, 0.7f);
    const GfVec2f way = -kToLight * falls;
    const int room = int(std::ceil(falls + shadowSoft)) + 2;
    const auto inPicture = [&](int at, int k) { return (double(at) - view.start[k]) / view.finer[k]; };
    const int left = std::max(int(std::floor(inPicture(cut.low[0], 0))) - room, window.GetMinX());
    const int right = std::min(int(std::ceil(inPicture(cut.low[0] + cut.whole.width, 0))) + room, window.GetMaxX());
    const int low = std::max(int(std::floor(inPicture(cut.low[1], 1))) - room, window.GetMinY());
    const int high = std::min(int(std::ceil(inPicture(cut.low[1] + cut.whole.height, 1))) + room, window.GetMaxY());
    if (left > right || low > high)
        return;
    std::vector<Shape> shapes;
    std::vector<Grain> grains;
    const auto add = [&](const Field& field) {
        const uint32_t key = scramble(piece.key + uint32_t(shapes.size()) * 0x9e3779b9u);
        shapes.emplace_back(view, piece, cut, field, handOf(piece, shapes.size()));
        grains.push_back({&sheet, depth,
                          GfVec2i(int(key % 1021u) - int(std::lround(piece.anchor[0])),
                                  int(key / 1021u % 1021u) - int(std::lround(piece.anchor[1]))),
                          piece.anchor, key, piece.scale});
    };
    add(cut.whole);
    for (const Field& field : cut.lights)
        add(field);
    WorkParallelForN(size_t(high - low + 1), [&](size_t begin, size_t end) {
        for (int y = low + int(begin); y < low + int(end); ++y)
            for (int x = left; x <= right; ++x)
            {
                const GfVec2f p(float(x) + 0.5f, float(y) + 0.5f);
                float* const to = &out->color[4 * (size_t(y) * size_t(out->width) + size_t(x))];
                const float inside = shapes[0].at(p), cover = std::clamp(inside + 0.5f, 0.0f, 1.0f);
                if (cover < 1.0f && piece.shadow > 0.0f)
                {
                    const float dark = kShadowDark * smoothly(-shadowSoft, shadowSoft, shapes[0].at(p - way));
                    for (int k = 0; k < 3; ++k)
                        to[k] *= 1.0f - dark;
                    to[3] += (1.0f - to[3]) * dark;
                }
                if (cover <= 0.0f)
                    continue;
                GfVec3f color = colorAt(piece, piece.colors[0], shapes[0], p, inside, grains[0].at(x, y));
                for (size_t i = 1; i < shapes.size(); ++i)
                {
                    const float in = shapes[i].at(p), covers = std::clamp(in + 0.5f, 0.0f, 1.0f);
                    if (covers < 1.0f && piece.shadow > 0.0f)
                        color *= 1.0f - kShadowDark * smoothly(-shadowSoft, shadowSoft, shapes[i].at(p - way));
                    if (covers > 0.0f)
                        color += (colorAt(piece, piece.colors[i], shapes[i], p, in, grains[i].at(x, y)) - color) * covers;
                }
                for (int k = 0; k < 3; ++k)
                    to[k] += (color[k] - to[k]) * cover;
                to[3] += (1.0f - to[3]) * cover;
            }
    });
}

// The sheets of a piece as shapes, on a field with the pixels of the view.
void addShapes(const PaperView& view, const PaperPiece& piece, const Cut& cut, size_t number, const GfRect2i& window,
               std::vector<PaperSheet>* out)
{
    const int room = int(std::ceil(double(piece.shadow) * view.finer[1])) + 2;
    const GfVec2i low = cut.low - GfVec2i(room);
    const int width = cut.whole.width + 2 * room, height = cut.whole.height + 2 * room;
    const double spacing = double(piece.spacing) * view.finer[1], least = 0.1 * spacing * spacing;
    const auto toPicture = [&](int x, int y) {
        return GfVec2f(float((double(low[0] + x) + 0.5 - view.start[0]) / view.finer[0]),
                       float((double(low[1] + y) + 0.5 - view.start[1]) / view.finer[1]));
    };
    const auto bordersOf = [&](const Field& field) {
        std::vector<Border> borders = findBorders(field, 0.0f, least, kBorderSpacing);
        for (Border& border : borders)
            for (GfVec2f& p : border)
                p = GfVec2f(float((double(p[0]) + double(low[0]) - view.start[0]) / view.finer[0]),
                            float((double(p[1]) + double(low[1]) - view.start[1]) / view.finer[1]));
        return borders;
    };
    const auto shapeOf = [&](size_t i) {
        return Shape(view, piece, cut, i == 0 ? cut.whole : cut.lights[i - 1],
                     handOf(piece, i));
    };
    const Shape whole = shapeOf(0);
    const GfVec2f way = -kToLight * piece.shadow * cut.lift;
    for (size_t i = 0; i <= cut.lights.size(); ++i)
    {
        const Shape shape = shapeOf(i);
        Field field(width, height), shadow = field;
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const GfVec2f p = toPicture(x, y);
                const float in = std::min({p[0] - float(window.GetMinX()), float(window.GetMaxX() + 1) - p[0],
                                           p[1] - float(window.GetMinY()), float(window.GetMaxY() + 1) - p[1]});
                const float all = std::min(whole.at(p), in);
                field.set(x, y) = i == 0 ? all : std::min(all, shape.at(p));
                shadow.set(x, y) = i == 0 ? std::min(whole.at(p - way), in) : std::min(all, shape.at(p - way));
            }
        PaperSheet sheet;
        sheet.color = piece.colors[i];
        sheet.piece = number;
        sheet.tone = i;
        sheet.borders = bordersOf(field);
        if (sheet.borders.empty())
            break;
        if (piece.shadow > 0.0f)
            sheet.shadow = bordersOf(shadow);
        out->push_back(std::move(sheet));
    }
}

}  // namespace

std::vector<int> pileUp(const std::vector<float>& away, const std::map<std::pair<int, int>, float>& over)
{
    struct Side
    {
        int other;
        float much;
    };
    const size_t count = away.size();
    std::vector<std::vector<Side>> above(count);
    std::vector<int> waiting(count, 0);      // for how many that are to lie below it
    std::vector<float> wanted(count, 0.0f);  // how much these are
    for (const auto& [pair, much] : over)
        if (much != 0.0f)
        {
            const int low = much > 0.0f ? pair.first : pair.second, high = much > 0.0f ? pair.second : pair.first;
            above[size_t(low)].push_back({high, std::abs(much)});
            ++waiting[size_t(high)];
            wanted[size_t(high)] += std::abs(much);
        }
    // The farthest first, and then the one with the lowest number.
    std::set<std::pair<float, int>> ready, others;
    for (size_t i = 0; i < count; ++i)
        (waiting[i] == 0 ? ready : others).insert({-away[i], int(i)});
    std::vector<int> order;
    order.reserve(count);
    std::vector<char> isDone(count, 0);
    while (order.size() < count)
    {
        int next = -1;
        if (!ready.empty())
        {
            next = ready.begin()->second;
            ready.erase(ready.begin());
        }
        else
        {
            for (const auto& [toward, i] : others)
                if (next < 0 || wanted[size_t(i)] < wanted[size_t(next)])
                    next = i;
            others.erase({-away[size_t(next)], next});
        }
        isDone[size_t(next)] = 1;
        order.push_back(next);
        for (const Side& side : above[size_t(next)])
        {
            if (isDone[size_t(side.other)])
                continue;
            wanted[size_t(side.other)] -= side.much;
            if (--waiting[size_t(side.other)] > 0)
                continue;
            others.erase({-away[size_t(side.other)], side.other});
            ready.insert({-away[size_t(side.other)], side.other});
        }
    }
    return order;
}

void joinSpecks(const std::vector<PaperPiece>& pieces, double least, PaperView* view)
{
    const int width = view->width, height = view->height;
    std::vector<int> parts(view->pieces.size());
    std::vector<size_t> sizes;
    // A speck may only touch other specks, which are gone the next time.
    for (int pass = 0; pass < 4; ++pass)
    {
        std::vector<int> roots(parts.size());
        std::iota(roots.begin(), roots.end(), 0);
        const auto rootOf = [&](int i) {
            while (roots[size_t(i)] != i)
                i = roots[size_t(i)] = roots[size_t(roots[size_t(i)])];
            return i;
        };
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const int i = y * width + x;
                for (const int other : {x > 0 ? i - 1 : -1, y > 0 ? i - width : -1})
                    if (other >= 0 && view->pieces[size_t(i)] == view->pieces[size_t(other)])
                    {
                        const int a = rootOf(i), b = rootOf(other);
                        roots[size_t(std::max(a, b))] = std::min(a, b);
                    }
            }
        sizes.assign(parts.size(), 0);
        for (size_t i = 0; i < parts.size(); ++i)
            ++sizes[size_t(parts[i] = rootOf(int(i)))];
        const auto isSpeck = [&](size_t i) { return view->pieces[i] >= 0 && double(sizes[size_t(parts[i])]) < least; };
        // How often each speck is beside a piece of its object.
        std::map<std::tuple<int, int>, int> beside;
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const size_t i = size_t(y) * size_t(width) + size_t(x);
                for (const size_t other : {x + 1 < width ? i + 1 : i, y + 1 < height ? i + size_t(width) : i})
                {
                    const int a = view->pieces[i], b = view->pieces[other];
                    if (a == b || a < 0 || b < 0 || pieces[size_t(a)].object != pieces[size_t(b)].object)
                        continue;
                    if (isSpeck(i) && !isSpeck(other))
                        ++beside[{parts[i], b}];
                    if (isSpeck(other) && !isSpeck(i))
                        ++beside[{parts[other], a}];
                }
            }
        if (beside.empty())
            return;
        std::map<int, std::pair<int, int>> best;  // how often, and which piece
        for (const auto& [which, times] : beside)
        {
            std::pair<int, int>& known = best.emplace(std::get<0>(which), std::make_pair(0, -1)).first->second;
            if (times > known.first)
                known = {times, std::get<1>(which)};
        }
        for (size_t i = 0; i < parts.size(); ++i)
            if (isSpeck(i))
                if (const auto found = best.find(parts[i]); found != best.end())
                    view->pieces[i] = found->second.second;
    }
}

bool cutPaper(const PaperView& view, const std::vector<PaperPiece>& pieces, const Paper& paper, int width, int height,
              const GfRect2i& window, bool wantsShapes, const std::function<bool()>& cancelled, CutPaper* out)
{
    *out = {};
    const GfRect2i all = window.GetIntersection(GfRect2i(GfVec2i(0), width, height));
    if (pieces.empty() || all.IsEmpty())
        return true;
    std::vector<Box> boxes(pieces.size());
    for (int y = 0; y < view.height; ++y)
        for (int x = 0; x < view.width; ++x)
            if (const int piece = view.pieces[size_t(y) * size_t(view.width) + size_t(x)]; piece >= 0)
            {
                Box& box = boxes[size_t(piece)];
                box.low = GfVec2i(std::min(box.low[0], x), std::min(box.low[1], y));
                box.high = GfVec2i(std::max(box.high[0], x), std::max(box.high[1], y));
                ++box.pixels;
            }
    out->width = width;
    out->height = height;
    std::shared_ptr<const Sheet> sheet;
    if (!wantsShapes)
    {
        out->color.assign(4 * size_t(width) * size_t(height), 0.0f);
        sheet = findSheet(paper);
    }
    for (size_t first = 0; first < pieces.size();)
    {
        size_t last = first;
        for (double pixels = 0.0; last < pieces.size(); ++last)
        {
            const Box& box = boxes[last];
            if (!box.isEmpty())
                pixels += double(box.high[0] - box.low[0] + 1) * double(box.high[1] - box.low[1] + 1);
            if (last > first && pixels > kPixelsAtOnce)
                break;
        }
        std::vector<Cut> cuts(last - first);
        std::vector<std::vector<PaperSheet>> shapes(cuts.size());
        std::atomic<bool> isStopped{false};
        WorkParallelForN(
            cuts.size(),
            [&](size_t begin, size_t end) {
                for (size_t i = begin; i < end; ++i)
                {
                    if (isStopped || (cancelled && cancelled()))
                    {
                        isStopped = true;
                        return;
                    }
                    const size_t piece = first + i;
                    if (boxes[piece].isEmpty())
                        continue;
                    cuts[i] = cut(view, pieces[piece], int(piece), boxes[piece], wantsShapes);
                    if (wantsShapes)
                        addShapes(view, pieces[piece], cuts[i], piece, all, &shapes[i]);
                }
            },
            1);
        if (isStopped)
            return false;
        for (size_t i = 0; i < cuts.size(); ++i)
        {
            if (cancelled && cancelled())
                return false;
            out->count += boxes[first + i].isEmpty() ? 0 : 1 + cuts[i].lights.size();
            if (wantsShapes)
                std::move(shapes[i].begin(), shapes[i].end(), std::back_inserter(out->sheets));
            else if (!boxes[first + i].isEmpty())
                lay(view, pieces[first + i], cuts[i], *sheet, sheetDepth(paper), all, out);
        }
        first = last;
    }
    return true;
}

void layUnder(const CutPaper& paper, std::vector<float>* color)
{
    if (paper.color.size() != color->size())
        return;
    WorkParallelForN(color->size() / 4, [&](size_t begin, size_t end) {
        for (size_t i = 4 * begin; i < 4 * end; i += 4)
        {
            const float open = 1.0f - (*color)[i + 3];
            if (open > 0.0f)
                for (size_t k = i; k < i + 4; ++k)
                    (*color)[k] += open * paper.color[k];
        }
    });
}

}  // namespace usdcc_npr
