#include "core/rasterizer.h"

#include "core/feather.h"
#include "core/noise.h"
#include "core/paint.h"
#include "core/pencil.h"
#include "core/smudge.h"
#include "core/spray.h"
#include "core/wash.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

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
    // The points before and after its own, if a piece leads there that no square end cuts off.
    const StrokePoint* before = nullptr;
    const StrokePoint* after = nullptr;
    float usual = 0.0f;  // the width of its style
    // Of its stroke, for paint: the distance of its first point, its length, and what tells its brush from others.
    float from = 0.0f, length = 0.0f;
    uint32_t key = 0;
    const Stroke* stroke = nullptr;
};

// How much of a pixel is on the near side of a square end.
float insideEnd(const GfVec2f& pixel, const GfVec2f& end, const GfVec2f& inner)
{
    return std::clamp(GfDot(pixel - end, (inner - end).GetNormalized()) + 0.5f, 0.0f, 1.0f);
}

// Where on a stroke a pixel gets its pencil or its paint from.
struct Mark
{
    const StrokePoint* a = nullptr;
    float t = 0.0f, side = 0.0f;  // part of the way to the next point, and pixels to the side
    // For paint: the piece, and how far its middle is.
    const Piece* piece = nullptr;
    float distance = 0.0f;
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

// Paint that lies on a picture, for the light that falls on it at the end. Nothing here if there is no paint.
struct Relief
{
    std::vector<float> height;  // pixels
    std::vector<float> body;    // how thick it is, whatever its height
    std::vector<float> share;   // how much of the pixel is paint that nothing lies over
    std::vector<float> gloss;

    bool isSet() const { return !height.empty(); }
};

// Whether ink runs out of the lines of a layer.
bool bleeds(const StyleLayer& layer) { return layer.medium == Medium::kInk && layer.bleed > 0.0f; }

// The width up to which the pieces of a line are drawn one over the other.
constexpr float kThin = 3.0f;
constexpr float kSpare = 0.01f;  // for rounding, in pixels

// What to draw of a piece: all that is close to it, only what is beside it, or one of its round ends.
enum class Part { kAll, kMiddle, kStart, kEnd };

// The columns of a row in which pixels are on one side of a line through a point, or closer to it than `spare`.
struct Columns
{
    float first, last;

