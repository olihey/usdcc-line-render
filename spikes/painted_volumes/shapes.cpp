#include "shapes.h"

#include <pxr/base/work/loops.h>

#include <unordered_map>

using namespace pxr;

Field blur(const Field& field, double sigma)
{
    if (sigma <= 0.0)
        return field;
    const int reach = std::max(1, int(std::ceil(3.0 * sigma)));
    std::vector<float> weights(size_t(reach) + 1);
    float sum = 0.0f;
    for (int i = 0; i <= reach; ++i)
    {
        weights[size_t(i)] = float(std::exp(-0.5 * i * i / (sigma * sigma)));
        sum += (i == 0 ? 1.0f : 2.0f) * weights[size_t(i)];
    }
    for (float& weight : weights)
        weight /= sum;
    Field across(field.width, field.height), out(field.width, field.height);
    WorkParallelForN(size_t(field.height), [&](size_t begin, size_t end) {
        for (size_t y = begin; y < end; ++y)
            for (int x = 0; x < field.width; ++x)
            {
                float value = weights[0] * field.at(x, int(y));
                for (int i = 1; i <= reach; ++i)
                    value += weights[size_t(i)] * (field.at(x - i, int(y)) + field.at(x + i, int(y)));
                across.set(x, int(y)) = value;
            }
    });
    WorkParallelForN(size_t(field.height), [&](size_t begin, size_t end) {
        for (size_t y = begin; y < end; ++y)
            for (int x = 0; x < field.width; ++x)
            {
                float value = weights[0] * across.at(x, int(y));
                for (int i = 1; i <= reach; ++i)
                    value += weights[size_t(i)] * (across.at(x, int(y) - i) + across.at(x, int(y) + i));
                out.set(x, int(y)) = value;
            }
    });
    return out;
}

std::vector<Loop> borders(const Field& field, float level, double leastArea, float spacing)
{
    // Squares between the middles of four pixels, with a row of pixels below the level around the picture. A border
    // crosses the sides of a square, and each crossing has a number: twice that of the pixel at the side's lower or
    // left end, plus 1 for a side that goes up.
    const int w = field.width + 2, h = field.height + 2;
    const auto value = [&](int x, int y) {
        return x < 1 || y < 1 || x > field.width || y > field.height ? -1e30f : field.at(x - 1, y - 1) - level;
    };
    const auto crossing = [&](int x, int y, bool up) { return 2 * (y * w + x) + (up ? 1 : 0); };
    std::unordered_map<int, GfVec2f> places;
    std::unordered_map<int, int> next[2];
    const auto join = [&](int a, int b) {
        for (const auto& [from, to] : {std::pair<int, int>{a, b}, std::pair<int, int>{b, a}})
            (next[0].count(from) ? next[1] : next[0])[from] = to;
    };
    for (int y = 0; y + 1 < h; ++y)
        for (int x = 0; x + 1 < w; ++x)
        {
            const float v[4] = {value(x, y), value(x + 1, y), value(x + 1, y + 1), value(x, y + 1)};
            const int inside = (v[0] >= 0.0f ? 1 : 0) | (v[1] >= 0.0f ? 2 : 0) | (v[2] >= 0.0f ? 4 : 0) | (v[3] >= 0.0f ? 8 : 0);
            if (inside == 0 || inside == 15)
                continue;
            // The sides: bottom, right, top, left.
            const int ids[4] = {crossing(x, y, false), crossing(x + 1, y, true), crossing(x, y + 1, false), crossing(x, y, true)};
            const auto place = [&](int side) {
                const int a = side, b = (side + 1) % 4;
                // A value beyond the picture is not a number to measure with: the border is at the picture's edge.
                const float t = v[a] < -1e29f || v[b] < -1e29f ? 0.5f : v[a] / (v[a] - v[b]);
                const GfVec2f corners[4] = {GfVec2f(float(x), float(y)), GfVec2f(float(x + 1), float(y)),
                                            GfVec2f(float(x + 1), float(y + 1)), GfVec2f(float(x), float(y + 1))};
                // Pixel (0, 0) of the field is square (1, 1) here, and its middle is at (0.5, 0.5).
                places[ids[side]] = corners[a] + (corners[b] - corners[a]) * t - GfVec2f(0.5f);
            };
            bool crossed[4];
            for (int side = 0; side < 4; ++side)
                if ((crossed[side] = (v[side] >= 0.0f) != (v[(side + 1) % 4] >= 0.0f)))
                    place(side);
            if (inside == 5 || inside == 10)
            {
                // Two corners across from each other: joined if the middle is inside, too.
                const bool middle = v[0] + v[1] + v[2] + v[3] >= 0.0f;
                const bool firstWithBottom = (inside == 5) != middle;
                join(ids[0], ids[firstWithBottom ? 3 : 1]);
                join(ids[2], ids[firstWithBottom ? 1 : 3]);
                continue;
            }
            int ends[2], count = 0;
            for (int side = 0; side < 4; ++side)
                if (crossed[side])
                    ends[count++] = ids[side];
            join(ends[0], ends[1]);
        }

    std::vector<Loop> loops;
    std::unordered_map<int, char> used;
    for (const auto& [start, unused] : next[0])
    {
        if (used.count(start))
            continue;
        std::vector<GfVec2f> raw;
        int before = -1, here = start;
        while (!used.count(here))
        {
            used[here] = 1;
            raw.push_back(places[here]);
            const int a = next[0][here];
            const auto other = next[1].find(here);
            const int b = other == next[1].end() ? a : other->second;
            const int to = a != before ? a : b;
            before = here;
            here = to;
        }
        if (raw.size() < 3)
            continue;
        double area = 0.0, length = 0.0;
        for (size_t i = 0; i < raw.size(); ++i)
        {
            const GfVec2f& p = raw[i], & q = raw[(i + 1) % raw.size()];
            area += double(p[0]) * double(q[1]) - double(q[0]) * double(p[1]);
            length += double((q - p).GetLength());
        }
        if (std::abs(0.5 * area) < leastArea)
            continue;
        // The steps of the squares, smoothed away: each point goes to the mean of itself and its neighbours.
        for (int pass = 0; pass < 2; ++pass)
        {
            std::vector<GfVec2f> smooth(raw.size());
            for (size_t i = 0; i < raw.size(); ++i)
                smooth[i] = 0.25f * raw[(i + raw.size() - 1) % raw.size()] + 0.5f * raw[i] + 0.25f * raw[(i + 1) % raw.size()];
            raw.swap(smooth);
        }
        // Points at even distances.
        const int pieces = std::max(3, int(std::lround(length / double(spacing))));
        const double each = length / pieces;
        Loop loop;
        double walked = 0.0, wanted = 0.0;
        for (size_t i = 0; i < raw.size() && int(loop.points.size()) < pieces; ++i)
        {
            const GfVec2f& p = raw[i], & q = raw[(i + 1) % raw.size()];
            const double piece = double((q - p).GetLength());
            while (wanted <= walked + piece && int(loop.points.size()) < pieces)
            {
                loop.points.push_back(p + (q - p) * float(piece > 0.0 ? (wanted - walked) / piece : 0.0));
                wanted += each;
            }
            walked += piece;
        }
        loops.push_back(std::move(loop));
    }
    // The longest first: the same order in every run.
    std::sort(loops.begin(), loops.end(), [](const Loop& a, const Loop& b) {
        return a.points.size() != b.points.size() ? a.points.size() > b.points.size()
                                                  : a.points[0][0] != b.points[0][0] ? a.points[0][0] < b.points[0][0]
                                                                                     : a.points[0][1] < b.points[0][1];
    });
    return loops;
}

