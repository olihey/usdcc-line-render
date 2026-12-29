#include "core/lens.h"

#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <optional>
#include <vector>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Radii are multiples of 1 over this many pixels.
constexpr int kSteps = 32;
// No radius is more than this part of the picture's height. A line that is spread as far hardly shows.
constexpr double kMostOfHeight = 0.125;
// Below this many pixels a line counts as sharp, and nothing cuts its blur off.
constexpr double kSharp = 0.5;
// Lines are laid over each other by how far they are spread, in steps from one radius to its double.
constexpr int kDoublings = 14;
// Of layers: first what is before the place in focus, the most blurred first, then what is sharp, then the rest.
constexpr int kSharpLayer = kDoublings, kLayers = 2 * kDoublings + 1;
constexpr double kLeast = 1e-6;  // of a pixel that is covered, more than what is left of sums
// Surfaces are looked at in squares of this many pixels, a power of 2, and closer only where they change.
constexpr int kTile = 16;
// How far off the blur of a surface may be in the middle of a square, in pixels, if it is taken from the corners.
constexpr double kFlat = 0.05;

// The disc a point becomes, as wide as it is in each row from its middle on. It includes the pixel it comes from.
struct Disc
{
    std::vector<float> halves;
    float share = 1.0f;  // how much of the point goes to each pixel
};

Disc makeDisc(double radius)
{
    Disc disc;
    const double full = radius + 0.5;
    // Half of the area between the middle and a line at `y`.
    const auto areaTo = [full](double y) {
        y = std::clamp(y / full, -1.0, 1.0);
        return 0.5 * full * full * (y * std::sqrt(1.0 - y * y) + std::asin(y));
    };
    const double area = 2.0 * (areaTo(full) - areaTo(-full));
    for (int row = 0; row - 0.5 < full; ++row)
        disc.halves.push_back(float(areaTo(row + 0.5) - areaTo(row - 0.5)));
    disc.share = float(1.0 / area);
    return disc;
}

// A pixel that has a line.
struct Source
{
    float color[4];
    int column;  // of the window
    int radius;  // in steps
    int layer;
};

int layerOf(int radius, bool isBefore)
{
    const double pixels = double(radius) / kSteps;
    if (pixels < kSharp)
        return kSharpLayer;
    const int doublings = std::min(int(std::floor(std::log2(pixels / kSharp))), kDoublings - 1);
    return isBefore ? kSharpLayer - 1 - doublings : kSharpLayer + 1 + doublings;
}

// The least radius in a layer behind the place in focus, in pixels.
double leastRadius(int layer) { return std::ldexp(kSharp, layer - kSharpLayer - 1); }

// From a place in the depth buffer to the distance from the camera.
class Distances
{
public:
    explicit Distances(const Frame& frame) : _p(frame.projection) {}
    double at(double depth) const
    {
        const double z = 2.0 * depth - 1.0;
        return (_p[3][2] - z * _p[3][3]) / (z * _p[2][3] - _p[2][2]) * _p[2][3] + _p[3][3];
    }

private:
    const GfMatrix4d& _p;
};

// The depth of the lines, for all pixels that have a color: what runs or was rubbed out of a line has none of its
// own, and gets that of the line next to it.
std::vector<float> spreadDepth(const Image& image, const GfRect2i& all)
{
    std::vector<float> depth = image.depth;
    std::vector<size_t> found, next;
    const auto forNeighbors = [&](size_t pixel, const auto& visit) {
        const int x = int(pixel % size_t(image.width)), y = int(pixel / size_t(image.width));
        if (x > all.GetMinX())
            visit(pixel - 1);
        if (x < all.GetMaxX())
            visit(pixel + 1);
        if (y > all.GetMinY())
            visit(pixel - size_t(image.width));
        if (y < all.GetMaxY())
            visit(pixel + size_t(image.width));
    };
    const auto lacksDepth = [&](size_t pixel) { return image.color[4 * pixel + 3] > 0.0f && !(depth[pixel] < 1.0f); };
    for (int y = all.GetMinY(); y <= all.GetMaxY(); ++y)
        for (int x = all.GetMinX(); x <= all.GetMaxX(); ++x)
        {
            const size_t pixel = size_t(y) * size_t(image.width) + size_t(x);
            if (!lacksDepth(pixel))
                continue;
            bool isBeside = false;
            forNeighbors(pixel, [&](size_t other) { isBeside = isBeside || depth[other] < 1.0f; });
            if (isBeside)
                found.push_back(pixel);
        }
    // One ring after the other, each from the nearest line in the ring before.
    std::vector<float> values;
    while (!found.empty())
    {
        values.clear();
        for (const size_t pixel : found)
        {
            float nearest = 1.0f;
            forNeighbors(pixel, [&](size_t other) { nearest = std::min(nearest, depth[other]); });
            values.push_back(nearest);
        }
        for (size_t i = 0; i < found.size(); ++i)
            depth[found[i]] = values[i];
        next.clear();
        for (const size_t pixel : found)
            forNeighbors(pixel, [&](size_t other) {
                if (lacksDepth(other))
                    next.push_back(other);
            });
        std::sort(next.begin(), next.end());
        next.erase(std::unique(next.begin(), next.end()), next.end());
        found.swap(next);
    }
    return depth;
}

