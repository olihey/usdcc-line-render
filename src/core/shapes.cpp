#include "core/shapes.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cstring>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Lower than any number of a field, for what is beyond the picture.
constexpr float kBeyond = -1e30f;

// The squares of the distances along one row, by the method of Felzenszwalb and Huttenlocher: `from` has what is to
// be added for each place, 0 where the distance is to be measured from. The other two are room to work in.
void findDistances(const std::vector<float>& from, int count, std::vector<float>* squares, std::vector<int>* lowest,
                   std::vector<float>* starts)
{
    const auto meet = [&](int q, int p) {
        return ((from[size_t(q)] + float(q) * float(q)) - (from[size_t(p)] + float(p) * float(p))) / (2.0f * float(q - p));
    };
    int last = 0;
    (*lowest)[0] = 0;
    (*starts)[0] = -1e30f;
    (*starts)[1] = 1e30f;
    for (int q = 1; q < count; ++q)
    {
        float start = meet(q, (*lowest)[size_t(last)]);
        while (last > 0 && start <= (*starts)[size_t(last)])
        {
            --last;
            start = meet(q, (*lowest)[size_t(last)]);
        }
        ++last;
        (*lowest)[size_t(last)] = q;
        (*starts)[size_t(last)] = start;
        (*starts)[size_t(last) + 1] = 1e30f;
    }
    int here = 0;
    for (int q = 0; q < count; ++q)
    {
        while ((*starts)[size_t(here) + 1] < float(q))
            ++here;
        const int p = (*lowest)[size_t(here)];
        (*squares)[size_t(q)] = float(q - p) * float(q - p) + from[size_t(p)];
    }
}

// Each point goes to the mean of itself and its neighbours, which takes away the steps of the pixels.
void smooth(Border* border)
{
    const size_t count = border->size();
    Border out(count);
    for (size_t i = 0; i < count; ++i)
        out[i] = 0.25f * (*border)[(i + count - 1) % count] + 0.5f * (*border)[i] + 0.25f * (*border)[(i + 1) % count];
    border->swap(out);
}

// The same border with points at even distances.
Border spaceEvenly(const Border& border, float spacing)
{
    const auto piece = [&](size_t i) { return border[(i + 1) % border.size()] - border[i]; };
    double length = 0.0;
    for (size_t i = 0; i < border.size(); ++i)
        length += double(piece(i).GetLength());
    const size_t count = size_t(std::max(3L, std::lround(length / double(spacing))));
    const double each = length / double(count);
    Border out;
    out.reserve(count);
    double walked = 0.0;
    for (size_t i = 0; i < border.size(); ++i)
    {
        const double along = double(piece(i).GetLength());
        for (; out.size() < count && double(out.size()) * each <= walked + along; )
            out.push_back(border[i] +
                          piece(i) * float(along > 0.0 ? (double(out.size()) * each - walked) / along : 0.0));
        walked += along;
    }
    return out;
}

}  // namespace

Field blur(const Field& field, double sigma)
{
    if (!(sigma > 0.0) || field.values.empty())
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

    // Most of a picture has nothing in it, and nothing stays nothing: only what is near something is looked at. Pixels
    // are taken side by side, and what lies around them one distance after the other, which a compiler makes use of.
    const int width = field.width, height = field.height;
    Field across(width, height);
    std::vector<int> firsts(size_t(height), width), lasts(size_t(height), -1);  // of a row: where it has something
    WorkParallelForN(size_t(height), [&](size_t begin, size_t end) {
        std::vector<float> row(size_t(width) + 2 * size_t(reach));
        for (size_t y = begin; y < end; ++y)
        {
            const float* const from = &field.values[y * size_t(width)];
            int first = 0, last = width - 1;
            while (first < width && from[first] == 0.0f)
                ++first;
            if (first == width)
                continue;
            while (from[last] == 0.0f)
                --last;
            // Beyond the picture it goes on as at its sides.
            std::fill_n(row.begin(), reach, from[0]);
            std::copy_n(from, width, row.begin() + reach);
            std::fill_n(row.begin() + reach + width, reach, from[width - 1]);
            first = firsts[y] = std::max(first - reach, 0);
            last = lasts[y] = std::min(last + reach, width - 1);
            const float* const middle = row.data() + reach;
            float* const to = &across.values[y * size_t(width)];
            for (int x = first; x <= last; ++x)
                to[x] = weights[0] * middle[x];
            for (int i = 1; i <= reach; ++i)
            {
                const float weight = weights[size_t(i)];
                const float *const before = middle - i, *const after = middle + i;
                for (int x = first; x <= last; ++x)
                    to[x] += weight * (before[x] + after[x]);
            }
        }
    });
    const int first = *std::min_element(firsts.begin(), firsts.end());
    const int last = *std::max_element(lasts.begin(), lasts.end());
    Field out(width, height);
    WorkParallelForN(size_t(height), [&](size_t begin, size_t end) {
        for (int y = int(begin); y < int(end); ++y)
        {
            const int low = std::max(y - reach, 0), high = std::min(y + reach, height - 1);
            if (std::all_of(lasts.begin() + low, lasts.begin() + high + 1, [](int x) { return x < 0; }))
                continue;
            const auto rowAt = [&](int row) {
                return &across.values[size_t(std::clamp(row, 0, height - 1)) * size_t(width)];
            };
            const float* const middle = rowAt(y);
            float* const to = &out.values[size_t(y) * size_t(width)];
            for (int x = first; x <= last; ++x)
                to[x] = weights[0] * middle[x];
            for (int i = 1; i <= reach; ++i)
            {
                const float weight = weights[size_t(i)];
                const float *const before = rowAt(y - i), *const after = rowAt(y + i);
                for (int x = first; x <= last; ++x)
                    to[x] += weight * (before[x] + after[x]);
            }
        }
    });
    return out;
}

