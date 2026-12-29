#include "ways.h"

#include "core/hand.h"
#include "core/noise.h"

#include <pxr/imaging/hio/image.h>

#include <chrono>
#include <cstring>
#include <functional>

using namespace pxr;
using namespace usdcc_npr;

const std::map<std::string, Palette> kPalettes = {
    {"shimmer", {{0.012f, 0.016f, 0.028f}, {0.16f, 0.035f, 0.24f}, {0.74f, 0.07f, 0.36f}, {1.0f, 0.56f, 0.74f}, {1.0f, 0.93f, 0.90f}}},
    {"smoke", {{0.02f, 0.03f, 0.05f}, {0.045f, 0.06f, 0.11f}, {0.25f, 0.29f, 0.38f}, {0.80f, 0.78f, 0.72f}, {1.0f, 0.75f, 0.35f}}},
    {"fire", {{0.01f, 0.01f, 0.015f}, {0.06f, 0.03f, 0.04f}, {0.55f, 0.10f, 0.02f}, {1.0f, 0.45f, 0.05f}, {1.0f, 0.92f, 0.6f}}},
};

const GfVec3f kSheet(0.93f, 0.92f, 0.87f);

double now()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

namespace {

const GfVec3f kInk(0.02f, 0.02f, 0.03f);

}  // namespace

float fromLinear(float v) { return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f; }

// Over a ground of one color. The picture's rows count from the bottom, a file's from the top.
bool writePicture(const std::string& path, const Image& image, const GfVec3f& ground)
{
    std::vector<unsigned char> data(size_t(image.width) * size_t(image.height) * 3);
    for (int y = 0; y < image.height; ++y)
        for (int x = 0; x < image.width; ++x)
        {
            const float* in = &image.color[4 * (size_t(image.height - 1 - y) * size_t(image.width) + size_t(x))];
            unsigned char* out = &data[3 * (size_t(y) * size_t(image.width) + size_t(x))];
            for (int c = 0; c < 3; ++c)
                out[c] = (unsigned char)std::lround(255.0f * fromLinear(std::clamp(in[c] + (1.0f - in[3]) * ground[c], 0.0f, 1.0f)));
        }
    HioImage::StorageSpec storage;
    storage.width = image.width;
    storage.height = image.height;
    storage.format = HioFormatUNorm8Vec3srgb;
    storage.data = data.data();
    const HioImageSharedPtr file = HioImage::OpenForWriting(path);
    return file && file->Write(storage);
}