// The sum of discs along one row of the picture. Each is kept as where it begins and ends, so a wide one costs no more
// than a narrow one.
class Row
{
public:
    explicit Row(int width) : _width(width), _change(size_t(width + 2) * 4) {}

    // Adds a disc's part of this row, from `low` to `high`. What is beyond the borders comes back mirrored.
    void add(double low, double high, const float* color, double share)
    {
        _add(low, high, color, share);
        if (low < 0.0)
            _add(0.0, -low, color, share);
        if (high > _width)
            _add(2.0 * _width - high, _width, color, share);
        isEmpty = false;
    }

    // The sums, for one pixel after the other, and starts from nothing again.
    template <class Visit>
    void drain(const Visit& visit)
    {
        double sum[4] = {};
        for (int x = 0; x < _width; ++x)
        {
            for (int i = 0; i < 4; ++i)
                sum[i] += _change[size_t(x) * 4 + size_t(i)];
            if (sum[3] > kLeast)
                visit(x, sum);
        }
        std::fill(_change.begin(), _change.end(), 0.0);
        isEmpty = true;
    }

    bool isEmpty = true;

private:
    void _add(double low, double high, const float* color, double share)
    {
        low = std::max(low, 0.0);
        high = std::min(high, double(_width));
        if (!(low < high))
            return;
        const int first = int(low), last = int(high);
        const double afterLow = low - first, afterHigh = high - last;
        for (int i = 0; i < 4; ++i)
        {
            const double value = share * double(color[i]);
            _change[size_t(first) * 4 + size_t(i)] += value * (1.0 - afterLow);
            _change[size_t(first + 1) * 4 + size_t(i)] += value * afterLow;
            _change[size_t(last) * 4 + size_t(i)] -= value * (1.0 - afterHigh);
            _change[size_t(last + 1) * 4 + size_t(i)] -= value * afterHigh;
        }
    }

    int _width;
    std::vector<double> _change;
};

// How blurred the surfaces are that one sees, in some rows of the picture: at four places in each pixel, in pixels.
//
// 1 over the distance changes evenly over a plane in the picture. So the corners of a square say all about it, unless
// its middle is something else or a line runs through it: that is where one surface ends and the next one begins. What
// has no lines of its own and is much smaller than a square can be missed.
class Surfaces
{
public:
    static constexpr int kPlaces = 4;

    // `depth` is that of the lines, for all of the image.
    Surfaces(const Frame& frame, const Scene& scene, const GfRect2i& all, const std::vector<float>& depth,
             int imageWidth)
        : _frame(frame), _scene(scene), _all(all), _depth(depth), _imageWidth(imageWidth),
          _clipToWorld((frame.view * frame.projection).GetInverse()), _near(Distances(frame).at(0.0)),
          _far(Distances(frame).at(1.0)), _known(size_t(all.GetWidth() + kTile - 1) / kTile),
          _blurs(size_t(all.GetWidth()) * kTile * kPlaces)
    {
    }

    // From now on it is about the rows from this one on, as many as a square has.
    void begin(int row)
    {
        _row = row;
        std::fill(_known.begin(), _known.end(), 0);
    }

    const float* at(int x, int y)
    {
        char& isKnown = _known[size_t(x / kTile)];
        if (!isKnown)
        {
            const int left = x / kTile * kTile;
            _find(left, 0, kTile,
                  {_look(left, 0), _look(left + kTile, 0), _look(left, kTile), _look(left + kTile, kTile)});
            isKnown = 1;
        }
        return _place(x, y - _row);
    }

private:
    // 1 over the distance at the corners of a square, row by row. 0 where there is nothing.
    using Corners = std::array<double, 4>;

    float* _place(int x, int y) { return &_blurs[(size_t(y) * size_t(_all.GetWidth()) + size_t(x)) * kPlaces]; }