    void cut(const GfVec2f& point, const GfVec2f& side, float spare, float centerY)
    {
        const float length = side.GetLength(), beyond = (centerY - point[1]) * side[1] + spare * length;
        if (length == 0.0f)
            return;
        if (std::abs(side[0]) <= 1e-6f * length)
        {
            if (beyond < 0.0f)
                last = first - 1.0f;
            return;
        }
        const float border = point[0] - beyond / side[0] - 0.5f;
        if (side[0] > 0.0f)
            first = std::max(first, std::ceil(border));
        else
            last = std::min(last, std::floor(border));
    }
};

// How far beside a round end a pixel may still get more from it than from the piece that goes on to another point.
// Along that piece it gets closer, but the line may get thinner sooner.
float spareOf(const StrokePoint& end, const StrokePoint& other, float reach)
{
    const float thinner = 0.5f * (end.width - other.width), length = (other.p - end.p).GetLength();
    if (thinner <= 0.0f)
        return kSpare;
    // The line reaches as far from the end as from the place next to the pixel where this many times the pixel's
    // distance lies between them.
    const float slope = thinner / std::max(length, 1e-6f);
    return kSpare + reach * (slope < 0.4f ? 2.0f * slope / (1.0f - slope * slope) : 1.0f);
}

void drawPart(const Piece& piece, const StyleLayer& look, Part part, Coverage* layer, Image* image)
{
    const Pencil* const pencil = stickOf(look);
    const bool isSpray = look.medium == Medium::kAirbrush;
    const bool isBrush = look.medium == Medium::kOil || look.medium == Medium::kWatercolor;
    const Bounds& bounds = layer->all;
    const GfVec2f a = piece.a->p, along = piece.b->p - a;
    const float lengthSquared = along.GetLengthSq();
    const float length = std::sqrt(lengthSquared);
    const float widest = 0.5f * std::max(piece.a->width, piece.b->width);
    const float runs = bleeds(look) ? look.bleed * piece.usual : 0.0f;
    const float reach = widest + std::max(runs, 0.5f);  // half a pixel is the filter
    const bool flat = (piece.flatStart || piece.flatEnd) && length > 0.0f;

    // An end is what is close to its point.
    const GfVec2f from = part == Part::kEnd ? piece.b->p : a, to = part == Part::kStart ? a : piece.b->p;
    const GfVec2f way = to - from;
    // The piece on the other side of an end, and how far the end reaches beside it.
    const StrokePoint* const other = part == Part::kStart ? piece.before : part == Part::kEnd ? piece.after : nullptr;
    const float spare = other ? spareOf(part == Part::kStart ? *piece.a : *piece.b, *other, reach) : 0.0f;
    // The piece before draws the wedge between the two.
    if (part == Part::kStart && other && spare <= kSpare)
        return;
    const int firstRow = std::max(bounds.minY, int(std::floor(std::min(from[1], to[1]) - reach)));
    const int lastRow = std::min(bounds.maxY, int(std::ceil(std::max(from[1], to[1]) + reach)));
    for (int y = firstRow; y <= lastRow; ++y)
    {
        // Only the part of the line that is near this row: a long diagonal has a large box.
        const float centerY = float(y) + 0.5f;
        float t0 = 0.0f, t1 = 1.0f;
        if (std::abs(way[1]) > 1e-6f)
        {
            t0 = (centerY - reach - from[1]) / way[1];
            t1 = (centerY + reach - from[1]) / way[1];
            if (t0 > t1)
                std::swap(t0, t1);
            t0 = std::max(t0, 0.0f);
            t1 = std::min(t1, 1.0f);
            if (t0 > t1)
                continue;
        }
        const float x0 = from[0] + way[0] * t0, x1 = from[0] + way[0] * t1;
        Columns columns{std::max(float(bounds.minX), std::floor(std::min(x0, x1) - reach)),
                        std::min(float(bounds.maxX), std::ceil(std::max(x0, x1) + reach))};
        if (part == Part::kMiddle || part == Part::kEnd)
            columns.cut(from, along, kSpare, centerY);
        if (part == Part::kMiddle || part == Part::kStart)
            columns.cut(to, -along, kSpare, centerY);
        if (other)
            columns.cut(from, from - other->p, spare, centerY);
        if (columns.first > columns.last)
            continue;
        const int firstColumn = int(columns.first), lastColumn = int(columns.last);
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
            if (isSpray)
                coverage *= float(mistAt(look.spray, double(distance), double(halfWidth)));
            if (runs > 0.0f && coverage < 1.0f && distance > 0.0f)
            {
                // A thin line has less ink to lose.
                const double beyond = double(distance - halfWidth), ink = std::min(2.0 * double(halfWidth), 1.0);
                // Often there is more already, from the pieces beside it.
                if (double(layer->at(x, y)) < ink * mostFeatherAt(beyond, double(runs)))
                {
                    const GfVec2f middle = a + along * t;
                    const GfVec2f border = middle + (a + offset - middle) * (halfWidth / distance);
                    coverage = std::max(coverage, float(ink * featherAt(border, beyond, double(runs), piece.key)));
                }
            }
            coverage *= inside;
            if (piece.start)
                coverage *= insideEnd(a + offset, piece.start->p, piece.start[1].p);
            if (piece.end)
                coverage *= insideEnd(a + offset, piece.end->p, piece.end[-1].p);
            if (coverage <= 0.0f)
                continue;
            float& covered = layer->at(x, y);
            // A pencil is where it presses most, and a spray where most of it arrives. Paint covers all of its width alike: it is from the nearest piece.
            Mark* const mark = pencil || isBrush || isSpray ? &layer->marks[layer->index(x, y)] : nullptr;
            if (pencil || isSpray ? coverage > covered : isBrush && (covered == 0.0f || distance < mark->distance))
            {
                const float side = length > 0.0f ? (along[0] * offset[1] - along[1] * offset[0]) / length : 0.0f;
                *mark = {piece.a, t, side, &piece, distance};
            }
            covered = std::max(covered, coverage);
            const size_t pixel = size_t(y) * size_t(image->width) + size_t(x);
            const float depth = piece.a->depth + (piece.b->depth - piece.a->depth) * t;
            if (!piece.stroke->isFilling && distance <= std::max(halfWidth, 0.5f) && inside >= 0.5f &&
                depth < image->depth[pixel])
            {
                image->depth[pixel] = depth;
                const bool isReflection = piece.a->mirror[0] >= 0;
                image->primId[pixel] = isReflection ? piece.a->mirror[0] : piece.a->primId;
                image->instanceId[pixel] = isReflection ? piece.a->mirror[1] : piece.a->instanceId;
                image->elementId[pixel] = isReflection ? piece.a->mirror[2] : piece.a->elementId;
            }
        }
    }
}

void drawPiece(const Piece& piece, const StyleLayer& look, Coverage* layer, Image* image)
{
    const bool isCut = piece.flatStart || piece.flatEnd || piece.start || piece.end;
    // Ink that runs out of a line does so from all of it.
    if (isCut || bleeds(look) || std::max(piece.a->width, piece.b->width) <= kThin || piece.a->p == piece.b->p)
        return drawPart(piece, look, Part::kAll, layer, image);
    // Pieces of a wide line are short, and most of a round end is beside the pieces next to it, where they are closer.
    // What is left of it is the wedge between them, and more where the line gets thinner.
    drawPart(piece, look, Part::kMiddle, layer, image);
    drawPart(piece, look, Part::kEnd, layer, image);
    drawPart(piece, look, Part::kStart, layer, image);
}