namespace {

// `brush` is the same for a stroke that is there again in the next picture: it keeps its hairs then.
void addStroke(const std::vector<GfVec2f>& points, bool closed, float width, int style, Strokes* strokes, uint32_t brush = 0)
{
    if (points.size() < 2)
        return;
    Stroke stroke{strokes->points.size(), 0, style, strokes->strokes.size(), closed, false, false};
    float distance = 0.0f;
    const size_t count = points.size() + (closed ? 1 : 0);
    for (size_t i = 0; i < count; ++i)
    {
        const GfVec2f& p = points[i % points.size()];
        if (i > 0)
            distance += (p - points[i - 1]).GetLength();
        StrokePoint point;
        point.p = p;
        point.depth = 0.5f;
        point.width = width;
        point.distance = distance;
        point.primId = 1;
        point.instanceId = 0;
        point.elementId = int(brush);
        // A hand's wobble belongs to a place in the picture here: a still has nothing else to hold on to.
        point.place = GfVec4d(p[0], p[1], 0.0, 1.0);
        strokes->points.push_back(point);
    }
    stroke.end = strokes->points.size();
    strokes->strokes.push_back(stroke);
}

constexpr double kLeastArea = 120.0;  // pixels: smaller shapes and holes are not drawn

// An area of paint from strokes laid side by side, as a painter fills a shape: a thin one along its border, then
// wider ones further in, each along the one before it. `edge` and `brush` are their widths.
size_t paintArea(const Field& field, float edge, float brush, Looks& looks, const std::string& look, LineType type,
                 Strokes* strokes)
{
    const auto style = [&](float width) { return looks.style(look, type, width); };
    const size_t before = strokes->strokes.size();
    for (const Loop& loop : borders(field, 0.0f, kLeastArea))
        addStroke(loop.points, true, edge, style(edge), strokes);
    const Field depth = blur(depthInside(field, 0.0f), 0.7);
    float deepest = 0.0f;
    for (const float value : depth.values)
        deepest = std::max(deepest, value);
    // A stroke reaches from its middle to the border, or to the stroke before it, with a pixel to spare.
    for (float offset = 0.75f * edge; offset < deepest;)
    {
        const float width = std::min(brush, 2.0f * offset + 2.0f);
        for (const Loop& loop : borders(depth, offset, 0.0, std::max(2.5f, 0.2f * width)))
            addStroke(loop.points, true, width, style(width), strokes);
        offset += width < brush ? offset : 0.5f * brush;
    }
    return strokes->strokes.size() - before;
}

// The parts of a border that are not also the border of `outer`: where a tone ends inside the smoke.
void addInnerLines(const Field& field, const Field& outer, float width, int style, Strokes* strokes)
{
    for (const Loop& loop : borders(field, 0.0f, kLeastArea))
    {
        const size_t count = loop.points.size();
        const auto isOuter = [&](size_t i) { return outer.sample(loop.points[i % count]) < 0.07f; };
        // From a point on the outer border, if there is one, so that no run is cut in two.
        size_t first = 0;
        while (first < count && !isOuter(first))
            ++first;
        if (first == count)
        {
            addStroke(loop.points, true, width, style, strokes);
            continue;
        }
        std::vector<GfVec2f> run;
        for (size_t i = first; i <= first + count; ++i)
        {
            if (!isOuter(i))
            {
                run.push_back(loop.points[i % count]);
                continue;
            }
            if (run.size() >= 6)
                addStroke(run, false, width, style, strokes);
            run.clear();
        }
    }
}

constexpr float kHot = 0.42f;

Drawn draw(Looks& looks, Strokes strokes, int width, int height)
{
    Drawn drawn;
    const double start = now();
    drawn.image.reset(width, height);
    drawByHand(looks.table(), 1.0, 0.0, &strokes);
    drawn.strokes = strokes.strokes.size();
    rasterize(strokes, looks.table(), GfRect2i(GfVec2i(0), width, height), &drawn.image);
    drawn.seconds = now() - start;
    return drawn;
}

}  // namespace

Soft softOf(const ToneMap& map, double smooth)
{
    const int w = map.width, h = map.height;
    Field alpha(w, h), lit(w, h), heat(w, h);
    alpha.values = map.alpha;
    for (size_t i = 0; i < alpha.values.size(); ++i)
    {
        lit.values[i] = map.lit[i] * map.alpha[i];
        heat.values[i] = map.heat[i] * map.alpha[i];
    }
    // Blurred with the smoke as the weight, so that nothing gets darker towards the border.
    return {blur(alpha, smooth), blur(lit, smooth), blur(heat, smooth)};
}

Soft mixOf(const Soft& first, float a, const Soft& second, float b)
{
    Soft soft = first;
    const std::pair<Field*, const Field*> parts[] = {{&soft.alpha, &second.alpha}, {&soft.lit, &second.lit}, {&soft.heat, &second.heat}};
    for (const auto& [to, from] : parts)
        for (size_t i = 0; i < to->values.size(); ++i)
            to->values[i] = a * to->values[i] + b * from->values[i];
    return soft;
}

Tones tonesOf(const ToneMap& map, double smooth, double shadowPart, double lightPart)
{
    return tonesOf(softOf(map, smooth), shadowPart, lightPart);
}