    double _look(double x, double y) const
    {
        const double u = 2.0 * (x + _all.GetMinX() - _frame.window.GetMinX()) / _frame.window.GetWidth() - 1.0;
        const double v = 2.0 * (y + _row + _all.GetMinY() - _frame.window.GetMinY()) / _frame.window.GetHeight() - 1.0;
        const double part =
            _scene.firstHit(_clipToWorld.Transform(GfVec3d(u, v, -1.0)), _clipToWorld.Transform(GfVec3d(u, v, 1.0)));
        return part < 1.0 ? 1.0 / (_near + (_far - _near) * part) : 0.0;
    }

    float _blur(double inverse) const { return float(blurAt(_frame, inverse > 0.0 ? 1.0 / inverse : HUGE_VAL)); }

    bool _hasLine(int left, int bottom, int size) const
    {
        for (int y = bottom; y < std::min(bottom + size, _all.GetHeight() - _row); ++y)
            for (int x = left; x < std::min(left + size, _all.GetWidth()); ++x)
                if (_depth[size_t(y + _row + _all.GetMinY()) * size_t(_imageWidth) + size_t(x + _all.GetMinX())] < 1.0f)
                    return true;
        return false;
    }

    void _find(int left, int bottom, int size, const Corners& c)
    {
        if (left >= _all.GetWidth() || bottom + _row >= _all.GetHeight())
            return;
        const double half = 0.5 * size;
        const double middle = _look(left + half, bottom + half);
        const double off = std::abs(middle - 0.25 * (c[0] + c[1] + c[2] + c[3]));
        const bool isFlat = off * _frame.lens.radius / pixelSize(_frame) < kFlat;
        if (isFlat && (size == 1 || !_hasLine(left, bottom, size)))
        {
            for (int y = 0; y < size && bottom + y + _row < _all.GetHeight(); ++y)
                for (int x = 0; x < size && left + x < _all.GetWidth(); ++x)
                    for (int i = 0; i < kPlaces; ++i)
                    {
                        const double u = (x + _offset(i % 2)) / size, v = (y + _offset(i / 2)) / size;
                        _place(left + x, bottom + y)[i] =
                            _blur((1.0 - v) * ((1.0 - u) * c[0] + u * c[1]) + v * ((1.0 - u) * c[2] + u * c[3]));
                    }
            return;
        }
        if (size == 1)
        {
            for (int i = 0; i < kPlaces; ++i)
                _place(left, bottom)[i] = _blur(_look(left + _offset(i % 2), bottom + _offset(i / 2)));
            return;
        }
        const int step = size / 2;
        const double low = _look(left + step, bottom), high = _look(left + step, bottom + size);
        const double first = _look(left, bottom + step), last = _look(left + size, bottom + step);
        _find(left, bottom, step, {c[0], low, first, middle});
        _find(left + step, bottom, step, {low, c[1], middle, last});
        _find(left, bottom + step, step, {first, middle, c[2], high});
        _find(left + step, bottom + step, step, {middle, last, high, c[3]});
    }

    static double _offset(int i) { return 0.25 + 0.5 * i; }

    const Frame& _frame;
    const Scene& _scene;
    const GfRect2i _all;
    const std::vector<float>& _depth;
    const int _imageWidth;
    GfMatrix4d _clipToWorld;
    double _near, _far;
    int _row = 0;
    std::vector<char> _known;  // of the squares
    std::vector<float> _blurs;
};

}  // namespace

bool hasBlur(const Frame& frame)
{
    return frame.settings.depthOfField && frame.projection[3][3] == 0.0 && frame.lens.radius > 0.0 &&
           frame.lens.focus > 0.0;
}

double blurAt(const Frame& frame, double distance)
{
    // A thin lens. A ray from its edge to the point in focus is this far from the one through its center there.
    return frame.lens.radius / pixelSize(frame) * std::abs(1.0 / std::max(distance, 1e-30) - 1.0 / frame.lens.focus);
}