// What a pencil or a brush draws on.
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

// Where a layer goes when it is drawn: over the picture's colors, or what waits there to be rubbed. That also
// takes how far it spreads, in pixels, times how much of a pixel it covers.
struct Target
{
    std::vector<float>* color;
    std::vector<float>* reach = nullptr;
};

// How high a crayon's wax stands where it is thickest, in pixels of the reference.
constexpr float kWaxHeight = 0.8f;

// Lays what was drawn of a stroke, or of several of one color, over the target, and makes the coverage empty again. Watercolor goes to the wash, as the
// pigment `slot` of its coat: it is not in the picture before it has dried.
void blend(const StyleLayer& layer, const Stroke& stroke, const Ground& ground, Coverage* coverage, const Image& image,
           const Target& target, Relief* relief, Wash* wash, size_t slot)
{
    const Bounds touched = coverage->touched;
    const GfVec3f own = stroke.color.value_or(layer.color), mixColor = stroke.mixColor.value_or(layer.oil.mixColor);
    // What is said in pixels of the reference is this many times as large here.
    const double scale = double(ground.paper->scale);
    for (int y = touched.minY; y <= touched.maxY; ++y)
        for (int x = touched.minX; x <= touched.maxX; ++x)
        {
            float& covered = coverage->at(x, y);
            if (covered == 0.0f)
                continue;
            if (layer.medium == Medium::kWatercolor)
            {
                const Mark& mark = coverage->marks[coverage->index(x, y)];
                BrushTouch touch;
                touch.along = double(mark.a->distance + (mark.a[1].distance - mark.a->distance) * mark.t -
                                     mark.piece->from);
                touch.length = double(mark.piece->length);
                touch.side = double(mark.side);
                touch.half = 0.5 * double(mark.a->width + (mark.a[1].width - mark.a->width) * mark.t);
                touch.usual = double(mark.piece->usual);
                touch.distance = double(mark.distance);
                touch.coverage = double(covered);
                touch.scale = scale;
                touch.key = mark.piece->key;
                wash->lay(x, y, slot, layer.watercolor, double(layer.opacity), touch);
                covered = 0.0f;
                continue;
            }
            const size_t pixel = size_t(y) * size_t(image.width) + size_t(x);
            float* color = &(*target.color)[4 * pixel];
            float alpha = covered * layer.opacity;
            GfVec3f paint = own;
            if (layer.medium == Medium::kPencil)
            {
                const Height height = ground.at(x, y, coverage->marks[coverage->index(x, y)]);
                const double before = double(color[3]);
                const double after = addCoat(before, coatAt(layer.pencil, double(covered), height) * layer.opacity);
                alpha = before < 1.0 ? float((after - before) / (1.0 - before)) : 0.0f;
            }
            else if (layer.medium == Medium::kPastel)
            {
                // It hides what it covers, whatever lies there.
                const Mark& mark = coverage->marks[coverage->index(x, y)];
                const double half = 0.5 * double(mark.a->width + (mark.a[1].width - mark.a->width) * mark.t);
                const double along =
                    double(mark.a->distance + (mark.a[1].distance - mark.a->distance) * mark.t - mark.piece->from);
                const double touch = double(covered) * streakAt(along / scale, double(mark.side) / std::max(half, 1e-3),
                                                                mark.piece->key);
                alpha = float(coatAt(layer.pastel, std::min(touch, 0.99), ground.at(x, y, mark))) * layer.opacity;
            }
            else if (layer.medium == Medium::kAirbrush)
            {
                const Piece& piece = *coverage->marks[coverage->index(x, y)].piece;
                alpha = float(hiddenAt(layer.spray, double(covered), x, y, double(piece.usual), piece.key, scale)) *
                        layer.opacity;
            }
            else if (layer.medium == Medium::kCrayon)
            {
                const Mark& mark = coverage->marks[coverage->index(x, y)];
                const double half = 0.5 * double(mark.a->width + (mark.a[1].width - mark.a->width) * mark.t);
                const double along =
                    double(mark.a->distance + (mark.a[1].distance - mark.a->distance) * mark.t - mark.piece->from);
                const double touch = double(covered) * streakAt(along / scale, double(mark.side) / std::max(half, 1e-3),
                                                                mark.piece->key);
                const WaxDab dab = waxAt(layer.crayon, std::min(touch, 0.99), ground.at(x, y, mark),
                                         double(relief->body[pixel]), x, y, scale);
                alpha = float(dab.cover) * layer.opacity;
                if (color[3] > 0.0f)
                    paint = waxColor(paint, GfVec3f(color[0], color[1], color[2]) / color[3], double(color[3]));
                const float thick = float(dab.thick) * layer.opacity;
                relief->height[pixel] += kWaxHeight * float(scale) * layer.wax.relief * thick;
                relief->body[pixel] += 0.5f * thick;
                relief->gloss[pixel] += (layer.wax.gloss - relief->gloss[pixel]) * alpha;
                relief->share[pixel] += (1.0f - relief->share[pixel]) * alpha;
            }
            else if (layer.medium == Medium::kOil)
            {
                const Mark& mark = coverage->marks[coverage->index(x, y)];
                const Piece& piece = *mark.piece;
                BrushPlace place;
                place.along = double(mark.a->distance + (mark.a[1].distance - mark.a->distance) * mark.t - piece.from);
                place.length = double(piece.length);
                place.side = double(mark.side);
                place.half = 0.5 * double(mark.a->width + (mark.a[1].width - mark.a->width) * mark.t);
                place.usual = double(piece.usual);
                place.scale = scale;
                place.key = piece.key;
                const Dab dab = oilAt(layer.oil, place, ground.at(x, y, mark), double(covered));
                alpha = float(dab.cover) * layer.opacity;
                paint = oilColor(mixColor, own, dab);
                // A coat lies on the one below, which it presses down where it covers it.
                const float thick = float(dab.thick) * layer.opacity;
                relief->height[pixel] = relief->height[pixel] * (1.0f - 0.5f * alpha) +
                                        float(reliefOf(layer.oil, double(thick), double(piece.usual)));
                relief->body[pixel] = relief->body[pixel] * (1.0f - 0.5f * alpha) + thick;
                relief->gloss[pixel] += (layer.oil.gloss - relief->gloss[pixel]) * alpha;
                relief->share[pixel] += (1.0f - relief->share[pixel]) * alpha;
            }
            if (target.reach)
            {
                const float reach = 0.5f * layer.smudge.length * coverage->marks[coverage->index(x, y)].piece->usual;
                float& before = (*target.reach)[pixel];
                before = reach * alpha + before * (1.0f - alpha);
            }
            else if (!hasBody(layer) && relief->isSet())
                relief->share[pixel] *= 1.0f - alpha;
            for (int i = 0; i < 3; ++i)
                color[i] = paint[i] * alpha + color[i] * (1.0f - alpha);
            color[3] = alpha + color[3] * (1.0f - alpha);
            covered = 0.0f;
        }
    coverage->clear();
}