double areaOf(const Border& border)
{
    double twice = 0.0;
    for (size_t i = 0; i < border.size(); ++i)
    {
        const GfVec2f &p = border[i], &q = border[(i + 1) % border.size()];
        twice += double(p[0]) * double(q[1]) - double(q[0]) * double(p[1]);
    }
    return 0.5 * twice;
}

std::vector<Border> findBorders(const Field& field, float level, double leastArea, float spacing)
{
    // Squares between the middles of four pixels, with a row of pixels around the picture that are not in a shape. A
    // border crosses sides of squares. Each such crossing has a number: twice that of the pixel at the side's left or
    // lower end, plus 1 for a side that goes up.
    const int width = field.width + 2, height = field.height + 2;
    const auto value = [&](int x, int y) {
        const bool isBeyond = x < 1 || y < 1 || x > field.width || y > field.height;
        return isBeyond ? kBeyond : field.at(x - 1, y - 1) - level;
    };
    struct Crossing
    {
        GfVec2f p;
        size_t side, next;  // the number of its side, and that of the side where the border goes on
    };
    // Few rows have a border in them, and in those it is in few places.
    std::vector<std::vector<Crossing>> rows(size_t(height) - 1);
    WorkParallelForN(rows.size(), [&](size_t begin, size_t end) {
        std::vector<char> isInside[2];  // the corners of a row of squares, below and above
        const auto look = [&](int y, std::vector<char>* inside) {
            inside->assign(size_t(width), 0);
            if (y < 1 || y > field.height)
                return;
            const float* const from = &field.values[size_t(y - 1) * size_t(field.width)];
            char* const to = inside->data() + 1;
            for (int x = 0; x < field.width; ++x)
                to[x] = from[x] - level >= 0.0f;
        };
        look(int(begin), &isInside[0]);
        for (int y = int(begin); y < int(end); ++y, isInside[0].swap(isInside[1]))
        {
            look(y + 1, &isInside[1]);
            const char *const low = isInside[0].data(), *const high = isInside[1].data();
            for (int x = 0; x + 1 < width; ++x)
            {
                // Many squares at once, as long as nothing changes.
                constexpr int kMany = 32;
                while (x + kMany < width && std::memcmp(low + x, low + x + 1, kMany) == 0 &&
                       std::memcmp(low + x, high + x, kMany) == 0 && std::memcmp(high + x, high + x + 1, kMany) == 0)
                    x += kMany;
                if (x + 1 >= width)
                    break;
                const int count = low[x] + low[x + 1] + high[x] + high[x + 1];
                if (count == 0 || count == 4)
                    continue;
                // Counterclockwise. A side goes from the corner with its number to the next one.
                const float v[4] = {value(x, y), value(x + 1, y), value(x + 1, y + 1), value(x, y + 1)};
                const auto isIn = [&](int corner) { return v[corner % 4] >= 0.0f; };
                const GfVec2f corners[4] = {GfVec2f(float(x), float(y)), GfVec2f(float(x + 1), float(y)),
                                            GfVec2f(float(x + 1), float(y + 1)), GfVec2f(float(x), float(y + 1))};
                const size_t pixel = size_t(y) * size_t(width) + size_t(x);
                const size_t ids[4] = {2 * pixel, 2 * (pixel + 1) + 1, 2 * (pixel + size_t(width)), 2 * pixel + 1};
                // Two corners across from each other are one shape if the middle is in it, too.
                const bool isSaddle = count == 2 && isIn(0) == isIn(2);
                const bool isJoined = v[0] + v[1] + v[2] + v[3] >= 0.0f;
                for (int side = 0; side < 4; ++side)
                {
                    // With the shape to its left a border comes in where a side leaves the shape, and goes out where
                    // one enters it.
                    if (!isIn(side) || isIn(side + 1))
                        continue;
                    int out = (side + (isSaddle && !isJoined ? 3 : 1)) % 4;
                    while (isIn(out) || !isIn(out + 1))
                        out = (out + 1) % 4;
                    const float a = v[side], b = v[(side + 1) % 4];
                    // What is beyond the picture is no number to measure with.
                    const float t = b == kBeyond ? 0.5f : a / (a - b);
                    // The first pixel of the field is the second one here, and its middle is at half a pixel.
                    const GfVec2f p = corners[side] + (corners[(side + 1) % 4] - corners[side]) * t - GfVec2f(0.5f);
                    rows[size_t(y)].push_back({p, ids[side], ids[out]});
                }
            }
        }
    });
    // In this order all borders start at the same place in every run.
    std::vector<Crossing> crossings;
    for (const std::vector<Crossing>& row : rows)
        crossings.insert(crossings.end(), row.begin(), row.end());
    std::vector<std::pair<size_t, size_t>> bySide(crossings.size());
    for (size_t i = 0; i < crossings.size(); ++i)
        bySide[i] = {crossings[i].side, i};
    std::sort(bySide.begin(), bySide.end());

    std::vector<Border> borders;
    std::vector<char> isDone(crossings.size(), 0);
    for (size_t start = 0; start < crossings.size(); ++start)
    {
        Border border;
        for (size_t here = start; !isDone[here];)
        {
            isDone[here] = 1;
            border.push_back(crossings[here].p);
            const auto next = std::make_pair(crossings[here].next, size_t(0));
            here = std::lower_bound(bySide.begin(), bySide.end(), next)->second;
        }
        if (border.size() < 3 || std::abs(areaOf(border)) < leastArea)
            continue;
        smooth(&border);
        smooth(&border);
        borders.push_back(spaceEvenly(border, spacing));
    }
    std::stable_sort(borders.begin(), borders.end(),
                     [](const Border& a, const Border& b) { return a.size() > b.size(); });
    return borders;
}