bool blurLines(const Frame& frame, const Scene* scene, const std::function<bool()>& cancelled, Image* image)
{
    const GfRect2i all = frame.window.GetIntersection(GfRect2i(GfVec2i(0), image->width, image->height));
    if (all.IsEmpty() || !hasBlur(frame))
        return true;
    const int width = all.GetWidth(), height = all.GetHeight();
    const auto pixelAt = [&](int x, int y) {
        return size_t(y + all.GetMinY()) * size_t(image->width) + size_t(x + all.GetMinX());
    };
    const double most = std::max(kMostOfHeight * frame.window.GetHeight(), 1.0);

    // The pixels to spread, row by row, the widest of a row first.
    const std::vector<float> depth = spreadDepth(*image, all);
    const Distances distances(frame);
    std::vector<std::vector<Source>> rows(static_cast<size_t>(height));
    WorkParallelForN(size_t(height), [&](size_t begin, size_t end) {
        for (size_t y = begin; y < end; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                const size_t pixel = pixelAt(x, int(y));
                const float* const color = &image->color[4 * pixel];
                if (!(color[3] > 0.0f))
                    continue;
                const double distance = distances.at(double(depth[pixel]));
                const int radius = int(std::lround(std::min(blurAt(frame, distance), most) * kSteps));
                rows[y].push_back({{color[0], color[1], color[2], color[3]},
                                   x,
                                   radius,
                                   layerOf(radius, distance < frame.lens.focus)});
            }
            std::stable_sort(rows[y].begin(), rows[y].end(),
                             [](const Source& a, const Source& b) { return a.radius > b.radius; });
        }
    });
    int widest = 0;
    std::vector<char> isUsed(kLayers, 0);
    for (const std::vector<Source>& row : rows)
    {
        widest = std::max(widest, row.empty() ? 0 : row.front().radius);
        for (const Source& source : row)
            isUsed[size_t(source.layer)] = 1;
    }
    if (widest == 0)
        return true;
    std::vector<Disc> discs(size_t(widest) + 1);
    WorkParallelForN(discs.size(), [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i)
            discs[i] = makeDisc(double(i) / kSteps);
    });
    const int reach = int(discs.back().halves.size()) - 1;

    // Each row of the new picture gathers from the rows around it, so nothing depends on the order of the tasks.
    std::atomic<bool> isStopped{false};
    WorkParallelForN(
        size_t(height + kTile - 1) / kTile,
        [&](size_t begin, size_t end) {
            std::optional<Surfaces> surfaces;
            if (scene)
                surfaces.emplace(frame, *scene, all, depth, image->width);
            std::vector<Row> sums;
            for (int layer = 0; layer < kLayers; ++layer)
                sums.emplace_back(isUsed[size_t(layer)] ? width : 0);
            std::vector<float> line(size_t(width) * 4);
            for (size_t y = begin * kTile; y < std::min(end * kTile, size_t(height)); ++y)
            {
                if (surfaces && y % kTile == 0)
                    surfaces->begin(int(y));
                if (isStopped || (cancelled && cancelled()))
                {
                    isStopped = true;
                    return;
                }
                for (int from = int(y) - reach; from <= int(y) + reach; ++from)
                {
                    const int row = from < 0 ? -1 - from : from >= height ? 2 * height - 1 - from : from;
                    if (row < 0 || row >= height)
                        continue;
                    const size_t away = size_t(std::abs(from - int(y)));
                    for (const Source& source : rows[size_t(row)])
                    {
                        const Disc& disc = discs[size_t(source.radius)];
                        if (away >= disc.halves.size())
                            break;
                        const double center = source.column + 0.5, half = double(disc.halves[away]);
                        sums[size_t(source.layer)].add(center - half, center + half, source.color, double(disc.share));
                    }
                }

                // From the front to the back. Parts of one line can be in two layers, so what is in front does not
                // hide a share of all that is behind it: that only gets the room that is left.
                std::fill(line.begin(), line.end(), 0.0f);
                for (int layer = 0; layer < kLayers; ++layer)
                {
                    Row& row = sums[size_t(layer)];
                    if (row.isEmpty)
                        continue;
                    const bool isCut = surfaces && layer > kSharpLayer;
                    row.drain([&](int x, const double* sum) {
                        float* const color = &line[size_t(x) * 4];
                        double part = 1.0;
                        if (isCut)
                        {
                            const float* const blur = surfaces->at(x, int(y));
                            // One that is as blurred as the line is what the line is on, or is behind it.
                            part = 0.0;
                            for (int i = 0; i < Surfaces::kPlaces; ++i)
                                part += std::min(double(blur[i]) / leastRadius(layer), 1.0) / Surfaces::kPlaces;
                        }
                        const double covers = part * std::min(sum[3], 1.0);
                        const double takes = std::min(covers, 1.0 - double(color[3])) / sum[3];
                        if (!(takes > 0.0))
                            return;
                        for (int i = 0; i < 4; ++i)
                            color[i] += float(std::max(takes * sum[i], 0.0));
                    });
                }
                for (int x = 0; x < width; ++x)
                    line[size_t(x) * 4 + 3] = std::min(line[size_t(x) * 4 + 3], 1.0f);
                std::copy(line.begin(), line.end(), image->color.begin() + std::ptrdiff_t(4 * pixelAt(0, int(y))));
            }
        },
        1);
    return !isStopped;
}

}  // namespace usdcc_npr
