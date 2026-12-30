#include "core/weight.h"

#include <algorithm>
#include <cmath>

using namespace pxr;

namespace usdcc_npr {

namespace {

// How many times its width a line may get at most by being near.
constexpr double kNearest = 2.0;
// The radius of a surface at which its outline has half of what the shape can do to it, in widths of the line.
constexpr double kHalfRadius = 8.0;
// The shape is the mean over so many widths of the line to either side, and at least so many pixels: triangles
// follow a surface in steps.
constexpr double kReachWidths = 6.0, kReach = 12.0;
// Changes of the width that are not worth a point, as a part of it.
constexpr double kSameWidth = 0.01;
constexpr int kMostPoints = 64;  // in one piece, for its distance from the camera

double shapeWeight(const LineStyle& style, const Turn& turn)
{
    const double strength = style.shapeWeight;
    if (turn.radius <= 0.0f)
        return strength > 0.0 ? 1.0 - strength * (1.0 - double(turn.sharpness)) : 1.0;
    const double gentle = double(turn.radius) / (double(turn.radius) + kHalfRadius * std::max(style.width, 1e-3f));
    return strength > 0.0 ? 1.0 - strength * gentle : 1.0 + strength * (1.0 - gentle);
}

// The mean of a value that each piece of a line has, over a reach to both sides.
class Smooth
{
public:
    Smooth(const LineStyle& style, const std::vector<StrokePoint>& points, bool isClosed)
        : _points(points), _isClosed(isClosed), _length(points.back().distance),
          _reach(std::max(kReachWidths * style.width, kReach))
    {
        _sums.push_back(0.0);
        for (size_t i = 0; i + 1 < points.size(); ++i)
        {
            _values.push_back(shapeWeight(style, points[i].turn));
            _sums.push_back(_sums.back() + _values[i] * (double(points[i + 1].distance) - points[i].distance));
        }
        const auto [low, high] = std::minmax_element(_values.begin(), _values.end());
        _isEven = *high - *low < kSameWidth;
    }

    double reach() const { return _reach; }
    bool isEven() const { return _isEven; }

    double at(double distance) const
    {
        double from = distance - _reach, to = distance + _reach;
        if (_isEven || (_isClosed && to - from >= _length))
            return _sums.back() / _length;
        if (!_isClosed)
        {
            from = std::max(from, 0.0);
            to = std::min(to, _length);
        }
        return (_sumTo(to) - _sumTo(from)) / (to - from);
    }

private:
    double _sumTo(double distance) const
    {
        // A closed line goes on where it began.
        const double rounds = _isClosed ? std::floor(distance / _length) : 0.0;
        distance = std::clamp(distance - rounds * _length, 0.0, _length);
        const auto next = std::upper_bound(_points.begin() + 1, _points.end() - 1, distance,
                                           [](double d, const StrokePoint& p) { return d < double(p.distance); });
        const size_t i = size_t(next - _points.begin()) - 1;
        return rounds * _sums.back() + _sums[i] + _values[i] * (distance - _points[i].distance);
    }

    const std::vector<StrokePoint>& _points;
    const bool _isClosed;
    const double _length, _reach;
    std::vector<double> _values, _sums;
    bool _isEven;
};

}  // namespace

void weighLine(const LineStyle& style, double middle, bool isClosed, std::vector<StrokePoint>* points)
{
    for (StrokePoint& point : *points)
        point.width = style.width * point.part;
    if (points->size() < 2 || !(points->back().distance > 0.0f))
        return;

    if (style.shapeWeight != 0.0f)
    {
        const std::vector<StrokePoint> line = std::move(*points);
        const Smooth smooth(style, line, isClosed);
        points->clear();
        const auto add = [&](StrokePoint point) {
            point.width = float(style.width * smooth.at(point.distance)) * point.part;
            points->push_back(point);
        };
        for (size_t i = 0; i + 1 < line.size(); ++i)
        {
            const double length = double(line[i + 1].distance) - line[i].distance;
            const int count = smooth.isEven() ? 1 : std::max(int(std::ceil(2.0 * length / smooth.reach())), 1);
            for (int k = 0; k < count; ++k)
                add(k == 0 ? line[i] : mix(line[i], line[i + 1], double(k) / count));
        }
        add(line.back());
    }

    const double full = style.fullDistance > 0.0f ? double(style.fullDistance) : middle;
    if (style.distanceWeight > 0.0f && middle > 0.0)
    {
        const std::vector<StrokePoint> line = std::move(*points);
        points->clear();
        const auto add = [&](StrokePoint point) {
            // The last number of a place is 1 over the distance.
            const double nearness = std::max(full * point.place[3], 0.0);
            point.width *= float(std::min(std::pow(nearness, double(style.distanceWeight)), kNearest));
            points->push_back(point);
        };
        for (size_t i = 0; i + 1 < line.size(); ++i)
        {
            const double a = std::max(line[i].place[3], 1e-30), b = std::max(line[i + 1].place[3], 1e-30);
            const double times = std::log2(std::max(a, b) / std::min(a, b));
            const int count = std::clamp(int(std::ceil(4.0 * times - 0.1)), 1, kMostPoints);
            for (int k = 0; k < count; ++k)
                add(k == 0 ? line[i] : mix(line[i], line[i + 1], double(k) / count));
        }
        add(line.back());
    }
}

}  // namespace usdcc_npr