Field depthInside(const Field& field, float level, bool goesOn)
{
    // With a row of pixels around the picture that are not inside, or that are.
    const int width = field.width + 2, height = field.height + 2;
    std::vector<float> squares(size_t(width) * size_t(height), goesOn ? 1e12f : 0.0f);
    const auto at = [&](int x, int y) -> float& { return squares[size_t(y) * size_t(width) + size_t(x)]; };
    for (int y = 0; y < field.height; ++y)
        for (int x = 0; x < field.width; ++x)
            at(x + 1, y + 1) = field.at(x, y) >= level ? 1e12f : 0.0f;
    // Where nothing in a column or a row is inside, all of it stays 0.
    WorkParallelForN(size_t(width), [&](size_t begin, size_t end) {
        std::vector<float> from(static_cast<size_t>(height)), to(from.size()), starts(from.size() + 1);
        std::vector<int> lowest(from.size());
        for (int x = int(begin); x < int(end); ++x)
        {
            float most = 0.0f;
            for (int y = 0; y < height; ++y)
                most = std::max(most, from[size_t(y)] = at(x, y));
            if (most == 0.0f)
                continue;
            findDistances(from, height, &to, &lowest, &starts);
            for (int y = 0; y < height; ++y)
                at(x, y) = to[size_t(y)];
        }
    });
    Field out(field.width, field.height);
    WorkParallelForN(size_t(field.height), [&](size_t begin, size_t end) {
        std::vector<float> from(static_cast<size_t>(width)), to(from.size()), starts(from.size() + 1);
        std::vector<int> lowest(from.size());
        for (int y = int(begin) + 1; y <= int(end); ++y)
        {
            float most = 0.0f;
            for (int x = 0; x < width; ++x)
                most = std::max(most, from[size_t(x)] = at(x, y));
            if (most == 0.0f)
                continue;
            findDistances(from, width, &to, &lowest, &starts);
            for (int x = 1; x <= field.width; ++x)
                // The border is half a pixel before the first pixel that is not inside.
                out.set(x - 1, y - 1) = std::max(0.0f, std::sqrt(to[size_t(x)]) - 0.5f);
        }
    });
    return out;
}