Tones tonesOf(const Soft& soft, double shadowPart, double lightPart, float low, float high)
{
    Tones tones;
    const int w = soft.alpha.width, h = soft.alpha.height;
    tones.alpha = soft.alpha;
    tones.lit = soft.lit;
    tones.heat = soft.heat;
    std::vector<float> inside;
    for (size_t i = 0; i < tones.alpha.values.size(); ++i)
    {
        const float weight = std::max(tones.alpha.values[i], 1e-4f);
        tones.lit.values[i] /= weight;
        tones.heat.values[i] /= weight;
        tones.hasHeat = tones.hasHeat || (tones.alpha.values[i] > 0.5f && tones.heat.values[i] > kHot);
        if (tones.alpha.values[i] >= 0.5f)
            inside.push_back(tones.lit.values[i]);
    }
    if (inside.empty())
        return tones;
    if (low >= 0.0f && high >= 0.0f)
    {
        tones.low = low;
        tones.high = high;
    }
    else
    {
        std::sort(inside.begin(), inside.end());
        tones.low = inside[size_t(shadowPart * double(inside.size() - 1))];
        tones.high = inside[size_t((1.0 - lightPart) * double(inside.size() - 1))];
    }
    const auto within = [&](const std::function<float(size_t)>& tone) {
        Field field(w, h);
        for (size_t i = 0; i < field.values.size(); ++i)
            field.values[i] = std::min(4.0f * (tones.alpha.values[i] - 0.5f), tone(i));
        return field;
    };
    tones.smoke = within([](size_t) { return 1e9f; });
    tones.body = within([&](size_t i) { return tones.lit.values[i] - tones.low; });
    tones.light = within([&](size_t i) { return tones.lit.values[i] - tones.high; });
    tones.hot = within([&](size_t i) { return tones.heat.values[i] - kHot; });
    tones.notLight = within([&](size_t i) { return tones.high - tones.lit.values[i]; });
    tones.shadow = within([&](size_t i) { return tones.low - tones.lit.values[i]; });
    tones.notHot = within([&](size_t i) { return kHot - tones.heat.values[i]; });
    return tones;
}

Image softPicture(const ToneMap& map, const Palette& palette)
{
    Image image;
    image.reset(map.width, map.height);
    for (size_t i = 0; i < map.alpha.size(); ++i)
    {
        const GfVec3f color = palette.shadow + (palette.light - palette.shadow) * map.lit[i];
        for (int c = 0; c < 3; ++c)
            image.color[4 * i + size_t(c)] = color[c] * map.alpha[i];
        image.color[4 * i + 3] = map.alpha[i];
    }
    return image;
}

// The tones as areas of one color each, filled pixel by pixel: what a fill in the rasterizer would give, to compare.
Image filled(const Tones& tones, const Palette& palette)
{
    Image image;
    image.reset(tones.alpha.width, tones.alpha.height);
    const std::pair<const Field*, GfVec3f> parts[] = {
        {&tones.smoke, palette.shadow}, {&tones.body, palette.body}, {&tones.light, palette.light}, {&tones.hot, palette.hot}};
    for (int y = 0; y < image.height; ++y)
        for (int x = 0; x < image.width; ++x)
        {
            float* out = &image.color[4 * (size_t(y) * size_t(image.width) + size_t(x))];
            for (size_t part = 0; part < (tones.hasHeat ? 4u : 3u); ++part)
            {
                const Field& field = *parts[part].first;
                const GfVec2f middle(x + 0.5f, y + 0.5f);
                const float cover = std::clamp(0.5f + field.at(x, y) / std::max(field.slope(middle, 1.0f).GetLength(), 1e-6f), 0.0f, 1.0f);
                for (int c = 0; c < 3; ++c)
                    out[c] = out[c] * (1.0f - cover) + parts[part].second[c] * cover;
                out[3] = out[3] * (1.0f - cover) + cover;
            }
        }
    return image;
}

