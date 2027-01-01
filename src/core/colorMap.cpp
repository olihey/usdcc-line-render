#include "core/colorMap.h"

#include "core/halve.h"
#include "core/noise.h"

#include <pxr/base/gf/matrix3d.h>
#include <pxr/base/gf/vec3d.h>

#include <algorithm>
#include <cmath>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

// How different two colors of a palette are at least.
constexpr float kLeastApart = 0.07f;
// The palette is found among so many values along a side, or some more. They are not blurred, as there are other colors then
// where two meet.
constexpr int kPaletteSize = 128;
// A texture is too fine for a width if less than that of a place as wide is one color, for the mean of all places.
constexpr float kLeastClear = 0.7f;
// How much there is of each of its colors is kept for levels with no more values than that along a side.
constexpr int kSharesSize = 512;

// A color as the eye sees it, more or less: dark ones are farther from each other than their light says.
GfVec3f seenAs(const GfVec3f& color)
{
    return GfVec3f(std::sqrt(std::max(color[0], 0.0f)), std::sqrt(std::max(color[1], 0.0f)),
                   std::sqrt(std::max(color[2], 0.0f)));
}

size_t nearestOf(const std::vector<GfVec3f>& colors, const GfVec3f& color)
{
    size_t nearest = 0;
    for (size_t i = 1; i < colors.size(); ++i)
        if ((colors[i] - color).GetLengthSq() < (colors[nearest] - color).GetLengthSq())
            nearest = i;
    return nearest;
}

// The one that looks most like a linear color.
size_t likest(const std::vector<GfVec3f>& colors, const GfVec3f& color)
{
    size_t best = 0;
    for (size_t i = 1; i < colors.size(); ++i)
        if (differenceOf(colors[i], color) < differenceOf(colors[best], color))
            best = i;
    return best;
}

long wrapped(long at, long size, ClearMap::Wrap wrap)
{
    switch (wrap)
    {
    case ClearMap::Wrap::kRepeat:
        return ((at % size) + size) % size;
    case ClearMap::Wrap::kMirror:
        at = ((at % (2 * size)) + 2 * size) % (2 * size);
        return at < size ? at : 2 * size - 1 - at;
    default:
        return std::clamp(at, 0L, size - 1);
    }
}

}  // namespace

float differenceOf(const GfVec3f& a, const GfVec3f& b)
{
    const GfVec3f apart = seenAs(a) - seenAs(b);
    return std::sqrt(GfDot(apart, apart) / 3.0f);
}

ColorMap::ColorMap(int width, int height, std::vector<GfVec3f> values, const ClearMap::Layout& layout,
                   const GfVec3f& outside)
    : _layout(layout), _outside(outside)
{
    width = std::max(width, 1);
    height = std::max(height, 1);
    values.resize(size_t(width) * size_t(height), GfVec3f(0.0f));
    _findPalette(width, height, values);
    _outsideColor = likest(_palette, outside);
    // One picture for each color of the palette.
    std::vector<std::vector<float>> shares(_palette.size(), std::vector<float>(values.size(), 0.0f));
    std::vector<GfVec3f> palette;
    for (const GfVec3f& color : _palette)
        palette.push_back(seenAs(color));
    for (size_t i = 0; i < values.size(); ++i)
        shares[nearestOf(palette, seenAs(values[i]))][i] = 1.0f;
    for (;;)
    {
        Level level;
        level.width = width;
        level.height = height;
        level.values.reserve(values.size());
        for (const GfVec3f& value : values)
            level.values.push_back(GfVec3h(value));
        if (std::max(width, height) <= kSharesSize)
        {
            level.shares.resize(values.size());
            for (size_t i = 0; i < values.size(); ++i)
                for (size_t k = 0; k < shares.size(); ++k)
                    level.shares[i][k] = uint8_t(std::lround(255.0f * std::clamp(shares[k][i], 0.0f, 1.0f)));
        }
        double clear = 0.0;
        for (size_t i = 0; i < values.size(); ++i)
        {
            float most = 0.0f;
            for (const std::vector<float>& share : shares)
                most = std::max(most, share[i]);
            clear += double(most);
        }
        level.clearness = float(clear / double(values.size()));
        _levels.push_back(std::move(level));
        if (width == 1 && height == 1)
            break;
        const int newWidth = (width + 1) / 2, newHeight = (height + 1) / 2;
        values = halve<GfVec3d>(values, width, height, newWidth, newHeight);
        for (std::vector<float>& share : shares)
            share = halve<double>(share, width, height, newWidth, newHeight);
        width = newWidth;
        height = newHeight;
    }
    _mean = values[0];
}

