#include "core/shapes.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <utility>

using namespace pxr;

namespace ulr {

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
    const auto pass = [&](const Field& from, int dx, int dy) {
        Field to(from.width, from.height);
        WorkParallelForN(size_t(from.height), [&](size_t begin, size_t end) {
            for (int y = int(begin); y < int(end); ++y)
                for (int x = 0; x < from.width; ++x)
                {
                    float value = weights[0] * from.at(x, y);
                    for (int i = 1; i <= reach; ++i)
                        value += weights[size_t(i)] * (from.at(x - i * dx, y - i * dy) + from.at(x + i * dx, y + i * dy));
                    to.set(x, y) = value;
                }
        });
        return to;
    };
    return pass(pass(field, 1, 0), 0, 1);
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
        size_t next;
    };
    std::unordered_map<size_t, Crossing> crossings;
    std::vector<size_t> order;  // as they are found, so that all borders start at the same place in every run
    for (int y = 0; y + 1 < height; ++y)
        for (int x = 0; x + 1 < width; ++x)
        {
            // Counterclockwise. A side goes from the corner with its number to the next one.
            const float v[4] = {value(x, y), value(x + 1, y), value(x + 1, y + 1), value(x, y + 1)};
            const auto isIn = [&](int corner) { return v[corner % 4] >= 0.0f; };
            const int count = isIn(0) + isIn(1) + isIn(2) + isIn(3);
            if (count == 0 || count == 4)
                continue;
            const GfVec2f corners[4] = {GfVec2f(float(x), float(y)), GfVec2f(float(x + 1), float(y)),
                                        GfVec2f(float(x + 1), float(y + 1)), GfVec2f(float(x), float(y + 1))};
            const size_t pixel = size_t(y) * size_t(width) + size_t(x);
            const size_t ids[4] = {2 * pixel, 2 * (pixel + 1) + 1, 2 * (pixel + size_t(width)), 2 * pixel + 1};
            // Two corners across from each other are one shape if the middle is in it, too.
            const bool isSaddle = count == 2 && isIn(0) == isIn(2);
            const bool isJoined = v[0] + v[1] + v[2] + v[3] >= 0.0f;
            for (int side = 0; side < 4; ++side)
            {
                // With the shape to its left a border comes in where a side leaves the shape, and goes out where one
                // enters it.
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
                crossings[ids[side]] = {p, ids[out]};
                order.push_back(ids[side]);
            }
        }

    std::vector<Border> borders;
    std::unordered_set<size_t> isDone;
    for (const size_t start : order)
    {
        Border border;
        for (size_t here = start; isDone.insert(here).second;)
        {
            const Crossing& crossing = crossings.at(here);
            border.push_back(crossing.p);
            here = crossing.next;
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

Field depthInside(const Field& field, float level)
{
    // With a row of pixels around the picture that are not inside.
    const int width = field.width + 2, height = field.height + 2;
    std::vector<float> squares(size_t(width) * size_t(height), 0.0f);
    const auto at = [&](int x, int y) -> float& { return squares[size_t(y) * size_t(width) + size_t(x)]; };
    for (int y = 0; y < field.height; ++y)
        for (int x = 0; x < field.width; ++x)
            if (field.at(x, y) >= level)
                at(x + 1, y + 1) = 1e12f;
    const size_t longest = size_t(std::max(width, height));
    std::vector<float> from(longest), to(longest), starts(longest + 1);
    std::vector<int> lowest(longest);
    for (int x = 0; x < width; ++x)
    {
        for (int y = 0; y < height; ++y)
            from[size_t(y)] = at(x, y);
        findDistances(from, height, &to, &lowest, &starts);
        for (int y = 0; y < height; ++y)
            at(x, y) = to[size_t(y)];
    }
    Field out(field.width, field.height);
    for (int y = 1; y <= field.height; ++y)
    {
        for (int x = 0; x < width; ++x)
            from[size_t(x)] = at(x, y);
        findDistances(from, width, &to, &lowest, &starts);
        for (int x = 1; x <= field.width; ++x)
            // The border is half a pixel before the first pixel that is not inside.
            out.set(x - 1, y - 1) = std::max(0.0f, std::sqrt(to[size_t(x)]) - 0.5f);
    }
    return out;
}

Field withoutSpecks(Field field, double leastArea)
{
    // First the shapes, then what is a hole without them.
    for (const bool isShape : {true, false})
    {
        std::vector<char> seen(field.values.size(), 0);
        std::vector<size_t> part;
        for (size_t start = 0; start < seen.size(); ++start)
        {
            if (seen[start] || (field.values[start] >= 0.0f) != isShape)
                continue;
            part.assign(1, start);
            seen[start] = 1;
            const auto add = [&](size_t next) {
                if (!seen[next] && (field.values[next] >= 0.0f) == isShape)
                {
                    seen[next] = 1;
                    part.push_back(next);
                }
            };
            const size_t width = size_t(field.width);
            for (size_t k = 0; k < part.size(); ++k)
            {
                const size_t here = part[k], x = here % width;
                if (x > 0)
                    add(here - 1);
                if (x + 1 < width)
                    add(here + 1);
                if (here >= width)
                    add(here - width);
                if (here + width < seen.size())
                    add(here + width);
            }
            if (double(part.size()) < leastArea)
                for (const size_t p : part)
                    field.values[p] = isShape ? std::min(-field.values[p], -1e-6f) : -field.values[p];
        }
    }
    return field;
}

}  // namespace ulr
