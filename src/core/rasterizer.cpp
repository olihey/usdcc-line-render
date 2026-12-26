#include "core/rasterizer.h"

#include "core/pencil.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

using namespace pxr;

namespace ulr {

namespace {

constexpr int kBandRows = 32;

struct Bounds
{
    int minX, minY, maxX, maxY;  // inclusive
};

// A straight piece of a stroke.
struct Piece
{
    const StrokePoint* a;
    const StrokePoint* b;
    bool flatStart, flatEnd;
    // The first or last point of a stroke with a square end, where that is close to a piece that does not
    // have it itself, or null: the piece's round end must not reach over it. The next point in comes after
    // the first one, or before the last one.
    const StrokePoint* start = nullptr;
    const StrokePoint* end = nullptr;
    float usual = 0.0f;  // the width of its style
};

// How much of a pixel is on the near side of a square end.
float insideEnd(const GfVec2f& pixel, const GfVec2f& end, const GfVec2f& inner)
{
    return std::clamp(GfDot(pixel - end, (inner - end).GetNormalized()) + 0.5f, 0.0f, 1.0f);
}

// Where on a stroke a pixel gets its pencil from.
struct Mark
{
    const StrokePoint* a = nullptr;
    float t = 0.0f, side = 0.0f;  // part of the way to the next point, and pixels to the side
};

// The coverage of one layer in one band of rows. For a pencil it is the part of the paper that is touched.
struct Coverage
{
    Bounds all;
    std::vector<float> values;
    std::vector<Mark> marks;  // empty unless a layer needs them
    Bounds touched;

    explicit Coverage(const Bounds& bounds) : all(bounds), values(size_t(columns()) * size_t(all.maxY - all.minY + 1))
    {
        clear();
    }
    int columns() const { return all.maxX - all.minX + 1; }
    size_t index(int x, int y) const { return size_t(y - all.minY) * size_t(columns()) + size_t(x - all.minX); }
    float& at(int x, int y) { return values[index(x, y)]; }
    void clear() { touched = {all.maxX + 1, all.maxY + 1, all.minX - 1, all.minY - 1}; }
};

// With ink if there is no pencil.
void drawPiece(const Piece& piece, const Pencil* pencil, Coverage* layer, Image* image)
{
    const Bounds& bounds = layer->all;
    const GfVec2f a = piece.a->p, along = piece.b->p - a;
    const float lengthSquared = along.GetLengthSq();
    const float length = std::sqrt(lengthSquared);
    const float widest = 0.5f * std::max(piece.a->width, piece.b->width);
    const float reach = widest + 0.5f;  // half a pixel is the filter
    const bool flat = (piece.flatStart || piece.flatEnd) && length > 0.0f;

    const int firstRow = std::max(bounds.minY, int(std::floor(std::min(a[1], a[1] + along[1]) - reach)));
    const int lastRow = std::min(bounds.maxY, int(std::ceil(std::max(a[1], a[1] + along[1]) + reach)));
    for (int y = firstRow; y <= lastRow; ++y)
    {
        // Only the part of the line that is near this row: a long diagonal has a large box.
        const float centerY = float(y) + 0.5f;
        float t0 = 0.0f, t1 = 1.0f;
        if (std::abs(along[1]) > 1e-6f)
        {
            t0 = (centerY - reach - a[1]) / along[1];
            t1 = (centerY + reach - a[1]) / along[1];
            if (t0 > t1)
                std::swap(t0, t1);
            t0 = std::max(t0, 0.0f);
            t1 = std::min(t1, 1.0f);
            if (t0 > t1)
                continue;
        }
        const float x0 = a[0] + along[0] * t0, x1 = a[0] + along[0] * t1;
        const int firstColumn = std::max(bounds.minX, int(std::floor(std::min(x0, x1) - reach)));
        const int lastColumn = std::min(bounds.maxX, int(std::ceil(std::max(x0, x1) + reach)));
        if (firstColumn > lastColumn)
            continue;
        layer->touched.minX = std::min(layer->touched.minX, firstColumn);
        layer->touched.maxX = std::max(layer->touched.maxX, lastColumn);
        layer->touched.minY = std::min(layer->touched.minY, y);
        layer->touched.maxY = std::max(layer->touched.maxY, y);
        for (int x = firstColumn; x <= lastColumn; ++x)
        {
            const GfVec2f offset = GfVec2f(float(x) + 0.5f, centerY) - a;
            const float t =
                lengthSquared > 0.0f ? std::clamp(GfDot(offset, along) / lengthSquared, 0.0f, 1.0f) : 0.0f;
            float distance = (offset - along * t).GetLength();
            float inside = 1.0f;  // how much of the pixel lies between square ends
            if (flat)
            {
                const float s = GfDot(offset, along) / length;
                inside = (piece.flatEnd ? std::min(s + 0.5f, length) : s + 0.5f) -
                         (piece.flatStart ? std::max(s - 0.5f, 0.0f) : s - 0.5f);
                if (inside <= 0.0f)
                    continue;
                // Beyond a square end the distance is still the one across the line.
                if ((piece.flatStart && s < 0.0f) || (piece.flatEnd && s > length))
                    distance = std::abs(offset[0] * along[1] - offset[1] * along[0]) / length;
            }
            const float halfWidth = 0.5f * (piece.a->width + (piece.b->width - piece.a->width) * t);
            // How much of a pixel's width, across the line, lies inside it.
            const float across = std::min(distance + 0.5f, halfWidth) - std::max(distance - 0.5f, -halfWidth);
            float coverage = pencil ? float(touchAt(*pencil, double(distance), 2.0 * double(halfWidth), double(piece.usual)))
                                    : std::min(across, 1.0f);
            coverage *= inside;
            if (piece.start)
                coverage *= insideEnd(a + offset, piece.start->p, piece.start[1].p);
            if (piece.end)
                coverage *= insideEnd(a + offset, piece.end->p, piece.end[-1].p);
            if (coverage <= 0.0f)
                continue;
            float& covered = layer->at(x, y);
            if (pencil && coverage > covered)
            {
                const float side = length > 0.0f ? (along[0] * offset[1] - along[1] * offset[0]) / length : 0.0f;
                layer->marks[layer->index(x, y)] = {piece.a, t, side};
            }
            covered = std::max(covered, coverage);
            const size_t pixel = size_t(y) * size_t(image->width) + size_t(x);
            const float depth = piece.a->depth + (piece.b->depth - piece.a->depth) * t;
            if (distance <= std::max(halfWidth, 0.5f) && inside >= 0.5f && depth < image->depth[pixel])
            {
                image->depth[pixel] = depth;
                image->primId[pixel] = piece.a->primId;
                image->instanceId[pixel] = piece.a->instanceId;
                image->elementId[pixel] = piece.a->elementId;
            }
        }
    }
}

// What a pencil draws on.
struct Ground
{
    const Paper* paper = nullptr;
    std::shared_ptr<const Sheet> sheet;
    std::vector<GrainAnchor> anchors;  // one for each point, if the grain stays on the lines
    const StrokePoint* points = nullptr;