Field withoutSpecks(Field field, double leastArea)
{
    // Pixels side by side in a row, and the first of those that they are in one part with.
    struct Run
    {
        int begin, end;
        size_t first, pixels;
    };
    std::vector<std::vector<Run>> rows(static_cast<size_t>(field.height));
    std::vector<Run> runs;
    const auto firstOf = [&](size_t run) {
        while (runs[run].first != run)
            run = runs[run].first = runs[runs[run].first].first;
        return run;
    };
    // First the shapes, then what is a hole without them.
    for (const bool isShape : {true, false})
    {
        WorkParallelForN(rows.size(), [&](size_t begin, size_t end) {
            for (size_t y = begin; y < end; ++y)
            {
                rows[y].clear();
                const float* const row = &field.values[y * size_t(field.width)];
                for (int x = 0; x < field.width; ++x)
                {
                    if ((row[x] >= 0.0f) != isShape)
                        continue;
                    const int first = x;
                    while (x < field.width && (row[x] >= 0.0f) == isShape)
                        ++x;
                    rows[y].push_back({first, x, 0, size_t(x - first)});
                }
            }
        });
        runs.clear();
        size_t below = 0;  // the first run of the row before
        for (const std::vector<Run>& row : rows)
        {
            const size_t begin = runs.size();
            for (Run run : row)
            {
                run.first = runs.size();
                runs.push_back(run);
                // Those of the row before that have a pixel below one of these.
                while (below < begin && runs[below].end <= run.begin)
                    ++below;
                for (size_t k = below; k < begin && runs[k].begin < run.end; ++k)
                {
                    const size_t a = firstOf(k), b = firstOf(runs.size() - 1);
                    if (a == b)
                        continue;
                    runs[std::max(a, b)].first = std::min(a, b);
                    runs[std::min(a, b)].pixels += runs[std::max(a, b)].pixels;
                }
            }
            below = begin;
        }
        size_t k = 0;
        for (size_t y = 0; y < rows.size(); ++y)
            for (size_t i = 0; i < rows[y].size(); ++i, ++k)
                if (double(runs[firstOf(k)].pixels) < leastArea)
                    for (int x = runs[k].begin; x < runs[k].end; ++x)
                    {
                        float& value = field.set(x, int(y));
                        value = isShape ? std::min(-value, -1e-6f) : -value;
                    }
    }
    return field;
}

Border inside(const Border& border, float way)
{
    Border out(border.size());
    for (size_t i = 0; i < border.size(); ++i)
    {
        const GfVec2f along = border[(i + 1) % border.size()] - border[(i + border.size() - 1) % border.size()];
        out[i] = border[i] + GfVec2f(-along[1], along[0]).GetNormalized() * way;
    }
    return out;
}

std::vector<FillLayer> fillShape(const Field& shape, float edge, float brush, float overlap, double leastArea,
                                 float spacing, float beyond)
{
    std::vector<FillLayer> layers(1);
    layers[0].width = edge;
    for (const Border& border : findBorders(shape, 0.0f, leastArea, spacing))
        layers[0].borders.push_back(inside(border, 0.5f * edge));
    const Field depth = blur(depthInside(shape, 0.0f), 0.7);
    const float deepest = depth.values.empty() ? 0.0f : *std::max_element(depth.values.begin(), depth.values.end());
    // The middle of a stroke is well within what the one before it covers, so wherever something is left open
    // there is a place for the next one. The blur has taken up to a pixel from where the shape is deepest.
    std::vector<float> middles{0.0f};
    for (float covered = edge; covered < deepest + beyond;)
    {
        const float middle = covered - std::min(overlap, 0.4f * covered), width = std::min(brush, 2.0f * middle);
        middles.push_back(middle);
        layers.push_back({width, {}});
        covered = middle + 0.5f * width;
    }
    WorkParallelForN(layers.size() - 1, [&](size_t begin, size_t end) {
        for (size_t i = begin + 1; i < end + 1; ++i)
            layers[i].borders = findBorders(depth, middles[i], 0.0, std::max(spacing, 0.2f * layers[i].width));
    });
    return layers;
}

}  // namespace usdcc_npr