// How much dust hides a part of a pixel, and the other way around. What looks solid holds more than it needs to, so
// a line that loses some of it stays dark.
constexpr float kMostHidden = 0.995f;
float dustFor(float hidden) { return -std::log(1.0f - std::min(hidden, kMostHidden)); }
float hiddenBy(float dust) { return 1.0f - std::exp(-dust); }

// Rubs what waits in the target with a finger, and lays it over the picture.
void rub(float amount, const Target& target, const Ground& ground, const Bounds& all, Image* image, Relief* relief)
{
    const size_t width = size_t(image->width);
    Dust dust(all.maxX - all.minX + 1, all.maxY - all.minY + 1);
    WorkParallelForN(size_t(dust.height), [&](size_t begin, size_t end) {
        for (int y = int(begin); y < int(end); ++y)
            for (int x = 0; x < dust.width; ++x)
            {
                const size_t pixel = size_t(y + all.minY) * width + size_t(x + all.minX);
                const float* const own = &(*target.color)[4 * pixel];
                if (!(own[3] > 0.0f))
                    continue;
                float* const loose = dust.at(x, y);
                const float share = amount * dustFor(own[3]) / own[3];
                for (int i = 0; i < 4; ++i)
                    loose[i] = share * own[i];
                loose[4] = share * (*target.reach)[pixel];
            }
    });
    spread(&dust);
    WorkParallelForN(size_t(dust.height), [&](size_t begin, size_t end) {
        for (int y = int(begin); y < int(end); ++y)
            for (int x = 0; x < dust.width; ++x)
            {
                const int column = x + all.minX, row = y + all.minY;
                const size_t pixel = size_t(row) * width + size_t(column);
                const float* const loose = dust.at(x, y);
                const float* const own = &(*target.color)[4 * pixel];
                // A finger reaches the hollows, but the bumps still take more.
                const float part = float(0.6 + 0.8 * partBelow(ground.sheet->at(column, row)));
                const float kept = own[3] > 0.0f ? (1.0f - amount) * dustFor(own[3]) / own[3] : 0.0f;
                const float lies = part * loose[3] + kept * own[3];
                if (!(lies > 0.0f))
                    continue;
                const float alpha = hiddenBy(lies);
                float* const color = &image->color[4 * pixel];
                for (int i = 0; i < 3; ++i)
                    color[i] = (part * loose[i] + kept * own[i]) / lies * alpha + color[i] * (1.0f - alpha);
                color[3] = alpha + color[3] * (1.0f - alpha);
                if (relief->isSet())
                    relief->share[pixel] *= 1.0f - alpha;
            }
    });
}

