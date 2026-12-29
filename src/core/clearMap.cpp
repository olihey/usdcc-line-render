#include "core/clearMap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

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

// How far from a side of a triangle, in values, crossBeside() looks, and as a part of the triangle's height.
constexpr double kBeside = 0.02;
constexpr double kMostBeside = 0.1;
// How close to a side a piece of a border runs along it, in values, and for how long at least: what is shorter may
// just end there.
constexpr double kAlong = 1e-3;
constexpr double kLeastAlong = 0.05;
// How close two ends of pieces on a border of the texture are one, in values.
constexpr double kSameEnd = 1e-6;
// How far a border may be from the pieces that stand for it, in values as large as a pixel.
constexpr double kSmooth = 0.25;

double crossOf(const GfVec2d& a, const GfVec2d& b) { return a[0] * b[1] - a[1] * b[0]; }

// Leaves out the points that a straight line may stand for, between the first and the last one.
void simplify(const std::vector<GfVec2d>& points, size_t first, size_t last, double most, std::vector<GfVec2d>* kept)
{
    const GfVec2d a = points[first], way = points[last] - a;
    const double length2 = GfDot(way, way);
    double worst = most * most;
    size_t found = first;
    for (size_t i = first + 1; i < last; ++i)
    {
        const GfVec2d to = points[i] - a;
        const GfVec2d apart = length2 > 0.0 ? to - way * std::clamp(GfDot(to, way) / length2, 0.0, 1.0) : to;
        if (const double distance2 = GfDot(apart, apart); distance2 > worst)
        {
            worst = distance2;
            found = i;
        }
    }
    if (found != first)
    {
        simplify(points, first, found, most, kept);
        kept->push_back(points[found]);
        simplify(points, found, last, most, kept);
    }
}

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
    const Level& level = _levels[size_t(number)];
    _cross(_place(from, level), _place(to, level), number, pieces);
}

void ClearMap::crossBeside(const GfVec2d& from, const GfVec2d& to, const GfVec2d& inside, int number,
                           std::vector<Piece>* pieces) const
{
    const Level& level = _levels[size_t(number)];
    const GfVec2d a = _place(from, level), b = _place(to, level), way = b - a;
    const double length = way.GetLength();
    const double height = length > 0.0 ? crossOf(way, _place(inside, level) - a) / length : 0.0;
    GfVec2d aside(0.0);
    if (height != 0.0)
        aside = GfVec2d(-way[1], way[0]) / length *
                std::copysign(std::min(kBeside, kMostBeside * std::abs(height)), height);
    _cross(a + aside, b + aside, number, pieces);
}

double ClearMap::lengthOf(const GfVec2d& from, const GfVec2d& to, int number) const
{
    const Level& level = _levels[size_t(number)];
    return (_place(to, level) - _place(from, level)).GetLength();
}

// `a` and `b` are in values of the level.
void ClearMap::_cross(const GfVec2d& a, const GfVec2d& b, int number, std::vector<Piece>* pieces) const
{
    pieces->clear();
    const Level& level = _levels[size_t(number)];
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
        pieces->push_back({0.0, 1.0, _isOutside(level, a) ? _throughOutside
                                                          : _through(level.cut, _value(level, std::lround(a[0]),
                                                                                       std::lround(a[1])))});
    pieces->back().to = 1.0;
}

