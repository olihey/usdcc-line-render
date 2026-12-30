#include "core/volumeForms.h"

#include "core/noise.h"
#include "core/volumeMarks.h"

#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

// How far a torn border strays, a lobe gets out, a spike and a tongue: multiples of the size, for an amount of 1.
constexpr float kTorn = 1.0f, kLobe = 0.45f, kSpike = 1.1f, kTongue = 3.6f;
// The places of lobes and spikes, for their size.
constexpr float kLobeCell = 0.62f, kSpikeCell = 0.55f, kTongueCell = 0.75f;
// By how much the corner of a facet is off its place in the grid, as a part of that.
constexpr float kStray = 0.3f;
// How far beside a facet its neighbors matter, in pixels.
constexpr float kNear = 8.0f;

// How far inside a shape each pixel is, and below 0 how far outside, without the steps of the pixels.
Field distanceTo(const Field& shape)
{
    Field beyond = shape;
    for (float& value : beyond.values)
        value = value > 0.0f ? -1.0f : 1.0f;
    Field in = depthInside(shape, 1e-6f);
    const Field out = depthInside(beyond, 0.0f);
    for (size_t i = 0; i < in.values.size(); ++i)
        in.values[i] -= out.values[i];
    return blur(in, 1.0);
}

// One number for a pixel, the largest that something has for it.
template <class ValueAt>
void lay(Field* field, const GfVec2f& low, const GfVec2f& high, ValueAt&& valueAt)
{
    const int left = std::max(int(std::floor(low[0])), 0), right = std::min(int(std::ceil(high[0])), field->width - 1);
    const int bottom = std::max(int(std::floor(low[1])), 0), top = std::min(int(std::ceil(high[1])), field->height - 1);
    for (int y = bottom; y <= top; ++y)
        for (int x = left; x <= right; ++x)
        {
            float& value = field->set(x, y);
            value = std::max(value, valueAt(GfVec2f(float(x) + 0.5f, float(y) + 0.5f)));
        }
}

}  // namespace

float reachOf(const EdgeLook& look)
{
    const float amount = std::clamp(look.amount, 0.0f, 1.0f);
    switch (look.edge)
    {
    case VolumeLook::Edge::kSmooth: return 0.0f;
    case VolumeLook::Edge::kBroken: return kTorn * look.size * amount;
    case VolumeLook::Edge::kScalloped: return kLobe * look.size * amount;
    case VolumeLook::Edge::kJagged: return kSpike * look.size * amount;
    case VolumeLook::Edge::kTongues: return kTongue * look.size * amount;
    }
    return 0.0f;
}