// Halfway between that and the eye, for what shines.
const GfVec3f kShine = (kLight + GfVec3f(0.0f, 0.0f, 1.0f)).GetNormalized();
// How deep the bumps of a sheet are, as a part of their size, and how thick the paint is that buries them.
constexpr float kSheetDepth = 0.02f, kBuried = 2.5f;
// How much of the light comes from that side, and not from everywhere, and how small what shines is.
constexpr float kDirect = 0.5f, kShineSize = 30.0f;

// How bright a surface is that rises by `slope` for each pixel, where a flat one is 1, and how much more it
// shines than a flat one.
float lightOn(const GfVec2f& slope, float* shine)
{
    const GfVec3f normal = GfVec3f(-slope[0], -slope[1], 1.0f).GetNormalized();
    if (shine)
        *shine = std::max(std::pow(std::max(GfDot(normal, kShine), 0.0f), kShineSize) -
                              std::pow(kShine[2], kShineSize), 0.0f);
    return 1.0f + kDirect * (std::max(GfDot(normal, kLight), 0.0f) / kLight[2] - 1.0f);
}

}  // namespace

float sheetDepth(const Paper& paper) { return kSheetDepth * float(paper.bump()); }

float sheetLight(const Sheet& sheet, float depth, int x, int y)
{
    const GfVec2f slope(0.5f * depth * float(sheet.at(x + 1, y).height - sheet.at(x - 1, y).height),
                        0.5f * depth * float(sheet.at(x, y + 1).height - sheet.at(x, y - 1).height));
    return lightOn(slope, nullptr);
}

namespace {

// Lays the dry wash under a picture, and under that the sheet if it is to be seen. Watercolor filters the light
// that the paper sends back, each color by itself. Without the sheet there is only one number for what is behind
// a pixel: the wash then has the colors it would have on the paper, and covers what it would darken most.
void layWash(const Wash& wash, const Paper& paper, const Sheet& sheet, const Bounds& all, Image* image)
{
    const float depth = sheetDepth(paper);
    WorkParallelForN(size_t(all.maxY - all.minY + 1), [&](size_t begin, size_t end) {
        for (int y = all.minY + int(begin); y < all.minY + int(end); ++y)
            for (int x = all.minX; x <= all.maxX; ++x)
            {
                float* color = &image->color[4 * (size_t(y) * size_t(image->width) + size_t(x))];
                const float open = 1.0f - color[3];
                if (open <= 0.0f)
                    continue;
                GfVec3f reflect(0.0f), through(1.0f);
                const bool hasPigment = wash.colorAt(x, y, &reflect, &through);
                if (!hasPigment && !paper.show)
                    continue;
                const float bright = paper.show ? sheetLight(sheet, depth, x, y) : 1.0f;
                float passes[3], least = 1.0f;
                GfVec3f below;
                for (int i = 0; i < 3; ++i)
                {
                    below[i] = std::clamp(paper.color[i] * bright, 0.0f, 1.0f);
                    passes[i] = through[i] * through[i] / (1.0f - reflect[i] * below[i]);
                    least = std::min(least, passes[i]);
                }
                if (paper.show)
                {
                    for (int i = 0; i < 3; ++i)
                        color[i] += open * std::clamp(reflect[i] + passes[i] * below[i], 0.0f, 1.0f);
                    color[3] = 1.0f;
                    continue;
                }
                const float covers = std::clamp(1.0f - least, 0.0f, 1.0f);
                for (int i = 0; i < 3; ++i)
                    color[i] += open * std::clamp(reflect[i] + (passes[i] - least) * below[i], 0.0f, covers);
                color[3] += open * covers;
            }
    });
}

// Lights the paint: it stands on the picture, and what stands shows by its bright and dark sides.
void light(const Relief& relief, const Ground& ground, const Bounds& all, Image* image)
{
    const size_t width = size_t(image->width);
    const float depth = sheetDepth(*ground.paper);
    WorkParallelForN(size_t(all.maxY - all.minY + 1), [&](size_t begin, size_t end) {
        for (int y = all.minY + int(begin); y < all.minY + int(end); ++y)
            for (int x = all.minX; x <= all.maxX; ++x)
            {
                const size_t pixel = size_t(y) * width + size_t(x);
                float* color = &image->color[4 * pixel];
                const float share = relief.share[pixel];
                if (share <= 0.0f || color[3] <= 0.0f)
                    continue;
                // The paint's surface, on a ground that thin paint still shows.
                const auto surface = [&](int column, int row) {
                    const size_t at = size_t(std::clamp(row, 0, image->height - 1)) * width +
                                      size_t(std::clamp(column, 0, image->width - 1));
                    return relief.height[at] +
                           depth * ground.sheet->at(column, row).height * std::exp(-kBuried * relief.body[at]);
                };
                const GfVec2f slope(0.5f * (surface(x + 1, y) - surface(x - 1, y)),
                                    0.5f * (surface(x, y + 1) - surface(x, y - 1)));
                float shine = 0.0f;
                const float bright = lightOn(slope, &shine);
                // Only the paint, not what lies over it or shows beside it.
                const float part = std::min(share / color[3], 1.0f);
                for (int i = 0; i < 3; ++i)
                    color[i] = std::clamp(
                        color[i] * (1.0f + part * (bright - 1.0f)) + share * relief.gloss[pixel] * shine, 0.0f, color[3]);
            }
    });
}

// Makes a layer for each color that strokes of one in watercolor have: a color is a pigment there.
void splitWashes(const Strokes& strokes, std::vector<StyleLayer>* layers, std::vector<std::vector<uint32_t>>* strokesOf)
{
    const auto hasOwn = [&](uint32_t index) { return strokes.strokes[index].color.has_value(); };
    std::vector<StyleLayer> split;
    std::vector<std::vector<uint32_t>> splitStrokes;
    for (size_t i = 0; i < layers->size(); ++i)
    {
        const StyleLayer& layer = (*layers)[i];
        std::vector<uint32_t>& all = (*strokesOf)[i];
        if (layer.medium != Medium::kWatercolor || std::none_of(all.begin(), all.end(), hasOwn))
        {
            split.push_back(layer);
            splitStrokes.push_back(std::move(all));
            continue;
        }
        std::map<std::array<float, 3>, size_t> known;
        for (const uint32_t index : all)
        {
            const GfVec3f color = strokes.strokes[index].color.value_or(layer.color);
            const auto [found, isNew] = known.emplace(std::array<float, 3>{color[0], color[1], color[2]}, split.size());
            if (isNew)
            {
                split.push_back(layer);
                split.back().color = color;
                splitStrokes.emplace_back();
            }
            splitStrokes[found->second].push_back(index);
        }
    }
    *layers = std::move(split);
    *strokesOf = std::move(splitStrokes);
}

}  // namespace