void ClearMap::trace(const GfVec2d corners[3], int number, int detail, std::vector<Trace>* traces) const
{
    traces->clear();
    const Level& level = _levels[size_t(number)];
    GfVec2d p[3];
    for (int i = 0; i < 3; ++i)
    {
        p[i] = _place(corners[i], level);
        if (!(std::abs(p[i][0]) < 1e9) || !(std::abs(p[i][1]) < 1e9))
            return;
    }
    const double area = crossOf(p[1] - p[0], p[2] - p[0]);
    const bool isOneValue = level.width == 1 && level.height == 1;
    const bool hasOutside = _layout.wrap[0] == Wrap::kOutside || _layout.wrap[1] == Wrap::kOutside;
    if (!_cut || area == 0.0 || (isOneValue && !hasOutside))
        return;
    GfVec2d low(std::min({p[0][0], p[1][0], p[2][0]}), std::min({p[0][1], p[1][1], p[2][1]}));
    GfVec2d high(std::max({p[0][0], p[1][0], p[2][0]}), std::max({p[0][1], p[1][1], p[2][1]}));
    if (high[0] - low[0] + high[1] - low[1] > kMostSteps)
        return;

    // Where the texture's values are asked for: on the triangle, and within the texture's borders if there is nothing
    // of it beyond them. A point is inside of a line where its product with the normal is no less than the number.
    struct Side
    {
        GfVec2d normal;
        double least;
    };
    std::array<Side, 7> sides;
    size_t sideCount = 0;
    for (int i = 0; i < 3; ++i)
    {
        const GfVec2d way = p[(i + 1) % 3] - p[i];
        const GfVec2d normal = GfVec2d(-way[1], way[0]) * (area > 0.0 ? 1.0 : -1.0) / way.GetLength();
        sides[sideCount++] = {normal, GfDot(normal, p[i])};
    }
    const int size[2] = {level.width, level.height};
    for (int axis = 0; axis < 2; ++axis)
        if (_layout.wrap[axis] == Wrap::kOutside)
        {
            GfVec2d normal(0.0);
            normal[axis] = 1.0;
            const double first = -0.5 - kOnBorder, last = size[axis] - 0.5 + kOnBorder;
            sides[sideCount++] = {normal, first};
            sides[sideCount++] = {-normal, -last};
            low[axis] = std::max(low[axis], first);
            high[axis] = std::min(high[axis], last);
        }
    // Keeps the part of a way that is inside of all lines but one.
    const auto clip = [&](const GfVec2d& a, const GfVec2d& b, size_t without, double* t0, double* t1) {
        *t0 = 0.0;
        *t1 = 1.0;
        for (size_t i = 0; i < sideCount; ++i)
        {
            if (i == without)
                continue;
            const double atA = GfDot(sides[i].normal, a) - sides[i].least;
            const double atB = GfDot(sides[i].normal, b) - sides[i].least;
            if (atA < 0.0 && atB < 0.0)
                return false;
            if (atA < 0.0)
                *t0 = std::max(*t0, atA / (atA - atB));
            else if (atB < 0.0)
                *t1 = std::min(*t1, atA / (atA - atB));
        }
        return *t0 <= *t1;
    };

    // A piece of the border within four values, or along the texture's own border.
    struct Bit
    {
        std::vector<GfVec2d> points;
        int64_t key[2];               // of the way between two values where it ends, or -1
        int next[2] = {-1, -1};       // twice the number of the piece that goes on there, and 1 more for its other end
    };
    std::vector<Bit> bits;
    std::unordered_map<int64_t, int> ends;  // those that nothing goes on from yet, by their keys
    const auto link = [&](int one, int other) {
        bits[size_t(one / 2)].next[one % 2] = other;
        bits[size_t(other / 2)].next[other % 2] = one;
    };
    const auto isAlong = [&](const std::vector<GfVec2d>& points) {
        for (size_t i = 0; i < 3; ++i)
            if (std::all_of(points.begin(), points.end(), [&](const GfVec2d& point) {
                    return GfDot(sides[i].normal, point) - sides[i].least < kAlong;
                }))
                return true;
        return false;
    };
    const auto addBit = [&](Bit bit) {
        // What runs along a side of the triangle is not of the triangle alone.
        if ((bit.points.back() - bit.points.front()).GetLength() > kLeastAlong && isAlong(bit.points))
            return;
        bits.push_back(std::move(bit));
        for (int i = 0; i < 2; ++i)
            if (const int64_t key = bits.back().key[i]; key >= 0)
            {
                const int end = 2 * int(bits.size() - 1) + i;
                if (const auto [found, isNew] = ends.emplace(key, end); !isNew)
                {
                    link(found->second, end);
                    ends.erase(found);
                }
            }
    };

    const double cut = level.cut;
    const long firstX = long(std::floor(low[0])), firstY = long(std::floor(low[1])), lastY = long(std::floor(high[1]));
    const int64_t across = int64_t(std::floor(high[0])) - firstX + 2;
    const auto keyOf = [&](long x, long y, int isUp) {
        return 2 * ((int64_t(y) - firstY) * across + (int64_t(x) - firstX)) + isUp;
    };
    const int parts = 1 << (detail / 2 + 1);
    for (long y = firstY; y <= lastY; ++y)
    {
        // The part of the triangle between this row of values and the next.
        double left = HUGE_VAL, right = -HUGE_VAL;
        for (int i = 0; i < 3; ++i)
        {
            const GfVec2d &a = p[i], &b = p[(i + 1) % 3];
            const double bottom = std::max(std::min(a[1], b[1]), double(y));
            const double top = std::min(std::max(a[1], b[1]), y + 1.0);
            if (bottom > top)
                continue;
            for (const double at : {bottom, top})
            {
                const double t = a[1] != b[1] ? (at - a[1]) / (b[1] - a[1]) : 0.0;
                const double x = a[0] + (b[0] - a[0]) * t;
                left = std::min(left, a[1] != b[1] ? x : std::min(a[0], b[0]));
                right = std::max(right, a[1] != b[1] ? x : std::max(a[0], b[0]));
            }
        }
        left = std::max(left, low[0]);
        right = std::min(right, high[0]);
        if (!(left <= right))
            continue;
        const long begin = long(std::floor(left)), end = long(std::floor(right));
        double v10 = _value(level, begin, y), v11 = _value(level, begin, y + 1);
        for (long x = begin; x <= end; ++x)
        {
            const double v00 = v10, v01 = v11;
            v10 = _value(level, x + 1, y);
            v11 = _value(level, x + 1, y + 1);
            const bool h00 = v00 > cut, h10 = v10 > cut, h01 = v01 > cut, h11 = v11 > cut;
            if (h00 == h10 && h00 == h01 && h00 == h11)
                continue;
            // Where the border goes through the four ways between the values: below, right, above and left.
            const auto between = [&](double from, double to) { return (cut - from) / (to - from); };
            const GfVec2d places[4] = {GfVec2d(x + (h00 != h10 ? between(v00, v10) : 0.0), double(y)),
                                       GfVec2d(x + 1.0, y + (h10 != h11 ? between(v10, v11) : 0.0)),
                                       GfVec2d(x + (h01 != h11 ? between(v01, v11) : 0.0), y + 1.0),
                                       GfVec2d(double(x), y + (h00 != h01 ? between(v00, v01) : 0.0))};
            const int64_t keys[4] = {keyOf(x, y, 0), keyOf(x + 1, y, 1), keyOf(x, y + 1, 0), keyOf(x, y, 1)};
            const bool crosses[4] = {h00 != h10, h10 != h11, h01 != h11, h00 != h01};
            int pairs[2][2] = {{-1, -1}, {-1, -1}};
            if (crosses[0] && crosses[1] && crosses[2] && crosses[3])
            {
                // Two values that lie opposite are on the same side. The one in the middle says whether they are
                // connected.
                const bool isOpen = ((v00 * v11 - v01 * v10) / (v00 + v11 - v01 - v10) > cut) == h00;
                pairs[0][0] = 0;
                pairs[0][1] = isOpen ? 1 : 3;
                pairs[1][0] = 2;
                pairs[1][1] = isOpen ? 3 : 1;
            }
            else
                for (int i = 0; i < 4; ++i)
                    if (crosses[i])
                        pairs[0][pairs[0][0] < 0 ? 0 : 1] = i;
            for (const auto& pair : pairs)
            {
                if (pair[0] < 0)
                    continue;
                const GfVec2d a = places[pair[0]], b = places[pair[1]], way = b - a;
                // Between the two it is a hyperbola: it is looked for straight across the way.
                std::vector<GfVec2d> curve = {a};
                const GfVec2d aside(-way[1], way[0]);
                for (int i = 1; i < parts; ++i)
                {
                    GfVec2d point = a + way * (double(i) / parts);
                    const double u = point[0] - x, w = point[1] - y, both = v00 - v10 - v01 + v11;
                    const double alongU = v10 - v00 + both * w, alongV = v01 - v00 + both * u;
                    const double c = v00 + (v10 - v00) * u + (v01 - v00) * w + both * u * w - cut;
                    const double l = alongU * aside[0] + alongV * aside[1], q = both * aside[0] * aside[1];
                    const double under = l * l - 4.0 * q * c;
                    if (const double half = l + std::copysign(std::sqrt(std::max(under, 0.0)), l);
                        under >= 0.0 && half != 0.0)
                        if (const double s = -2.0 * c / half; std::abs(s) < 0.5)
                            point += aside * s;
                    curve.push_back(point);
                }
                curve.push_back(b);
                Bit bit;
                bit.key[0] = keys[pair[0]];
                for (size_t i = 0; i + 1 < curve.size(); ++i)
                {
                    double t0, t1;
                    const bool isIn = clip(curve[i], curve[i + 1], sideCount, &t0, &t1);
                    const GfVec2d step = curve[i + 1] - curve[i];
                    if (!isIn || t0 > 0.0)
                    {
                        if (bit.points.size() > 1)
                        {
                            bit.key[1] = -1;
                            addBit(std::move(bit));
                        }
                        bit = Bit();
                        bit.key[0] = -1;
                    }
                    if (!isIn)
                        continue;
                    if (bit.points.empty())
                        bit.points.push_back(curve[i] + step * t0);
                    bit.points.push_back(t1 == 1.0 ? curve[i + 1] : curve[i] + step * t1);
                    if (t1 == 1.0)
                        continue;
                    bit.key[1] = -1;
                    addBit(std::move(bit));
                    bit = Bit();
                    bit.key[0] = -1;
                }
                if (bit.points.size() > 1)
                {
                    bit.key[1] = keys[pair[1]];
                    addBit(std::move(bit));
                }
            }
        }
    }

    // The texture's own borders, if what is beyond them is not as it is inside.
    for (size_t side = 3; side < sideCount; ++side)
    {
        const GfVec2d normal = sides[side].normal, along(-normal[1], normal[0]);
        const double reach = std::abs(low[0]) + std::abs(low[1]) + std::abs(high[0]) + std::abs(high[1]) + 1.0;
        GfVec2d a = normal * sides[side].least - along * reach, b = normal * sides[side].least + along * reach;
        double t0, t1;
        if (!clip(a, b, side, &t0, &t1) || t0 == t1)
            continue;
        const GfVec2d way = b - a;
        b = a + way * t1;
        a += way * t0;
        const GfVec2d inside = normal * (0.5 * kOnBorder);
        std::vector<Piece> pieces;
        _cross(a + inside, b + inside, number, &pieces);
        for (const Piece& piece : pieces)
            if (isHole(piece.through) != isHole(_throughOutside))
            {
                Bit bit;
                bit.points = {a + (b - a) * piece.from, a + (b - a) * piece.to};
                bit.key[0] = bit.key[1] = -1;
                addBit(std::move(bit));
            }
        // What ends there goes on along it.
        std::vector<std::pair<double, int>> onIt;
        for (size_t i = 0; i < bits.size(); ++i)
            for (int end = 0; end < 2; ++end)
            {
                const GfVec2d& point = end == 0 ? bits[i].points.front() : bits[i].points.back();
                if (bits[i].next[end] < 0 && std::abs(GfDot(normal, point) - sides[side].least) < kSameEnd)
                    onIt.push_back({GfDot(along, point), 2 * int(i) + end});
            }
        std::sort(onIt.begin(), onIt.end());
        for (size_t i = 0; i + 1 < onIt.size(); ++i)
            if (onIt[i + 1].first - onIt[i].first < kSameEnd && onIt[i].second / 2 != onIt[i + 1].second / 2)
            {
                link(onIt[i].second, onIt[i + 1].second);
                ++i;
            }
    }

    // From end to end, and then what goes round.
    std::vector<char> isDone(bits.size());
    const auto toCorners = [&](const GfVec2d& place) {
        const GfVec2d from = place - p[0];
        return GfVec2d(crossOf(from, p[2] - p[0]) / area, crossOf(p[1] - p[0], from) / area);
    };
    std::vector<GfVec2d> line, kept;
    const auto follow = [&](int start) {
        line.clear();
        bool isClosed = false;
        for (int at = start;;)
        {
            const Bit& bit = bits[size_t(at / 2)];
            isDone[size_t(at / 2)] = true;
            const auto add = [&](const GfVec2d& point) {
                if (line.empty() || (point - line.back()).GetLength() > kSameEnd)
                    line.push_back(point);
            };
            if (at % 2 == 0)
                std::for_each(bit.points.begin(), bit.points.end(), add);
            else
                std::for_each(bit.points.rbegin(), bit.points.rend(), add);
            const int next = bit.next[1 - at % 2];
            if (next < 0)
                break;
            if (isDone[size_t(next / 2)])
            {
                isClosed = true;
                break;
            }
            at = next;
        }
        if (line.size() < 2 || isAlong(line))
            return;
        const double most = kSmooth / double(1 << detail);
        kept.assign(1, line.front());
        if (isClosed)
        {
            size_t farthest = 0;
            for (size_t i = 1; i < line.size(); ++i)
                if ((line[i] - line[0]).GetLength() > (line[farthest] - line[0]).GetLength())
                    farthest = i;
            if ((line.back() - line.front()).GetLength() > kSameEnd)
                line.push_back(line.front());
            simplify(line, 0, farthest, most, &kept);
            kept.push_back(line[farthest]);
            simplify(line, farthest, line.size() - 1, most, &kept);
            // A hole or a spot too small to have an inside.
            if (kept.size() < 3)
                return;
        }
        else
        {
            simplify(line, 0, line.size() - 1, most, &kept);
            kept.push_back(line.back());
        }
        Trace trace;
        trace.closed = isClosed;
        for (const GfVec2d& point : kept)
            trace.points.push_back(toCorners(point));
        traces->push_back(std::move(trace));
    };
    for (size_t i = 0; i < bits.size(); ++i)
        for (int end = 0; end < 2; ++end)
            if (!isDone[i] && bits[i].next[end] < 0)
                follow(2 * int(i) + end);
    for (size_t i = 0; i < bits.size(); ++i)
        if (!isDone[i])
            follow(2 * int(i));
}

}  // namespace usdcc_npr