namespace {

// Felzenszwalb and Huttenlocher's squared distances along one row of numbers.
void distances(const std::vector<float>& f, int n, std::vector<float>* d, std::vector<int>* v, std::vector<float>* z)
{
    int k = 0;
    (*v)[0] = 0;
    (*z)[0] = -1e30f;
    (*z)[1] = 1e30f;
    const auto meet = [&](int q, int p) {
        return ((f[size_t(q)] + float(q) * float(q)) - (f[size_t(p)] + float(p) * float(p))) / (2.0f * float(q - p));
    };
    for (int q = 1; q < n; ++q)
    {
        float s = meet(q, (*v)[size_t(k)]);
        while (s <= (*z)[size_t(k)])
        {
            --k;
            s = meet(q, (*v)[size_t(k)]);
        }
        ++k;
        (*v)[size_t(k)] = q;
        (*z)[size_t(k)] = s;
        (*z)[size_t(k) + 1] = 1e30f;
    }
    k = 0;
    for (int q = 0; q < n; ++q)
    {
        while ((*z)[size_t(k) + 1] < float(q))
            ++k;
        const int p = (*v)[size_t(k)];
        (*d)[size_t(q)] = float(q - p) * float(q - p) + f[size_t(p)];
    }
}

}  // namespace

Field depthInside(const Field& field, float level)
{
    // With a row of pixels around the picture that are not inside.
    const int w = field.width + 2, h = field.height + 2;
    const float far = 1e12f;
    std::vector<float> squared(size_t(w) * size_t(h), 0.0f);
    for (int y = 0; y < field.height; ++y)
        for (int x = 0; x < field.width; ++x)
            if (field.at(x, y) >= level)
                squared[size_t(y + 1) * size_t(w) + size_t(x + 1)] = far;
    const size_t longest = size_t(std::max(w, h));
    std::vector<float> f(longest), d(longest), z(longest + 1);
    std::vector<int> v(longest);
    for (int x = 0; x < w; ++x)
    {
        for (int y = 0; y < h; ++y)
            f[size_t(y)] = squared[size_t(y) * size_t(w) + size_t(x)];
        distances(f, h, &d, &v, &z);
        for (int y = 0; y < h; ++y)
            squared[size_t(y) * size_t(w) + size_t(x)] = d[size_t(y)];
    }
    Field out(field.width, field.height);
    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
            f[size_t(x)] = squared[size_t(y) * size_t(w) + size_t(x)];
        distances(f, w, &d, &v, &z);
        if (y >= 1 && y <= field.height)
            for (int x = 1; x <= field.width; ++x)
                // The border is half a pixel before the first pixel that is not inside.
                out.set(x - 1, y - 1) = std::max(0.0f, std::sqrt(d[size_t(x)]) - 0.5f);
    }
    return out;
}