bool rasterize(const Strokes& strokes, const StyleTable& styles, const GfRect2i& window, Image* image,
               const std::function<bool()>& cancelled)
{
    const Bounds all{std::max(window.GetMinX(), 0), std::max(window.GetMinY(), 0),
                     std::min(window.GetMaxX(), image->width - 1), std::min(window.GetMaxY(), image->height - 1)};
    if (all.minX > all.maxX || all.minY > all.maxY)
        return true;
    std::vector<StyleLayer> layers = styles.layers();
    std::vector<int> layerOf(styles.styles().size(), -1);
    for (size_t layer = 0; layer < layers.size(); ++layer)
        for (const int style : layers[layer].styles)
            layerOf[size_t(style)] = int(layer);
    std::vector<std::vector<uint32_t>> strokesOf(layers.size());
    for (size_t i = 0; i < strokes.strokes.size(); ++i)
        if (layerOf[size_t(strokes.strokes[i].style)] >= 0)
            strokesOf[size_t(layerOf[size_t(strokes.strokes[i].style)])].push_back(uint32_t(i));
    splitWashes(strokes, &layers, &strokesOf);

    Ground ground{&styles.paper(), nullptr, {}, strokes.points.data()};
    // What needs to know where on a stroke a pixel is, and what feels the paper.
    const auto hasMarks = [](const StyleLayer& layer) { return layer.medium != Medium::kInk; };
    const auto feelsPaper = [](const StyleLayer& layer) {
        return layer.medium != Medium::kInk && layer.medium != Medium::kAirbrush;
    };
    const auto isWash = [](const StyleLayer& layer) { return layer.medium == Medium::kWatercolor; };
    const auto isRubbed = [](const StyleLayer& layer) { return isDust(layer) && layer.smudge.amount > 0.0f; };
    if (std::any_of(layers.begin(), layers.end(), feelsPaper))
    {
        ground.sheet = findSheet(styles.paper());
        if (styles.paper().isOnLines)
            ground.anchors = findGrainAnchors(strokes, styles);
    }
    Relief relief;
    if (std::any_of(layers.begin(), layers.end(), hasBody<StyleLayer>))
    {
        const size_t pixels = size_t(image->width) * size_t(image->height);
        relief.height.assign(pixels, 0.0f);
        relief.body.assign(pixels, 0.0f);
        relief.share.assign(pixels, 0.0f);
        relief.gloss.assign(pixels, 0.0f);
    }
    // A brush for each stroke, the same one whenever the stroke begins on the same edge of the same shape.
    std::map<uint32_t, uint32_t> brushes;

    // Bands of rows, each drawn by one task, so that no two write to one pixel. A band has its
    // pieces in the order of the layers.
    struct Band
    {
        std::vector<Piece> pieces;
        std::vector<std::pair<int, size_t>> layers;  // with the end of its pieces
    };
    // Draws some of the layers. Those in watercolor go to the wash, each as the pigment its slot says.
    const auto draw = [&](const std::vector<char>& isWanted, const Target& target, Wash* wash,
                          const std::vector<size_t>& slots) {
    std::vector<Band> bands(size_t(image->height + kBandRows - 1) / kBandRows);
    // What comes next goes over what is there.
    const auto endLayer = [&](int layer) {
        for (Band& band : bands)
            if (band.pieces.size() > (band.layers.empty() ? 0 : band.layers.back().second))
                band.layers.push_back({layer, band.pieces.size()});
    };
    for (size_t layer = 0; layer < layers.size(); ++layer)
    {
        if (!isWanted[layer])
            continue;
        size_t line = 0;
        std::optional<GfVec3f> color, mixColor;
        for (const uint32_t index : strokesOf[layer])
        {
            const Stroke& stroke = strokes.strokes[index];
            const StrokePoint &first = strokes.points[stroke.begin], &last = strokes.points[stroke.end - 1];
            if ((layers[layer].buildup && stroke.line != line) || stroke.color != color || stroke.mixColor != mixColor)
                endLayer(int(layer));
            line = stroke.line;
            color = stroke.color;
            mixColor = stroke.mixColor;
            const LineStyle& style = styles.styles()[size_t(stroke.style)];
            uint32_t key = 0;
            if ((hasMarks(layers[layer]) && layers[layer].medium != Medium::kPencil) || bleeds(layers[layer]))
            {
                key = scramble(scramble(scramble(uint32_t(first.primId)) + uint32_t(first.instanceId)) +
                               uint32_t(first.elementId)) +
                      uint32_t(style.seed) * 0x2545f491u;
                // A line keeps its brush whether it is in a mirror as well or not.
                if (first.mirror[0] >= 0)
                    key = scramble(key + 1u);
                key = stroke.brush ? scramble(key + stroke.brush) : key + brushes[key]++ * 0x9e3779b9u;
            }
            // The square ends that are close to the piece that begins at a point, but not its own.
            const auto widthOf = [&](size_t i) {
                return std::max(strokes.points[i].width, strokes.points[i + 1].width);
            };
            const auto startOf = [&](size_t i) {
                const float gone = strokes.points[i].distance - first.distance;
                return stroke.flatStart && i > stroke.begin && gone < widthOf(i) ? &first : nullptr;
            };
            const auto endOf = [&](size_t i) {
                const float left = last.distance - strokes.points[i + 1].distance;
                return stroke.flatEnd && i + 2 < stroke.end && left < widthOf(i) ? &last : nullptr;
            };
            const auto isCut = [&](size_t i) {
                return (stroke.flatStart && i == stroke.begin) || (stroke.flatEnd && i + 2 == stroke.end) ||
                       startOf(i) || endOf(i);
            };
            for (size_t i = stroke.begin; i + 1 < stroke.end; ++i)
            {
                Piece piece{&strokes.points[i], &strokes.points[i + 1], stroke.flatStart && i == stroke.begin,
                            stroke.flatEnd && i + 2 == stroke.end};
                piece.usual = style.width;
                piece.from = first.distance;
                piece.length = last.distance - first.distance;
                piece.key = key;
                piece.stroke = &stroke;
                piece.start = startOf(i);
                piece.end = endOf(i);
                // A closed stroke goes on where it begins.
                const size_t back = i > stroke.begin ? i - 1 : stroke.end - 2;
                const size_t next = i + 2 < stroke.end ? i + 1 : stroke.begin;
                if ((i > stroke.begin || stroke.closed) && !isCut(back))
                    piece.before = &strokes.points[back];
                if ((i + 2 < stroke.end || stroke.closed) && !isCut(next))
                    piece.after = &strokes.points[next + 1];
                const float reach = 0.5f * std::max(piece.a->width, piece.b->width) + 1.5f +
                                    (bleeds(layers[layer]) ? layers[layer].bleed * style.width : 0.0f);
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
                    if (hasMarks(look) && coverage.marks.empty())
                        coverage.marks.resize(coverage.values.size());
                    const Stroke& stroke = *band.pieces[i].stroke;
                    for (; i < last; ++i)
                        drawPiece(band.pieces[i], look, &coverage, image);
                    blend(look, stroke, ground, &coverage, *image, target, &relief, wash, slots[size_t(layer)]);
                }
            }
        },
        1);
    };

    // Everything but watercolor, which lies under it and is laid there at the end.
    std::vector<char> isWanted(layers.size());
    std::vector<size_t> slots(layers.size(), 0);
    const Target picture{&image->color};
    std::vector<float> waiting, reach;
    for (size_t first = 0; first < layers.size();)
    {
        // Layers go on the picture together until one is to be rubbed. What is rubbed alike is rubbed at once, so
        // its colors run into each other.
        const StyleLayer& look = layers[first];
        const bool rubs = isRubbed(look);
        std::fill(isWanted.begin(), isWanted.end(), 0);
        size_t last = first;
        for (; last < layers.size(); ++last)
        {
            const StyleLayer& layer = layers[last];
            if (isWash(layer))
                continue;
            if (last > first && (isRubbed(layer) != rubs || (rubs && layer.smudge.amount != look.smudge.amount)))
                break;
            isWanted[last] = !strokesOf[last].empty();
        }
        const bool isEmpty = std::find(isWanted.begin(), isWanted.end(), 1) == isWanted.end();
        first = last;
        if (isEmpty)
            continue;
        if (!rubs)
        {
            draw(isWanted, picture, nullptr, slots);
            continue;
        }
        if (cancelled && cancelled())
            return false;
        waiting.assign(image->color.size(), 0.0f);
        reach.assign(image->color.size() / 4, 0.0f);
        const Target loose{&waiting, &reach};
        draw(isWanted, loose, nullptr, slots);
        rub(look.smudge.amount, loose, ground, all, image, &relief);
    }
    if (relief.isSet())
        light(relief, ground, all, image);

    std::vector<size_t> washes;
    for (size_t layer = 0; layer < layers.size(); ++layer)
        if (isWash(layers[layer]) && !strokesOf[layer].empty())
            washes.push_back(layer);
    if (washes.empty())
    {
        if (styles.paper().show)
            laySheet(styles.paper(), window, image);
        return true;
    }
    Wash wash(ground.sheet, all.minX, all.minY, all.maxX, all.maxY);
    for (size_t first = 0; first < washes.size();)
    {
        // A coat: a layer, and those after it that are laid while it is wet. Layers with one pigment share it.
        std::vector<Pigment> pigments;
        std::vector<std::pair<GfVec3f, float>> known;
        std::fill(isWanted.begin(), isWanted.end(), 0);
        size_t last = first;
        for (; last < washes.size(); ++last)
        {
            const StyleLayer& layer = layers[washes[last]];
            if (last > first && !layer.watercolor.wetInWet)
                break;
            const std::pair<GfVec3f, float> look(layer.color, layer.watercolor.granulation);
            const size_t slot = size_t(std::find(known.begin(), known.end(), look) - known.begin());
            if (slot == known.size())
            {
                if (known.size() == Wash::kMostPigments)
                    break;
                known.push_back(look);
                pigments.push_back(pigmentOf(layer.color, layer.watercolor.granulation));
            }
            slots[washes[last]] = slot;
            isWanted[washes[last]] = 1;
        }
        wash.begin(pigments);
        draw(isWanted, picture, &wash, slots);
        if (!wash.dry(cancelled))
            return false;
        first = last;
    }
    layWash(wash, styles.paper(), *ground.sheet, all, image);
    return true;
}

void laySheet(const Paper& paper, const GfRect2i& window, Image* image)
{
    const Bounds all{std::max(window.GetMinX(), 0), std::max(window.GetMinY(), 0),
                     std::min(window.GetMaxX(), image->width - 1), std::min(window.GetMaxY(), image->height - 1)};
    if (all.minX > all.maxX || all.minY > all.maxY)
        return;
    const std::shared_ptr<const Sheet> sheet = findSheet(paper);
    const float depth = sheetDepth(paper);
    WorkParallelForN(size_t(all.maxY - all.minY + 1), [&](size_t begin, size_t end) {
        for (int y = all.minY + int(begin); y < all.minY + int(end); ++y)
            for (int x = all.minX; x <= all.maxX; ++x)
            {
                float* color = &image->color[4 * (size_t(y) * size_t(image->width) + size_t(x))];
                const float open = 1.0f - color[3];
                if (open <= 0.0f)
                    continue;
                const float bright = sheetLight(*sheet, depth, x, y);
                for (int i = 0; i < 3; ++i)
                    color[i] += open * std::clamp(paper.color[i] * bright, 0.0f, 1.0f);
                color[3] = 1.0f;
            }
    });
}

}  // namespace usdcc_npr