double ColorMap::density() const
{
    const GfMatrix3d& m = _layout.transform;
    return std::abs(m[0][0] * m[1][1] - m[0][1] * m[1][0]) * _levels[0].width * _levels[0].height;
}

ColorMap::Around ColorMap::_around(const Level& level, const GfVec2d& place) const
{
    double x = place[0] * level.width - 0.5, y = place[1] * level.height - 0.5;
    // Beyond that there are no places left between two values. The same for what is no number.
    if (!(std::abs(x) < 1e9) || !(std::abs(y) < 1e9))
        x = y = 0.0;
    const double left = std::floor(x), low = std::floor(y);
    const float s = float(x - left), t = float(y - low);
    const auto valueAt = [&](long u, long v) {
        const bool isOutside = (_layout.wrap[0] == ClearMap::Wrap::kOutside && (u < 0 || u >= level.width)) ||
                               (_layout.wrap[1] == ClearMap::Wrap::kOutside && (v < 0 || v >= level.height));
        return isOutside ? -1L
                         : wrapped(v, level.height, _layout.wrap[1]) * long(level.width) +
                               wrapped(u, level.width, _layout.wrap[0]);
    };
    const long u = long(left), v = long(low);
    return {{valueAt(u, v), valueAt(u + 1, v), valueAt(u, v + 1), valueAt(u + 1, v + 1)},
            {(1.0f - s) * (1.0f - t), s * (1.0f - t), (1.0f - s) * t, s * t}};
}

GfVec3f ColorMap::_at(const Level& level, const GfVec2d& place) const
{
    const Around around = _around(level, place);
    GfVec3f color(0.0f);
    for (size_t i = 0; i < around.values.size(); ++i)
        color += (around.values[i] < 0 ? _outside : GfVec3f(level.values[size_t(around.values[i])])) * around.weights[i];
    return color;
}

GfVec2d ColorMap::_placeOf(const GfVec2d& coordinates) const
{
    const GfVec3d on = GfVec3d(coordinates[0], coordinates[1], 1.0) * _layout.transform;
    return GfVec2d(on[0], on[1]);
}

double ColorMap::_levelFor(double width) const
{
    // Also for what is no number.
    return width > 1.0 ? std::min(std::log2(width), double(_levels.size() - 1)) : 0.0;
}

GfVec3f ColorMap::at(const GfVec2d& coordinates, double width) const
{
    const GfVec2d place = _placeOf(coordinates);
    const double level = _levelFor(width);
    const size_t fine = size_t(level);
    const float part = float(level - double(fine));
    const GfVec3f color = _at(_levels[fine], place);
    return part > 0.0f ? color * (1.0f - part) + _at(_levels[fine + 1], place) * part : color;
}