    Height at(int x, int y, const Mark& mark) const
    {
        if (!anchors.empty())
        {
            const size_t a = size_t(mark.a - points);
            if (anchors[a].isSet && anchors[a + 1].isSet)
                return heightOnLine(anchors[a], anchors[a + 1], double(mark.t), double(mark.side), *paper);
        }
        return sheet->at(x, y);
    }
};

// Lays what was drawn over the image, and makes the coverage empty again.
void blend(const StyleLayer& layer, const Ground& ground, Coverage* coverage, Image* image)
{
    const Bounds touched = coverage->touched;
    for (int y = touched.minY; y <= touched.maxY; ++y)
        for (int x = touched.minX; x <= touched.maxX; ++x)
        {
            float& covered = coverage->at(x, y);
            if (covered == 0.0f)
                continue;
            float* color = &image->color[4 * (size_t(y) * size_t(image->width) + size_t(x))];
            float alpha = covered * layer.opacity;
            if (layer.medium == Medium::kPencil)
            {
                const Height height = ground.at(x, y, coverage->marks[coverage->index(x, y)]);
                const double before = double(color[3]);
                const double after = addCoat(before, coatAt(layer.pencil, double(covered), height) * layer.opacity);
                alpha = before < 1.0 ? float((after - before) / (1.0 - before)) : 0.0f;
            }
            for (int i = 0; i < 3; ++i)
                color[i] = layer.color[i] * alpha + color[i] * (1.0f - alpha);
            color[3] = alpha + color[3] * (1.0f - alpha);
            covered = 0.0f;
        }
    coverage->clear();
}

}  // namespace

void rasterize(const Strokes& strokes, const StyleTable& styles, const GfRect2i& window, Image* image)
{
    const Bounds all{std::max(window.GetMinX(), 0), std::max(window.GetMinY(), 0),
                     std::min(window.GetMaxX(), image->width - 1), std::min(window.GetMaxY(), image->height - 1)};
    if (all.minX > all.maxX || all.minY > all.maxY)
        return;
    const std::vector<StyleLayer> layers = styles.layers();
    std::vector<int> layerOf(styles.styles().size(), -1);
    for (size_t layer = 0; layer < layers.size(); ++layer)
        for (const int style : layers[layer].styles)
            layerOf[size_t(style)] = int(layer);
    std::vector<std::vector<uint32_t>> strokesOf(layers.size());
    for (size_t i = 0; i < strokes.strokes.size(); ++i)
        if (layerOf[size_t(strokes.strokes[i].style)] >= 0)
            strokesOf[size_t(layerOf[size_t(strokes.strokes[i].style)])].push_back(uint32_t(i));

    Ground ground{&styles.paper(), nullptr, {}, strokes.points.data()};
    const auto isPencil = [](const StyleLayer& layer) { return layer.medium == Medium::kPencil; };
    if (std::any_of(layers.begin(), layers.end(), isPencil))
    {
        ground.sheet = findSheet(styles.paper());
        if (styles.paper().isOnLines)
            ground.anchors = findGrainAnchors(strokes, styles);
    }

    // Bands of rows, each drawn by one task, so that no two write to one pixel. A band has its
    // pieces in the order of the layers.
    struct Band
    {
        std::vector<Piece> pieces;
        std::vector<std::pair<int, size_t>> layers;  // with the end of its pieces
    };
    std::vector<Band> bands(size_t(image->height + kBandRows - 1) / kBandRows);
    // What comes next goes over what is there.
    const auto endLayer = [&](int layer) {
        for (Band& band : bands)
            if (band.pieces.size() > (band.layers.empty() ? 0 : band.layers.back().second))
                band.layers.push_back({layer, band.pieces.size()});
    };
    for (size_t layer = 0; layer < layers.size(); ++layer)
    {
        size_t line = 0;
        for (const uint32_t index : strokesOf[layer])
        {
            const Stroke& stroke = strokes.strokes[index];
            const StrokePoint &first = strokes.points[stroke.begin], &last = strokes.points[stroke.end - 1];
            if (layers[layer].buildup && stroke.line != line)
                endLayer(int(layer));
            line = stroke.line;
            for (size_t i = stroke.begin; i + 1 < stroke.end; ++i)
            {
                Piece piece{&strokes.points[i], &strokes.points[i + 1], stroke.flatStart && i == stroke.begin,
                            stroke.flatEnd && i + 2 == stroke.end};
                piece.usual = styles.styles()[size_t(stroke.style)].width;
                const float width = std::max(piece.a->width, piece.b->width);
                if (stroke.flatStart && !piece.flatStart && piece.a->distance - first.distance < width)
                    piece.start = &first;
                if (stroke.flatEnd && !piece.flatEnd && last.distance - piece.b->distance < width)
                    piece.end = &last;
                const float reach = 0.5f * std::max(piece.a->width, piece.b->width) + 1.5f;
                const float low = std::min(piece.a->p[1], piece.b->p[1]) - reach;
                const float high = std::max(piece.a->p[1], piece.b->p[1]) + reach;
                if (high < float(all.minY) || low > float(all.maxY + 1))
                    continue;
                const int first = std::max(int(std::floor(low)), all.minY) / kBandRows;
                const int last = std::min(int(std::ceil(high)), all.maxY) / kBandRows;
                for (int band = first; band <= last; ++band)
                    bands[size_t(band)].pieces.push_back(piece);
            }
        }
        endLayer(int(layer));
    }
    WorkParallelForN(
        bands.size(),
        [&](size_t begin, size_t end) {
            for (size_t b = begin; b < end; ++b)
            {
                const Band& band = bands[b];
                if (band.pieces.empty())
                    continue;
                Bounds bounds = all;
                bounds.minY = std::max(bounds.minY, int(b) * kBandRows);
                bounds.maxY = std::min(bounds.maxY, int(b + 1) * kBandRows - 1);
                Coverage coverage(bounds);
                size_t i = 0;
                for (const auto& [layer, last] : band.layers)
                {
                    if (i == last)
                        continue;
                    const StyleLayer& look = layers[size_t(layer)];
                    const Pencil* const pencil = isPencil(look) ? &look.pencil : nullptr;
                    if (pencil && coverage.marks.empty())
                        coverage.marks.resize(coverage.values.size());
                    for (; i < last; ++i)
                        drawPiece(band.pieces[i], pencil, &coverage, image);
                    blend(look, ground, &coverage, image);
                }
            }
        },
        1);
}

}  // namespace ulr