Field withEdge(const Field& shape, const EdgeLook& look, const std::function<GfVec2f(const GfVec2f&)>& wayAt)
{
    const float amount = std::clamp(look.amount, 0.0f, 1.0f), size = std::max(look.size, 2.0f);
    if (look.edge == VolumeLook::Edge::kSmooth || amount <= 0.0f ||
        std::none_of(shape.values.begin(), shape.values.end(), [](float x) { return x > 0.0f; }))
        return shape;
    const Field distance = distanceTo(shape);
    Field out = distance;
    if (look.edge == VolumeLook::Edge::kBroken)
    {
        const double cell = 0.8 * double(size);
        WorkParallelForN(size_t(out.height), [&](size_t begin, size_t end) {
            for (int y = int(begin); y < int(end); ++y)
                for (int x = 0; x < out.width; ++x)
                {
                    float& value = out.set(x, y);
                    if (std::abs(value) > kTorn * size * amount)
                        continue;
                    const GfVec3d p((double(x) + 0.5 - double(look.anchor[0])) / cell,
                                    (double(y) + 0.5 - double(look.anchor[1])) / cell, 0.5);
                    const double rough = noise(p, 71u) + 0.6 * noise(p * 2.7, 72u) + 0.35 * noise(p * 6.1, 73u);
                    value += kTorn * size * amount * float(std::clamp(1.8 * rough, -1.0, 1.0));
                }
        });
        return out;
    }

    // Where lobes and spikes are: each place of a grid moves onto the border, or a little inside it, along the shortest
    // way. The farther that is the smaller they are, so they grow and go while the border moves over the grid.
    const Field calm = blur(distance, 0.22 * double(size));
    const bool isLobe = look.edge == VolumeLook::Edge::kScalloped, isTongue = look.edge == VolumeLook::Edge::kTongues;
    const float cell = (isLobe ? kLobeCell : isTongue ? kTongueCell : kSpikeCell) * size, radius = 0.5f * size;
    const float wanted = isLobe ? radius : 0.12f * size;
    const float apart = std::max(0.1f * size, 1.0f), reach = reachOf(look) + size;
    const auto cellOf = [&](float x, int axis) { return int(std::floor((x - look.anchor[axis]) / cell)); };
    for (int row = cellOf(-reach, 1); row <= cellOf(float(out.height) + reach, 1); ++row)
        for (int column = cellOf(-reach, 0); column <= cellOf(float(out.width) + reach, 0); ++column)
        {
            const auto random = [&](uint32_t key) { return float(unitOf(uint32_t(column), uint32_t(row), key)); };
            const GfVec2f start = look.anchor + GfVec2f(float(column) + random(61u), float(row) + random(62u)) * cell;
            const float off = calm.sample(start) - wanted;
            const float weight = 1.0f - smoothly(0.35f * cell, 0.95f * cell, std::abs(off));
            if (weight <= 0.0f)
                continue;
            const GfVec2f x(apart, 0.0f), y(0.0f, apart);
            GfVec2f outward(calm.sample(start - x) - calm.sample(start + x), calm.sample(start - y) - calm.sample(start + y));
            if (outward.GetLength() < 1e-4f)
                continue;
            outward.Normalize();
            const GfVec2f at = start + outward * off;
            if (isLobe)
            {
                const float r = radius * (0.8f + 0.4f * random(63u)) + (kLobe * size * amount) * weight -
                                radius * 0.35f * (1.0f - weight);
                lay(&out, at - GfVec2f(r + 2.0f), at + GfVec2f(r + 2.0f),
                    [&](const GfVec2f& p) { return r - (p - at).GetLength(); });
                continue;
            }
            GfVec2f way = outward;
            float length = kSpike * size * amount * weight * (0.55f + 0.45f * random(64u));
            if (isTongue)
            {
                // They go up, and there are none at the lower side.
                const GfVec2f up = wayAt(at);
                const float rises = smoothly(-0.35f, 0.45f, GfDot(outward, up));
                if (rises <= 0.0f)
                    continue;
                way = (up + outward * 0.45f).GetNormalized();
                length = kTongue * size * amount * weight * rises * (0.35f + 0.65f * random(64u));
            }
            if (length < 1.0f)
                continue;
            const GfVec2f side(-way[1], way[0]);
            const float base = (isTongue ? 0.5f : 0.36f) * size * (0.4f + 0.6f * weight);
            const float curl = isTongue ? (random(65u) - 0.5f) * 0.7f * length : 0.0f;
            const float slant = 1.0f / std::sqrt(1.0f + base * base / (length * length));
            const float around = length + base + std::abs(curl) + 2.0f;
            lay(&out, at - GfVec2f(around), at + GfVec2f(around), [&](const GfVec2f& p) {
                const float along = GfDot(p - at, way), t = along / length;
                const float across = std::abs(GfDot(p - at, side) - (t > 0.0f ? curl * t * t : 0.0f));
                if (t <= 0.0f)
                    return (base - std::hypot(along, across)) * slant;
                // A tongue is full below and thin at its tip, a spike has straight sides.
                const float half = t >= 1.0f ? -along + length : base * (isTongue ? (1.0f - t) * (1.0f + 0.8f * t) : 1.0f - t);
                return (half - across) * slant;
            });
        }
    return out;
}

Facets::Facets(int width, int height, float size, const GfVec2f& anchor) : _width(width), _height(height)
{
    const float cell = std::max(size, 4.0f);
    const int left = int(std::floor(-anchor[0] / cell)) - 1, below = int(std::floor(-anchor[1] / cell)) - 1;
    const int columns = int(std::ceil((float(width) - anchor[0]) / cell)) + 2 - left;
    const int rows = int(std::ceil((float(height) - anchor[1]) / cell)) + 2 - below;
    for (int row = 0; row < rows; ++row)
        for (int column = 0; column < columns; ++column)
        {
            const uint32_t x = uint32_t(left + column), y = uint32_t(below + row);
            const GfVec2f stray(float(2.0 * unitOf(x, y, 81u) - 1.0), float(2.0 * unitOf(x, y, 82u) - 1.0));
            _corners.push_back(anchor + (GfVec2f(float(left + column), float(below + row)) + stray * kStray) * cell);
        }
    std::map<std::pair<int, int>, std::pair<int, int>> open;  // the facet of a side, and which of its sides that is
    const auto add = [&](int a, int b, int c) {
        const int own = int(_facets.size());
        _facets.push_back({{a, b, c}, {-1, -1, -1}});
        for (int i = 0; i < 3; ++i)
        {
            const int from = _facets[size_t(own)].corners[i], to = _facets[size_t(own)].corners[(i + 1) % 3];
            const auto [found, isNew] = open.emplace(std::minmax(from, to), std::make_pair(own, i));
            if (isNew)
                continue;
            _facets[size_t(own)].beside[i] = found->second.first;
            _facets[size_t(found->second.first)].beside[found->second.second] = own;
        }
    };
    for (int row = 0; row + 1 < rows; ++row)
        for (int column = 0; column + 1 < columns; ++column)
        {
            const int a = row * columns + column, b = a + 1, c = a + columns, d = c + 1;
            if (unitOf(uint32_t(left + column), uint32_t(below + row), 83u) < 0.5)
            {
                add(a, b, d);
                add(a, d, c);
            }
            else
            {
                add(a, b, c);
                add(b, d, c);
            }
        }
    _facetOf.assign(size_t(width) * size_t(height), -1);
    for (size_t i = 0; i < _facets.size(); ++i)
    {
        const GfVec2f p[3] = {_corners[size_t(_facets[i].corners[0])], _corners[size_t(_facets[i].corners[1])],
                              _corners[size_t(_facets[i].corners[2])]};
        const int low = std::max(int(std::floor(std::min({p[0][1], p[1][1], p[2][1]}))), 0);
        const int high = std::min(int(std::ceil(std::max({p[0][1], p[1][1], p[2][1]}))), height - 1);
        const int first = std::max(int(std::floor(std::min({p[0][0], p[1][0], p[2][0]}))), 0);
        const int last = std::min(int(std::ceil(std::max({p[0][0], p[1][0], p[2][0]}))), width - 1);
        for (int y = low; y <= high; ++y)
            for (int x = first; x <= last; ++x)
            {
                const GfVec2f at(float(x) + 0.5f, float(y) + 0.5f);
                bool isIn = true;
                for (int k = 0; k < 3 && isIn; ++k)
                {
                    const GfVec2f way = p[(k + 1) % 3] - p[k], to = at - p[k];
                    isIn = way[0] * to[1] - way[1] * to[0] >= -1e-3f;
                }
                if (isIn)
                    _facetOf[size_t(y) * size_t(width) + size_t(x)] = int(i);
            }
    }
}

