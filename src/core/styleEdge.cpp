#include "core/styleEdge.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

using namespace pxr;

namespace usdcc_npr {

namespace {

// The primId of what is around an object. No object has it, and it is not the background either: that has no edge
// against itself.
constexpr int32_t kAround = std::numeric_limits<int32_t>::max() / 2;

// Beyond this no style looks for colors: a wide brush would make it slow.
constexpr int kMostReach = 160;

// Paint gets this much further than the overhang in places.
constexpr float kFurthest = 1.5f;

// How white the paper is where a plate misses it: all of it would be glaring.
constexpr float kPaperShows = 0.5f;

float hash(int x, int y, int seed)
{
    uint32_t h = uint32_t(x) * 0x8da6b343u ^ uint32_t(y) * 0xd8163841u ^ uint32_t(seed) * 0xcb1ab31fu;
    h = (h ^ (h >> 15)) * 0x2c1b3c6du;
    h = (h ^ (h >> 12)) * 0x297a2d39u;
    return float((h ^ (h >> 15)) & 0xffffffu) / float(0x1000000);
}

// From 0 to 1, smooth, with one bump per unit or so.
float noise(float x, float y, int seed)
{
    const float left = std::floor(x), low = std::floor(y);
    const auto ease = [](float t) { return t * t * (3.0f - 2.0f * t); };
    const float u = ease(x - left), v = ease(y - low);
    const int i = int(left), j = int(low);
    const float bottom = hash(i, j, seed) * (1.0f - u) + hash(i + 1, j, seed) * u;
    const float top = hash(i, j + 1, seed) * (1.0f - u) + hash(i + 1, j + 1, seed) * u;
    return bottom * (1.0f - v) + top * v;
}

float smooth(float low, float high, float value)
{
    const float t = std::clamp((value - low) / (high - low), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Calls use(x, y, p) for the pixels that are near the area and not in it, or for all that are near.
template <class Use>
void forNear(const StyleArea& area, bool withInside, const Use& use)
{
    WorkParallelForN(size_t(area.height), [&](size_t begin, size_t end) {
        for (int y = int(begin); y < int(end); ++y)
            for (int x = 0; x < area.width; ++x)
            {
                const size_t p = size_t(y) * area.width + x;
                if (area.nearest[p] >= 0 && (withInside || !area.has(p)))
                    use(x, y, p);
            }
    });
}

// How far wet paint has run.
float coverOfWash(const StyleArea& area, const FrameStyleSettings& style, int x, int y)
{
    // Large runs with short ones between them, and an edge that is a little frayed. Both grow with the overhang, so that
    // a smaller picture of the same looks the same.
    const float scale = 1.0f / style.overhang;
    const float runs = noise(float(x) * scale * 0.22f, float(y) * scale * 0.22f, style.seed) * 0.7f +
                       noise(float(x) * scale * 0.6f, float(y) * scale * 0.6f, style.seed + 1) * 0.3f;
    const float frayed = noise(float(x) * scale * 1.8f, float(y) * scale * 1.8f, style.seed + 2);
    const float length =
        style.overhang * (0.2f + (kFurthest - 0.3f) * smooth(0.3f, 0.8f, runs) + 0.2f * (frayed - 0.5f));
    const float distance = area.distance(x, y);
    // There is less pigment the further the water has gone.
    const float thin = 1.0f - 0.4f * std::clamp(distance / std::max(length, 1.0f), 0.0f, 1.0f);
    return std::clamp(length - distance + 1.0f, 0.0f, 1.0f) * thin;
}

// How much of the area there is at a place between pixels. Seen from inside, it may go on behind what hides it.
float coverOfPlate(const StyleArea& area, const std::vector<uint8_t>& isHidden, bool fromInside, float x, float y)
{
    const float left = std::floor(x), low = std::floor(y);
    float sum = 0.0f;
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i)
        {
            const int u = std::clamp(int(left) + i, 0, area.width - 1);
            const int v = std::clamp(int(low) + j, 0, area.height - 1);
            const size_t p = size_t(v) * area.width + u;
            if (area.has(p) || (fromInside && isHidden[p]))
                sum += (i ? x - left : 1.0f - (x - left)) * (j ? y - low : 1.0f - (y - low));
        }
    return sum;
}

// Where a finger has taken chalk along the paper's diagonal, and a little to the other side.
float coverOfSmudge(const StyleArea& area, const FrameStyleSettings& style, int x, int y)
{
    constexpr float kAlongX = 0.894f, kAlongY = 0.447f;
    const float across = (float(y) * kAlongX - float(x) * kAlongY) / std::max(style.overhang * 0.3f, 1.0f);
    const float streak = 0.35f + 0.65f * noise(across, 0.5f, style.seed + 3);
    float most = 0.0f;
    for (const float side : {1.0f, -1.0f})
    {
        const float length = style.overhang * kFurthest * streak * (side > 0.0f ? 1.0f : 0.45f);
        for (float t = 1.0f; t < length; t += 1.0f)
        {
            const int u = int(std::lround(float(x) - side * t * kAlongX));
            const int v = int(std::lround(float(y) - side * t * kAlongY));
            if (u < 0 || v < 0 || u >= area.width || v >= area.height || !area.has(size_t(v) * area.width + u))
                continue;
            most = std::max(most, 1.0f - t / length);
            break;
        }
    }
    // The tooth of the paper keeps less of it the thinner it is.
    const float tooth = noise(float(x) * 0.7f, float(y) * 0.7f, style.seed + 4);
    return most * smooth(0.0f, 0.5f, most + 0.45f - 0.6f * tooth);
}

// Strokes that start on the object: short ones in about one direction, as a hand makes them.
float coverOfStrokes(const StyleArea& area, const FrameStyleSettings& style, int x, int y)
{
    const float cell = std::max({style.brushSize * 1.6f, style.overhang * 0.9f, 3.0f});
    const float longest = style.overhang * kFurthest;
    const int around = int(std::ceil(longest / cell)) + 1;
    const int column = int(std::floor(float(x) / cell)), row = int(std::floor(float(y) / cell));
    float most = 0.0f;
    for (int j = row - around; j <= row + around; ++j)
        for (int i = column - around; i <= column + around; ++i)
        {
            const float startX = (float(i) + hash(i, j, style.seed + 5)) * cell;
            const float startY = (float(j) + hash(i, j, style.seed + 6)) * cell;
            const int u = int(startX), v = int(startY);
            if (startX < 0.0f || startY < 0.0f || u >= area.width || v >= area.height ||
                !area.has(size_t(v) * area.width + u))
                continue;
            const float angle = 0.65f + 1.9f * (hash(i, j, style.seed + 7) - 0.5f);
            const float dirX = std::cos(angle), dirY = std::sin(angle);
            const float dx = float(x) - startX, dy = float(y) - startY;
            const float along = std::abs(dx * dirX + dy * dirY), across = dy * dirX - dx * dirY;
            const float halfWidth = cell * (0.35f + 0.2f * hash(i, j, style.seed + 8));
            // The bristles do not all leave the canvas at once.
            const float bristle = noise(across / std::max(cell * 0.2f, 1.5f), float(i * 7 + j), style.seed + 9);
            const float length = longest * (0.45f + 0.55f * hash(i, j, style.seed + 10)) * (0.75f + 0.25f * bristle);
            // Round at its end.
            const float beyond = std::max(along - (length - halfWidth), 0.0f);
            const float cover = halfWidth - std::hypot(beyond, across) + 0.5f;
            most = std::max(most, std::min(cover, 1.0f));
        }
    return most;
}

// How far red, green and blue of a print are beside the object, as parts of the overhang.
constexpr std::array<std::array<float, 2>, 3> kPlates = {{{0.5f, 0.18f}, {-0.2f, -0.32f}, {-0.38f, 0.35f}}};

// Blurs three floats a pixel by the mean of the pixels up to `radius` away, first along the rows and then the columns.
void blur(std::vector<float>* all, int width, int height, int radius)
{
    std::vector<float> rows(all->size());
    const float part = 1.0f / float(2 * radius + 1);
    const size_t step = size_t(width) * 3;
    WorkParallelForN(size_t(height), [&](size_t begin, size_t end) {
        for (size_t y = begin; y < end; ++y)
        {
            const float* const from = &(*all)[y * step];
            float* const to = &rows[y * step];
            std::array<double, 3> sum = {};
            for (int x = -radius; x < width; ++x)
                for (size_t c = 0; c < 3; ++c)
                {
                    if (x + radius < width)
                        sum[c] += double(from[size_t(x + radius) * 3 + c]);
                    if (x - radius - 1 >= 0)
                        sum[c] -= double(from[size_t(x - radius - 1) * 3 + c]);
                    if (x >= 0)
                        to[size_t(x) * 3 + c] = std::max(float(sum[c]), 0.0f) * part;
                }
        }
    });
    // Some columns at a time, and those row by row: that is how they lie in memory.
    constexpr size_t kColumns = 64;
    WorkParallelForN((size_t(width) + kColumns - 1) / kColumns, [&](size_t begin, size_t end) {
        for (size_t block = begin; block < end; ++block)
        {
            const size_t first = block * kColumns * 3, count = std::min(kColumns * 3, step - first);
            std::array<double, kColumns * 3> sum = {};
            for (int y = -radius; y < height; ++y)
            {
                if (y + radius < height)
                    for (size_t i = 0; i < count; ++i)
                        sum[i] += double(rows[size_t(y + radius) * step + first + i]);
                if (y - radius - 1 >= 0)
                    for (size_t i = 0; i < count; ++i)
                        sum[i] -= double(rows[size_t(y - radius - 1) * step + first + i]);
                if (y >= 0)
                    for (size_t i = 0; i < count; ++i)
                        (*all)[size_t(y) * step + first + i] = std::max(float(sum[i]), 0.0f) * part;
            }
        }
    });
}

// For each pixel near the area the one that has its colors. At the border of the area a pixel has some of the color
// next to it, as the base render is smooth there, so it takes that of one further in.
std::vector<int32_t> findSources(const StyleArea& area)
{
    const int width = area.width, height = area.height;
    const auto isDeep = [&](int x, int y) {
        for (int v = std::max(y - 1, 0); v <= std::min(y + 1, height - 1); ++v)
            for (int u = std::max(x - 1, 0); u <= std::min(x + 1, width - 1); ++u)
                if (!area.has(size_t(v) * width + u))
                    return false;
        return true;
    };
    std::vector<int32_t> inside(area.nearest.size(), -1);
    forNear(area, true, [&](int x, int y, size_t p) {
        if (!area.has(p))
            return;
        inside[p] = int32_t(p);
        if (isDeep(x, y))
            return;
        int best = std::numeric_limits<int>::max();
        for (int v = std::max(y - 2, 0); v <= std::min(y + 2, height - 1); ++v)
            for (int u = std::max(x - 2, 0); u <= std::min(x + 2, width - 1); ++u)
                if (const int away = (u - x) * (u - x) + (v - y) * (v - y); away < best && isDeep(u, v))
                {
                    best = away;
                    inside[p] = int32_t(v * width + u);
                }
    });
    std::vector<int32_t> sources(area.nearest.size(), -1);
    forNear(area, true, [&](int, int, size_t p) { sources[p] = inside[size_t(area.nearest[p])]; });
    return sources;
}

// Around the area, the colors of what is near in it. Those of the nearest pixel alone would make streaks. `amounts` has
// for each pixel how much of what is near is in the area, and how opaque that is.
void spread(const StyleArea& area, int radius, const std::vector<float>& amounts, std::vector<float>* colors,
            size_t count)
{
    const size_t pixels = area.nearest.size();
    if (colors->size() != pixels * count)
        return;
    std::vector<float> sums(pixels * 3, 0.0f);
    forNear(area, true, [&](int, int, size_t p) {
        if (area.has(p))
            std::copy_n(&(*colors)[p * count], 3, &sums[p * 3]);
    });
    blur(&sums, area.width, area.height, radius);
    forNear(area, false, [&](int x, int y, size_t p) {
        const float amount = amounts[p * 3];
        if (amount < 1e-4f)
            return;
        // At the edge it is still that of the object there.
        const float part = std::min(area.distance(x, y) / float(radius), 1.0f);
        float* const to = &(*colors)[p * count];
        for (size_t c = 0; c < 3; ++c)
            to[c] += (sums[p * 3 + c] / amount - to[c]) * part;
        if (count == 4)
            to[3] += (amounts[p * 3 + 1] / amount - to[3]) * part;
    });
}

void layGlow(const StyleArea& area, const FrameStyleSettings& style, const std::vector<uint8_t>& isHidden,
             const std::vector<float>& drawn, std::vector<float>* picture)
{
    std::vector<float> light(drawn.size() / 4 * 3, 0.0f);
    forNear(area, true, [&](int, int, size_t p) {
        if (!area.has(p))
            return;
        const float* const from = &drawn[p * 4];
        const float bright = smooth(0.25f, 0.8f, std::max({from[0], from[1], from[2]}));
        for (size_t c = 0; c < 3; ++c)
            light[p * 3 + c] = from[c] * bright;
    });
    // Three times the mean is about as smooth as a lens.
    const int radius = std::max(int(std::lround(style.overhang * 0.6f)), 1);
    for (int i = 0; i < 3; ++i)
        blur(&light, area.width, area.height, radius);
    forNear(area, false, [&](int, int, size_t p) {
        if (isHidden[p])
            return;
        float* const to = &(*picture)[p * 4];
        float most = 0.0f;
        for (size_t c = 0; c < 3; ++c)
        {
            const float added = std::clamp(light[p * 3 + c], 0.0f, 1.0f);
            most = std::max(most, added);
            // As two lights on a film: never more than white.
            to[c] += added * std::max(1.0f - to[c], 0.0f);
        }
        to[3] += most * std::max(1.0f - to[3], 0.0f);
    });
}

}  // namespace

StyleEdge styleEdge(FrameStyleMode mode)
{
    switch (mode)
    {
    case FrameStyleMode::kWatercolor:
    case FrameStyleMode::kSumie:
        return StyleEdge::kWash;
    case FrameStyleMode::kComic:
    case FrameStyleMode::kWoodblock:
        return StyleEdge::kPlates;
    case FrameStyleMode::kPastel:
        return StyleEdge::kSmudge;
    case FrameStyleMode::kCel:
        return StyleEdge::kGlow;
    case FrameStyleMode::kPainterly:
    case FrameStyleMode::kGouache:
    case FrameStyleMode::kOil:
    case FrameStyleMode::kStylit:
        return StyleEdge::kStrokes;
    default:
        return StyleEdge::kCut;
    }
}

float StyleArea::distance(int x, int y) const
{
    const int32_t at = nearest[size_t(y) * width + x];
    if (at < 0)
        return std::numeric_limits<float>::max();
    return std::hypot(float(at % width - x), float(at / width - y));
}

StyleArea findArea(const std::vector<uint8_t>& isInside, int width, int height, int reach)
{
    StyleArea area;
    area.width = width;
    area.height = height;
    const size_t pixels = size_t(width) * size_t(height);
    // The nearest row of the area in each column, or none.
    std::vector<int32_t> rows(pixels, -1);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
        {
            const size_t p = size_t(y) * width + x;
            rows[p] = isInside[p] ? y : y > 0 ? rows[p - size_t(width)] : -1;
        }
    std::vector<uint8_t> hasAny(size_t(height), 0);
    for (int y = height - 1; y >= 0; --y)
        for (int x = 0; x < width; ++x)
        {
            const size_t p = size_t(y) * width + x;
            if (y + 1 < height)
                if (const int32_t above = rows[p + size_t(width)];
                    above > y && (rows[p] < 0 || above - y < y - rows[p]))
                    rows[p] = above;
            hasAny[size_t(y)] = hasAny[size_t(y)] || rows[p] >= 0;
        }
    area.nearest.assign(pixels, -1);
    WorkParallelForN(size_t(height), [&](size_t begin, size_t end) {
        for (int y = int(begin); y < int(end); ++y)
        {
            if (!hasAny[size_t(y)])
                continue;
            const int32_t* const ofColumn = &rows[size_t(y) * width];
            for (int x = 0; x < width; ++x)
            {
                int best = reach * reach + 1;
                int32_t found = -1;
                for (int away = 0; away <= reach && away * away < best; ++away)
                    for (const int u : {x - away, x + away})
                    {
                        if (u < 0 || u >= width || ofColumn[u] < 0)
                            continue;
                        const int up = std::min(std::abs(ofColumn[u] - y), reach + 1);
                        if (const int distance = away * away + up * up; distance < best)
                        {
                            best = distance;
                            found = ofColumn[u] * width + u;
                        }
                    }
                area.nearest[size_t(y) * width + x] = found;
            }
        }
    });
    return area;
}

int styleReach(const FrameStyleSettings& style)
{
    const float overhang = styleEdge(style.mode) == StyleEdge::kCut ? 0.0f : style.overhang * kFurthest;
    return std::min(int(std::ceil(overhang + style.brushSize * 2.0f)) + 4, kMostReach);
}

std::vector<float> findCover(const StyleArea& area, const FrameStyleSettings& style,
                             const std::vector<uint8_t>& isHidden)
{
    std::vector<float> cover(area.nearest.size() * 3, 0.0f);
    const StyleEdge edge = style.overhang > 0.0f ? styleEdge(style.mode) : StyleEdge::kCut;
    forNear(area, true, [&](int x, int y, size_t p) {
        float* const to = &cover[p * 3];
        if (area.has(p) && edge != StyleEdge::kPlates)
        {
            to[0] = to[1] = to[2] = 1.0f;
            return;
        }
        if (isHidden[p])
            return;
        if (edge == StyleEdge::kPlates)
        {
            for (size_t c = 0; c < 3; ++c)
                to[c] = coverOfPlate(area, isHidden, area.has(p), float(x) - kPlates[c][0] * style.overhang,
                                     float(y) - kPlates[c][1] * style.overhang);
            return;
        }
        const float all = edge == StyleEdge::kWash      ? coverOfWash(area, style, x, y)
                          : edge == StyleEdge::kSmudge  ? coverOfSmudge(area, style, x, y)
                          : edge == StyleEdge::kStrokes ? coverOfStrokes(area, style, x, y)
                                                        : 0.0f;
        to[0] = to[1] = to[2] = std::max(all, 0.0f);
    });
    return cover;
}

StyleBuffers cutOut(const StyleBuffers& buffers, const StyleArea& area, const std::vector<int32_t>& primId,
                    const std::vector<float>& depth, const FrameStyleSettings& style, const std::vector<float>& cover)
{
    StyleBuffers cut;
    const size_t pixels = area.nearest.size();
    cut.width = buffers.width;
    cut.height = buffers.height;
    const std::vector<int32_t> sources = findSources(area);
    const auto gather = [&](const std::vector<float>& from, size_t count, float none, std::vector<float>* to) {
        if (from.size() != pixels * count)
            return;
        to->assign(from.size(), none);
        forNear(area, true, [&](int, int, size_t p) {
            std::copy_n(&from[size_t(sources[p]) * count], count, &(*to)[p * count]);
        });
    };
    gather(buffers.color, 4, 0.0f, &cut.color);
    gather(buffers.albedo, 3, 0.0f, &cut.albedo);
    gather(buffers.normal, 3, 0.0f, &cut.normal);
    gather(buffers.directDiffuse, 3, 0.0f, &cut.directDiffuse);
    gather(buffers.indirectDiffuse, 3, 0.0f, &cut.indirectDiffuse);
    gather(buffers.specular, 3, 0.0f, &cut.specular);
    gather(depth, 1, 1.0f, &cut.depth);
    const StyleEdge edge = styleEdge(style.mode);
    if (style.overhang > 0.0f && (edge == StyleEdge::kWash || edge == StyleEdge::kSmudge))
    {
        const int radius = std::max(int(std::lround(style.overhang)), 2);
        std::vector<float> amounts(pixels * 3, 0.0f);
        forNear(area, true, [&](int, int, size_t p) {
            if (!area.has(p))
                return;
            amounts[p * 3] = 1.0f;
            amounts[p * 3 + 1] = cut.color[p * 4 + 3];
        });
        blur(&amounts, area.width, area.height, radius);
        spread(area, radius, amounts, &cut.color, 4);
        for (std::vector<float>* const colors :
             {&cut.albedo, &cut.directDiffuse, &cut.indirectDiffuse, &cut.specular})
            spread(area, radius, amounts, colors, 3);
    }
    // Plates have the drawing on the last one, which is where it belongs, and a smudge has no edge.
    const bool grows = edge == StyleEdge::kWash || edge == StyleEdge::kStrokes;
    cut.primId.assign(pixels, -1);
    forNear(area, true, [&](int, int, size_t p) {
        cut.primId[p] =
            area.has(p) || (grows && cover[p * 3] > 0.5f) ? primId[size_t(area.nearest[p])] : kAround;
    });
    return cut;
}

void layOverhang(const StyleArea& area, const FrameStyleSettings& style, const std::vector<float>& cover,
                 const std::vector<uint8_t>& isHidden, const std::vector<float>& drawn, std::vector<float>* picture)
{
    const StyleEdge edge = styleEdge(style.mode);
    if (!(style.overhang > 0.0f) || edge == StyleEdge::kCut)
        return;
    if (edge == StyleEdge::kGlow)
    {
        layGlow(area, style, isHidden, drawn, picture);
        return;
    }
    const bool isPrint = edge == StyleEdge::kPlates;
    forNear(area, isPrint, [&](int, int, size_t p) {
        const float* const own = &cover[p * 3];
        const float* const paint = &drawn[p * 4];
        float* const to = &(*picture)[p * 4];
        if (area.has(p))
        {
            // The paper shows where a color is missing.
            for (size_t c = 0; c < 3; ++c)
                to[c] += (to[3] - to[c]) * (1.0f - own[c]) * kPaperShows;
            return;
        }
        const float most = std::max({own[0], own[1], own[2]}) * paint[3];
        if (most <= 0.0f)
            return;
        const float below = to[3], alpha = below + (1.0f - below) * most;
        for (size_t c = 0; c < 3; ++c)
        {
            if (isPrint)
            {
                // On white paper where nothing is below. Ink never makes anything brighter.
                const float bare = to[c] + alpha - below;
                to[c] = bare + (std::min(bare, paint[c] / paint[3] * alpha) - bare) * own[c] * kPaperShows;
                continue;
            }
            // Wet paint is clear: what is below it shows, and makes it darker.
            const float through = edge == StyleEdge::kWash ? 0.5f + 0.5f * (to[c] + 1.0f - below) : 1.0f;
            to[c] = to[c] * (1.0f - most) + paint[c] * own[c] * through;
        }
        to[3] = alpha;
    });
}

}  // namespace usdcc_npr