// Several pictures side by side at half their size, each over its own ground, with white between them.
Image sheetOf(const std::vector<std::pair<const Image*, GfVec3f>>& pictures, int columns)
{
    const int gap = 8, w = pictures[0].first->width / 2, h = pictures[0].first->height / 2;
    const int rows = (int(pictures.size()) + columns - 1) / columns;
    Image sheet;
    sheet.reset(columns * w + (columns - 1) * gap, rows * h + (rows - 1) * gap);
    std::fill(sheet.color.begin(), sheet.color.end(), 1.0f);
    for (size_t i = 0; i < pictures.size(); ++i)
    {
        const Image& image = *pictures[i].first;
        const int left = int(i) % columns * (w + gap), bottom = (rows - 1 - int(i) / columns) * (h + gap);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                float* out = &sheet.color[4 * (size_t(bottom + y) * size_t(sheet.width) + size_t(left + x))];
                for (int c = 0; c < 3; ++c)
                {
                    float sum = 0.0f;
                    for (int part = 0; part < 4; ++part)
                    {
                        const float* in = &image.color[4 * (size_t(2 * y + part / 2) * size_t(image.width) + size_t(2 * x + part % 2))];
                        sum += in[c] + (1.0f - in[3]) * pictures[i].second[c];
                    }
                    out[c] = 0.25f * sum;
                }
            }
    }
    return sheet;
}

// 1. Outlines: the border of the smoke and of each tone, as a brush pen draws them.
Drawn outlines(const Tones& tones, int width, int height)
{
    Looks looks;
    looks.settings.paper.show = true;
    looks.settings.line.color = kInk;
    StyleEdits& outer = looks["outer"];
    outer.width = 4.5f;
    outer.taper = 12.0f;
    outer.tip = 0.15f;
    outer.pressure = 0.5f;
    outer.wobble = 0.5f;
    outer.breakAngle = 50.0f;
    StyleEdits& inner = looks["inner"];
    inner = outer;
    inner.width = 2.2f;
    inner.taper = 16.0f;
    Strokes strokes;
    const int innerStyle = looks.style("inner", kLineCrease, 2.2f);
    addInnerLines(tones.body, tones.smoke, 2.2f, innerStyle, &strokes);
    addInnerLines(tones.light, tones.smoke, 2.2f, innerStyle, &strokes);
    if (tones.hasHeat)
        addInnerLines(tones.hot, tones.smoke, 2.2f, innerStyle, &strokes);
    const int outerStyle = looks.style("outer", kLineOutline, 4.5f);
    for (const Loop& loop : borders(tones.smoke, 0.0f, kLeastArea))
        addStroke(loop.points, true, 4.5f, outerStyle, &strokes);
    return draw(looks, std::move(strokes), width, height);
}

// 2. Flat shapes: each tone an area of one color, the darkest first and the lighter ones over it.
Drawn flatShapes(const Tones& tones, const Palette& palette, Fill fill, int width, int height)
{
    Looks looks;
    looks.settings.paper.show = fill == Fill::kGouache;
    looks.settings.paper.color = palette.ground;
    const std::pair<const char*, GfVec3f> parts[] = {
        {"shadow", palette.shadow}, {"body", palette.body}, {"light", palette.light}, {"hot", palette.hot}};
    for (const auto& [name, color] : parts)
    {
        StyleEdits& look = looks[name];
        look.color = color;
        if (fill == Fill::kGouache)
        {
            look.medium = Medium::kOil;
            look.load = 1.6f;
            look.runOut = 0.1f;
            look.bristles = 0.3f;
            look.relief = 0.0f;
            look.gloss = 0.0f;
        }
    }
    const float edge = fill == Fill::kGouache ? 4.0f : 3.0f, brush = fill == Fill::kGouache ? 18.0f : 14.0f;
    Strokes strokes;
    paintArea(tones.smoke, edge, brush, looks, "shadow", kLineMotion, &strokes);
    paintArea(tones.body, edge, brush, looks, "body", kLineIntersection, &strokes);
    paintArea(tones.light, edge, brush, looks, "light", kLineCrease, &strokes);
    if (tones.hasHeat)
        paintArea(tones.hot, edge, brush, looks, "hot", kLineBorder, &strokes);
    return draw(looks, std::move(strokes), width, height);
}