Field Facets::flattened(const Field& field) const
{
    std::vector<float> at(_corners.size());
    for (size_t i = 0; i < at.size(); ++i)
        at[i] = field.sample(_corners[i]);
    Field out(_width, _height);
    WorkParallelForN(size_t(_height), [&](size_t begin, size_t end) {
        for (size_t i = begin * size_t(_width); i < end * size_t(_width); ++i)
        {
            if (_facetOf[i] < 0)
                continue;
            const Facet& facet = _facets[size_t(_facetOf[i])];
            const GfVec2f a = _corners[size_t(facet.corners[0])], u = _corners[size_t(facet.corners[1])] - a,
                          v = _corners[size_t(facet.corners[2])] - a;
            const GfVec2f p = GfVec2f(float(i % size_t(_width)) + 0.5f, float(i / size_t(_width)) + 0.5f) - a;
            const float area = u[0] * v[1] - u[1] * v[0];
            const float s = (p[0] * v[1] - p[1] * v[0]) / area, t = (u[0] * p[1] - u[1] * p[0]) / area;
            const float first = at[size_t(facet.corners[0])];
            out.values[i] = first + s * (at[size_t(facet.corners[1])] - first) + t * (at[size_t(facet.corners[2])] - first);
        }
    });
    return out;
}

std::vector<float> Facets::meansOf(const Field& field) const
{
    std::vector<float> means;
    means.reserve(_facets.size());
    for (const Facet& facet : _facets)
    {
        float sum = 0.0f;
        for (const int corner : facet.corners)
            sum += field.sample(_corners[size_t(corner)]);
        means.push_back(sum / 3.0f);
    }
    return means;
}

std::vector<GfVec3f> Facets::normalsOf(const Field& height) const
{
    std::vector<GfVec3f> normals;
    normals.reserve(_facets.size());
    for (const Facet& facet : _facets)
    {
        GfVec3f p[3];
        for (int i = 0; i < 3; ++i)
        {
            const GfVec2f& corner = _corners[size_t(facet.corners[i])];
            p[i] = GfVec3f(corner[0], corner[1], height.sample(corner));
        }
        normals.push_back(GfCross(p[1] - p[0], p[2] - p[0]).GetNormalized());
    }
    return normals;
}

Field Facets::spread(const std::vector<float>& numbers) const
{
    Field out(_width, _height);
    for (size_t i = 0; i < out.values.size(); ++i)
        if (_facetOf[i] >= 0)
            out.values[i] = numbers[size_t(_facetOf[i])];
    return out;
}

Field Facets::above(const std::vector<float>& numbers, float level) const
{
    Field out(_width, _height, -kNear);
    WorkParallelForN(size_t(_height), [&](size_t begin, size_t end) {
        for (size_t i = begin * size_t(_width); i < end * size_t(_width); ++i)
        {
            if (_facetOf[i] < 0)
                continue;
            const Facet& facet = _facets[size_t(_facetOf[i])];
            const bool isAbove = numbers[size_t(_facetOf[i])] > level;
            const GfVec2f p(float(i % size_t(_width)) + 0.5f, float(i / size_t(_width)) + 0.5f);
            float nearest = kNear;
            for (int k = 0; k < 3; ++k)
            {
                if (facet.beside[k] < 0 || (numbers[size_t(facet.beside[k])] > level) == isAbove)
                    continue;
                const GfVec2f &a = _corners[size_t(facet.corners[k])], &b = _corners[size_t(facet.corners[(k + 1) % 3])];
                const GfVec2f way = (b - a).GetNormalized(), to = p - a;
                nearest = std::min(nearest, std::abs(way[0] * to[1] - way[1] * to[0]));
            }
            out.values[i] = isAbove ? nearest : -nearest;
        }
    });
    return out;
}

}  // namespace usdcc_npr
