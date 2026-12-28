#include "core/clearMap.h"

#include <algorithm>
#include <cmath>
#include <utility>

using namespace pxr;

namespace ulr {

namespace {

// The steps in which a map without a cut counts.
constexpr int kSteps = 8;
// How far beyond a border of the texture a place still is on it, in values. A mesh whose coordinates end there
// would have holes along its own borders otherwise, by rounding.
constexpr double kOnBorder = 0.02;
// More values than that on one way, and the map is not looked at: it is as good as one value there.
constexpr double kMostSteps = 1e5;
// Values along a way below which a piece of it is only there by rounding: where a value is right at the cut, both sides
// of it may be the same.
constexpr double kNoPiece = 1e-6;
// How far a value may be from one of the two of a cut-out, as a part of their difference, and how many others may be
// away from any border between them.
constexpr float kLikeOne = 0.125f;
constexpr double kMostOthers = 0.01;
constexpr int kBorderWidth = 2;  // values to each side
// A hole lets nearly all through.
constexpr float kLeastOfHole = 0.9f;
// And what is there less than that.
constexpr float kMostOfThere = 0.75f;

// Of the same picture with half as many values each way, or one more if they are odd.
std::vector<float> halve(const std::vector<float>& values, int width, int height, int newWidth, int newHeight)
{
    // The ways are looked at one after the other. A new value covers the same part of the way as the old ones it is
    // made of, also where these do not go up evenly.
    const auto along = [](const std::vector<float>& from, int count, int newCount, int lines, bool isRow) {
        std::vector<float> to(size_t(newCount) * size_t(lines));
        const double scale = double(count) / newCount;
        const auto index = [&](int line, int i, int length) {
            return isRow ? size_t(line) * size_t(length) + size_t(i) : size_t(i) * size_t(lines) + size_t(line);
        };
        for (int i = 0; i < newCount; ++i)
        {
            const double low = i * scale, high = (i + 1) * scale;
            const int first = int(std::floor(low)), last = std::min(int(std::ceil(high)), count);
            for (int line = 0; line < lines; ++line)
            {
                double sum = 0.0;
                for (int k = first; k < last; ++k)
                    sum += from[index(line, k, count)] * (std::min(high, k + 1.0) - std::max(low, double(k)));
                to[index(line, i, newCount)] = float(sum / scale);
            }
        }
        return to;
    };
    return along(along(values, width, newWidth, height, true), height, newHeight, newWidth, false);
}

// The places between two on an axis where a way goes from one value to the next, as parts of the way, in order.
void addSteps(double from, double to, std::vector<double>* steps)
{
    if (from == to)
        return;
    const double low = std::min(from, to), high = std::max(from, to);
    for (double at = std::floor(low) + 1.0; at < high; at += 1.0)
        steps->push_back((at - from) / (to - from));
    if (to < from)
        std::reverse(steps->begin(), steps->end());
}

}  // namespace

std::optional<ClearMap::Cut> ClearMap::findCut(int width, int height, const std::vector<float>& values)
{
    if (values.empty() || values.size() != size_t(width) * size_t(height))
        return std::nullopt;
    const auto [least, most] = std::minmax_element(values.begin(), values.end());
    const float low = *least, high = *most;
    if (!(high >= kLeastOfHole) || !(low <= kMostOfThere))
        return std::nullopt;
    const float likeLow = low + (high - low) * kLikeOne, likeHigh = high - (high - low) * kLikeOne;
    const double allowed = kMostOthers * double(values.size());
    size_t others = 0;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
        {
            const float value = values[size_t(y) * size_t(width) + size_t(x)];
            if (value <= likeLow || value >= likeHigh)
                continue;
            bool hasLow = false, hasHigh = false;
            for (int v = std::max(y - kBorderWidth, 0); v <= std::min(y + kBorderWidth, height - 1); ++v)
                for (int u = std::max(x - kBorderWidth, 0); u <= std::min(x + kBorderWidth, width - 1); ++u)
                {
                    const float beside = values[size_t(v) * size_t(width) + size_t(u)];
                    hasLow = hasLow || beside <= likeLow;
                    hasHigh = hasHigh || beside >= likeHigh;
                }
            if ((!hasLow || !hasHigh) && double(++others) > allowed)
                return std::nullopt;
        }
    return Cut{0.5f * (low + high), low};
}

ClearMap::ClearMap(int width, int height, std::vector<float> values, const Layout& layout, std::optional<Cut> cut)
    : _layout(layout), _cut(cut)
{
    width = std::max(width, 1);
    height = std::max(height, 1);
    values.resize(size_t(width) * size_t(height), 0.0f);
    // One value is enough where all of them say the same.
    const float cutAt = cut ? cut->at : 0.0f, first = _through(cutAt, values[0]);
    if (std::all_of(values.begin(), values.end(), [&](float value) { return _through(cutAt, value) == first; }))
    {
        width = height = 1;
        values.resize(1);
    }
    _levels.push_back({width, height, std::move(values), cutAt});
    _throughOutside = _through(_levels[0].cut, layout.outside);
    // Those that follow have how much of each value's area is cut out. A cut far from the middle would make small
    // things grow or shrink from level to level otherwise.
    std::vector<float> last = _levels[0].values;
    if (cut)
        for (float& value : last)
            value = value > cut->at ? 1.0f : 0.0f;
    while (width > 1 || height > 1)
    {
        const int newWidth = (width + 1) / 2, newHeight = (height + 1) / 2;
        last = halve(last, width, height, newWidth, newHeight);
        width = newWidth;
        height = newHeight;
        _levels.push_back({width, height, last, 0.5f});
    }
}

bool ClearMap::isClear() const
{
    const Level& level = _levels[0];
    const bool hasOutside = _layout.wrap[0] == Wrap::kOutside || _layout.wrap[1] == Wrap::kOutside;
    return (hasOutside && _throughOutside > 0.0f) ||
           std::any_of(level.values.begin(), level.values.end(),
                       [&](float value) { return _through(level.cut, value) > 0.0f; });
}

int ClearMap::levelFor(double fineness) const
{
    // Also for what is no number.
    return fineness >= 1.0 ? int(std::min(std::floor(fineness), double(levelCount() - 1))) : 0;
}

double ClearMap::density() const
{
    const GfMatrix3d& m = _layout.transform;
    return std::abs(m[0][0] * m[1][1] - m[0][1] * m[1][0]) * _levels[0].width * _levels[0].height;
}

// In values of a level, where a whole number is the middle of one.
GfVec2d ClearMap::_place(const GfVec2d& coordinates, const Level& level) const
{
    const GfVec3d place = GfVec3d(coordinates[0], coordinates[1], 1.0) * _layout.transform;
    return GfVec2d(place[0] * level.width - 0.5, place[1] * level.height - 0.5);
}

bool ClearMap::_isOutside(const Level& level, const GfVec2d& place) const
{
    const int size[2] = {level.width, level.height};
    for (int i = 0; i < 2; ++i)
        if (_layout.wrap[i] == Wrap::kOutside && (place[i] < -0.5 - kOnBorder || place[i] > size[i] - 0.5 + kOnBorder))
            return true;
    return false;
}

float ClearMap::_value(const Level& level, long x, long y) const
{
    long at[2] = {x, y};
    const long size[2] = {level.width, level.height};
    for (int i = 0; i < 2; ++i)
    {
        if (at[i] >= 0 && at[i] < size[i])
            continue;
        switch (_layout.wrap[i])
        {
        case Wrap::kRepeat:
            at[i] = ((at[i] % size[i]) + size[i]) % size[i];
            break;
        case Wrap::kMirror:
            at[i] = ((at[i] % (2 * size[i])) + 2 * size[i]) % (2 * size[i]);
            at[i] = at[i] < size[i] ? at[i] : 2 * size[i] - 1 - at[i];
            break;
        case Wrap::kClamp:
        case Wrap::kOutside:
            at[i] = std::clamp(at[i], 0L, size[i] - 1);
            break;
        }
    }
    return level.values[size_t(at[1]) * size_t(level.width) + size_t(at[0])];
}

float ClearMap::_through(float cut, double value) const
{
    if (_cut)
        return value > cut ? 1.0f : _cut->there;
    return float(std::clamp(std::floor(value * kSteps + 0.5), 0.0, double(kSteps)) / kSteps);
}

float ClearMap::at(const GfVec2d& coordinates, int number) const
{
    const Level& level = _levels[size_t(number)];
    const GfVec2d place = _place(coordinates, level);
    // Beyond that a float has no places left between two values.
    if (!(std::abs(place[0]) < 1e9) || !(std::abs(place[1]) < 1e9))
        return 0.0f;
    if (_isOutside(level, place))
        return _throughOutside;
    const double left = std::floor(place[0]), low = std::floor(place[1]);
    const double u = place[0] - left, v = place[1] - low;
    const long x = long(left), y = long(low);
    return _through(level.cut, (_value(level, x, y) * (1.0 - u) + _value(level, x + 1, y) * u) * (1.0 - v) +
                               (_value(level, x, y + 1) * (1.0 - u) + _value(level, x + 1, y + 1) * u) * v);
}

void ClearMap::cross(const GfVec2d& from, const GfVec2d& to, int number, std::vector<Piece>* pieces) const
{
    pieces->clear();
    const Level& level = _levels[size_t(number)];
    const GfVec2d a = _place(from, level), b = _place(to, level);
    for (const GfVec2d& end : {a, b})
        if (!(std::abs(end[0]) < 1e9) || !(std::abs(end[1]) < 1e9))
        {
            pieces->push_back({0.0, 1.0, 0.0f});
            return;
        }
    if (std::abs(b[0] - a[0]) + std::abs(b[1] - a[1]) > kMostSteps)
    {
        pieces->push_back({0.0, 1.0, _through(_levels.back().cut, _levels.back().values[0])});
        return;
    }
    const double wayLength = (b - a).GetLength();
    const auto add = [&](double start, double end, float through) {
        if (!(start < end))
            return;
        if ((end - start) * wayLength < kNoPiece)
        {
            // It is as the one before it, or as the next if it is the first.
            if (!pieces->empty())
                pieces->back().to = end;
            return;
        }
        if (!pieces->empty() && pieces->back().through == through)
            pieces->back().to = end;
        else
            pieces->push_back({pieces->empty() ? 0.0 : pieces->back().to, end, through});
    };
    // Between four values the map is a surface that is straight along both axes. Along a way across them it is a
    // parabola.
    thread_local std::vector<double> across, up, steps, turns;
    across.clear();
    up.clear();
    addSteps(a[0], b[0], &across);
    addSteps(a[1], b[1], &up);
    steps.assign(1, 0.0);
    std::merge(across.begin(), across.end(), up.begin(), up.end(), std::back_inserter(steps));
    steps.push_back(1.0);
    const GfVec2d way = b - a;
    bool hasBorder = false;
    for (int i = 0; i < 2; ++i)
        if (_layout.wrap[i] == Wrap::kOutside && way[i] != 0.0)
            for (const double border : {-0.5 - kOnBorder, (i == 0 ? level.width : level.height) - 0.5 + kOnBorder})
                if (const double at = (border - a[i]) / way[i]; at > 0.0 && at < 1.0)
                {
                    steps.push_back(at);
                    hasBorder = true;
                }
    if (hasBorder)
        std::sort(steps.begin(), steps.end());
    for (size_t i = 0; i + 1 < steps.size(); ++i)
    {
        const double start = steps[i], end = steps[i + 1];
        if (!(start < end))
            continue;
        const GfVec2d middle = a + way * (0.5 * (start + end));
        if (_isOutside(level, middle))
        {
            add(start, end, _throughOutside);
            continue;
        }
        const double left = std::floor(middle[0]), low = std::floor(middle[1]);
        const long x = long(left), y = long(low);
        const double v00 = _value(level, x, y), v10 = _value(level, x + 1, y);
        const double v01 = _value(level, x, y + 1), v11 = _value(level, x + 1, y + 1);
        // From 0 to 1 between the two steps.
        const double length = end - start;
        const double u0 = a[0] + way[0] * start - left, du = way[0] * length;
        const double w0 = a[1] + way[1] * start - low, dw = way[1] * length;
        const double alongU = v10 - v00, alongV = v01 - v00, both = v00 - v10 - v01 + v11;
        const double c = v00 + alongU * u0 + alongV * w0 + both * u0 * w0;
        const double l = alongU * du + alongV * dw + both * (u0 * dw + w0 * du);
        const double q = both * du * dw;
        const auto valueAt = [&](double s) { return c + s * (l + s * q); };
        if (std::max({v00, v10, v01, v11}) == std::min({v00, v10, v01, v11}))
        {
            add(start, end, _through(level.cut, v00));
            continue;
        }
        turns.assign(1, 0.0);
        const auto findTurns = [&](double border) {
            // Without the usual loss where one of the two solutions is close to 0.
            const double rest = c - border, under = l * l - 4.0 * q * rest;
            const auto use = [&](double s) {
                if (s > 0.0 && s < 1.0)
                    turns.push_back(s);
            };
            if (under < 0.0)
                return;
            const double half = -0.5 * (l + std::copysign(std::sqrt(under), l));
            if (q != 0.0)
                use(half / q);
            if (half != 0.0)
                use(rest / half);
        };
        if (_cut)
            findTurns(level.cut);
        else
            for (int k = 1; k <= kSteps; ++k)
                findTurns((k - 0.5) / kSteps);
        std::sort(turns.begin(), turns.end());
        turns.push_back(1.0);
        for (size_t k = 0; k + 1 < turns.size(); ++k)
            add(k == 0 ? start : start + turns[k] * length, k + 2 == turns.size() ? end : start + turns[k + 1] * length,
                _through(level.cut, valueAt(0.5 * (turns[k] + turns[k + 1]))));
    }
    if (pieces->empty())
        pieces->push_back({0.0, 1.0, at(from, number)});
    pieces->back().to = 1.0;
}

}  // namespace ulr