// The same in watercolor, which goes from light to dark: a pale wash over all the smoke, then one over all that is
// not in the light, then one over the shadow. Each dries before the next. What is hot stays bare paper.
Drawn washes(const Tones& tones, const Palette& palette, bool wet, int width, int height)
{
    Looks looks;
    looks.settings.paper.show = true;
    looks.settings.paper.kind = PaperKind::kColdPressed;
    looks.settings.paper.grain = 6.0f;
    // A wash of a color over another filters it: the first is the light's own color, the others only add to it.
    const std::pair<const char*, GfVec3f> parts[] = {
        {"light", palette.light}, {"body", GfCompMult(palette.body, GfVec3f(1.25f)) + GfVec3f(0.12f)}, {"shadow", palette.shadow * 2.2f + GfVec3f(0.1f)}};
    for (const auto& [name, color] : parts)
    {
        StyleEdits& look = looks[name];
        look.color = GfVec3f(std::min(color[0], 1.0f), std::min(color[1], 1.0f), std::min(color[2], 1.0f));
        look.medium = Medium::kWatercolor;
        look.granulation = 0.5f;
        look.wetInWet = wet && std::strcmp(name, "light") != 0;
    }
    Field all = tones.smoke;
    if (tones.hasHeat)
        for (size_t i = 0; i < all.values.size(); ++i)
            all.values[i] = std::min(all.values[i], tones.notHot.values[i]);
    Strokes strokes;
    paintArea(all, 5.0f, 16.0f, looks, "light", kLineMotion, &strokes);
    paintArea(tones.notLight, 5.0f, 16.0f, looks, "body", kLineIntersection, &strokes);
    paintArea(tones.shadow, 5.0f, 16.0f, looks, "shadow", kLineCrease, &strokes);
    return draw(looks, std::move(strokes), width, height);
}