const GfVec3f& ColorMap::mostAt(const GfVec2d& coordinates, double width) const
{
    const double seen = _levelFor(width);
    const size_t next = std::min(size_t(seen) + 1, _levels.size() - 1);
    const float off = float(seen - std::floor(seen));
    if (_levels[size_t(seen)].clearness * (1.0f - off) + _levels[next].clearness * off < kLeastClear)
    {
        const GfVec3f mixed = at(coordinates, width);
        const GfVec3f& like = _palette[likest(_palette, mixed)];
        return differenceOf(_mean, mixed) < differenceOf(like, mixed) ? _mean : like;
    }
    const GfVec2d place = _placeOf(coordinates);
    double level = _levelFor(width);
    while (_levels[size_t(level)].shares.empty())
        level = std::floor(level) + 1.0;
    const size_t fine = size_t(level);
    const float part = float(level - double(fine));
    std::array<float, kMostColors> all{};
    for (const size_t add : {size_t(0), size_t(1)})
    {
        const float much = add == 0 ? 1.0f - part : part;
        if (much <= 0.0f)
            continue;
        const Level& from = _levels[fine + add];
        const Around around = _around(from, place);
        for (size_t i = 0; i < around.values.size(); ++i)
            if (around.values[i] < 0)
                all[_outsideColor] += 255.0f * much * around.weights[i];
            else
                for (size_t k = 0; k < _palette.size(); ++k)
                    all[k] += float(from.shares[size_t(around.values[i])][k]) * much * around.weights[i];
    }
    return _palette[size_t(std::max_element(all.begin(), all.begin() + std::ptrdiff_t(_palette.size())) - all.begin())];
}

void ColorMap::_findPalette(int width, int height, const std::vector<GfVec3f>& values)
{
    std::vector<GfVec3f> seen;
    const int across = (width - 1) / kPaletteSize + 1, up = (height - 1) / kPaletteSize + 1;
    // One of each block, by chance and always the same: a regular pattern could hide some of its colors otherwise.
    for (int y = 0; y < height; y += up)
        for (int x = 0; x < width; x += across)
        {
            const int atX = std::min(x + int(unitOf(uint32_t(x), uint32_t(y), 1u) * across), width - 1);
            const int atY = std::min(y + int(unitOf(uint32_t(x), uint32_t(y), 2u) * up), height - 1);
            seen.push_back(seenAs(values[size_t(atY) * size_t(width) + size_t(atX)]));
        }
    std::vector<GfVec3f> colors = {GfVec3f(0.0f)};
    for (const GfVec3f& one : seen)
        colors[0] += one / float(seen.size());
    std::vector<size_t> of(seen.size(), 0);
    // Each goes to the middle of those that are nearest to it, and one that has none is left out.
    const auto settle = [&] {
        constexpr int kRounds = 8;
        for (int round = 0; round < kRounds; ++round)
        {
            std::vector<GfVec3f> sums(colors.size(), GfVec3f(0.0f));
            std::vector<float> counts(colors.size(), 0.0f);
            for (size_t i = 0; i < seen.size(); ++i)
            {
                of[i] = nearestOf(colors, seen[i]);
                sums[of[i]] += seen[i];
                counts[of[i]] += 1.0f;
            }
            std::vector<GfVec3f> next;
            for (size_t k = 0; k < colors.size(); ++k)
                if (counts[k] > 0.0f)
                    next.push_back(sums[k] / counts[k]);
            colors = std::move(next);
        }
    };
    // The color that does worst is split, until there are enough, or all are like one of them.
    while (colors.size() < kMostColors)
    {
        std::vector<float> errors(colors.size(), 0.0f);
        std::vector<size_t> farthest(colors.size(), 0);
        std::vector<float> most(colors.size(), -1.0f);
        for (size_t i = 0; i < seen.size(); ++i)
        {
            const size_t k = nearestOf(colors, seen[i]);
            const float error = (seen[i] - colors[k]).GetLengthSq();
            errors[k] += error;
            if (error > most[k])
            {
                most[k] = error;
                farthest[k] = i;
            }
        }
        const size_t worst = size_t(std::max_element(errors.begin(), errors.end()) - errors.begin());
        if (std::sqrt(most[worst] / 3.0f) < kLeastApart)
            break;
        const size_t before = colors.size();
        colors.push_back(seen[farthest[worst]]);
        settle();
        if (colors.size() <= before)
            break;
    }
    // Two that are hard to tell apart are one.
    for (size_t i = 0; i < colors.size(); ++i)
        for (size_t k = colors.size(); k-- > i + 1;)
            if ((colors[i] - colors[k]).GetLength() / std::sqrt(3.0f) < kLeastApart)
                colors.erase(colors.begin() + std::ptrdiff_t(k));
    for (const GfVec3f& color : colors)
        _palette.push_back(GfCompMult(color, color));
}

}  // namespace usdcc_npr