Drawn carried(const Tones& tones, std::vector<Seed>& seeds, const Palette& palette, int key, int width, int height)
{
    Looks looks;
    looks.settings.paper.show = true;
    looks.settings.paper.kind = PaperKind::kCanvas;
    looks.settings.paper.grain = 5.0f;
    looks.settings.paper.color = palette.ground;
    const GfVec3f colors[4] = {palette.shadow, palette.body, palette.light, palette.hot};
    const char* const names[4] = {"shadow", "body", "light", "hot"};
    constexpr int kTints = 3;
    for (int tone = 0; tone < 4; ++tone)
        for (int tint = 0; tint < kTints; ++tint)
        {
            StyleEdits& look = looks[std::string(names[tone]) + std::to_string(tint)];
            const float shift = 0.82f + 0.18f * float(tint);
            look.color = GfVec3f(std::min(colors[tone][0] * shift, 1.0f), std::min(colors[tone][1] * shift, 1.0f),
                                 std::min(colors[tone][2] * shift, 1.0f));
            look.medium = Medium::kOil;
            look.load = 1.0f;
            look.runOut = 0.4f;
            look.bristles = 0.6f;
            look.relief = 1.0f;
            look.gloss = 0.15f;
            // Some of the next lighter tone is on the brush too, not mixed through.
            look.mixColor = colors[std::min(tone + 1, 3)];
            look.mix = tone < 3 ? 0.3f : 0.0f;
            look.pressure = 0.3f;
        }
    StyleEdits& under = looks["under"];
    under.color = palette.shadow * 0.8f;
    under.medium = Medium::kOil;
    under.load = 0.9f;
    under.bristles = 0.5f;
    under.relief = 0.4f;
    under.gloss = 0.0f;

    Strokes strokes;
    // Thin paint under it all, so that no canvas shows between two strokes.
    paintArea(tones.smoke, 6.0f, 26.0f, looks, "under", kLineMotion, &strokes);

    // Strokes follow the forms: across the way in which smoke and light change, on a picture of them that has
    // lost its small turns.
    Field form(width, height);
    for (size_t i = 0; i < form.values.size(); ++i)
        form.values[i] = tones.alpha.values[i] + 1.5f * tones.lit.values[i] * tones.alpha.values[i];
    form = blur(form, 8.0);

    const Field* const areas[4] = {&tones.smoke, &tones.body, &tones.light, &tones.hot};
    const LineType types[4] = {kLineIntersection, kLineCrease, kLineBorder, kLineAuthored};
    const float lengths[4] = {66.0f, 54.0f, 42.0f, 30.0f}, widths[4] = {20.0f, 16.0f, 12.0f, 9.0f};
    // Brushes of three sizes.
    constexpr int kSizes = 3;
    const float sizes[kSizes] = {0.75f, 1.0f, 1.3f};
    int styles[4][kTints][kSizes];
    for (int tone = 0; tone < 4; ++tone)
        for (int tint = 0; tint < kTints; ++tint)
            for (int size = 0; size < kSizes; ++size)
                styles[tone][tint][size] =
                    looks.style(std::string(names[tone]) + std::to_string(tint), types[tone], widths[tone] * sizes[size]);
    // The far ones first.
    std::vector<size_t> order(seeds.size());
    for (size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return seeds[a].depth > seeds[b].depth; });
    for (const size_t i : order)
    {
        Seed& seed = seeds[i];
        const uint32_t id = seed.id;
        // The tone of the picture at its place, so that the shapes of the tones stay, and now and then the tone of
        // the place itself, which is what smoke further in or out has.
        int tone = 0;
        for (int area = 1; area < (tones.hasHeat ? 4 : 3); ++area)
            if (areas[area]->sample(seed.pixel) >= 0.0f)
                tone = area;
        if (tone < 3 && unitOf(id, 13u, uint32_t(key)) < 0.2)
            tone = seed.lit > tones.high ? 2 : seed.lit < tones.low ? 0 : 1;
        seed.tone = tone;
        const int sizeIndex = int(unitOf(id, 11u, uint32_t(key)) * kSizes) % kSizes;
        const float size = sizes[sizeIndex];
        const float length = lengths[tone] * size;
        // From a little behind the place to a little before it, and no further than its tone goes.
        std::vector<GfVec2f> points = {seed.pixel};
        // Smoke rises, and so does a stroke. One that was there before goes the way it went then, so that it does
        // not turn around where the forms lie flat.
        const GfVec2f rises = seed.way.GetLength() > 0.5f ? seed.way : GfVec2f(0.0f, 1.0f);
        for (int side = 0; side < 2; ++side)
        {
            GfVec2f here = seed.pixel, before(0.0f);
            const int steps = 3;
            for (int step = 0; step < steps; ++step)
            {
                const GfVec2f slope = form.slope(here, 3.0f);
                GfVec2f along(-slope[1], slope[0]);
                if (along.GetLength() < 1e-6f)
                    along = step > 0 ? before : GfVec2f(0.0f, 1.0f);
                along.Normalize();
                // And then on the way it has.
                if (step == 0 ? (GfDot(along, rises) < 0.0f) != (side == 1) : GfDot(along, before) < 0.0f)
                    along = -along;
                if (step == 0 && side == 0)
                    seed.way = along;
                // A brush does not turn on the spot.
                if (step > 0)
                    along = (before * 0.6f + along * 0.4f).GetNormalized();
                before = along;
                here += along * (0.5f * length / steps);
                // The first step is always taken: the shortest stroke still has a way.
                if (step > 0 && areas[tone]->sample(here) < 0.0f)
                    break;
                if (side == 0)
                    points.push_back(here);
                else
                    points.insert(points.begin(), here);
            }
        }
        addStroke(points, false, widths[tone] * size,
                  styles[tone][int(unitOf(id, 12u, uint32_t(key)) * kTints) % kTints][sizeIndex], &strokes, id + 1u);
    }
    return draw(looks, std::move(strokes), width, height);
}
