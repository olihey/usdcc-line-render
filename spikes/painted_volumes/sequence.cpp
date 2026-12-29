// Spike: a short sequence of smoke that moves, drawn the three ways, to see what holds from one picture to the next
// and what does not. See README.md.
#include "grid.h"
#include "ways.h"

#include "core/noise.h"

#include <cstdio>
#include <deque>
#include <filesystem>

using namespace pxr;
using namespace usdcc_npr;

namespace {

// A frame of the sequence, as long as it is needed.
struct Moment
{
    Volume volume;
    std::unique_ptr<Marcher> marcher;
    ToneMap map;
    Soft soft;
};

// Which tone each pixel has: 0 without smoke, then shadow, body, light and hot.
std::vector<uint8_t> toneOf(const Tones& tones)
{
    std::vector<uint8_t> tone(tones.alpha.values.size(), 0);
    if (tones.smoke.values.empty())
        return tone;
    for (size_t i = 0; i < tone.size(); ++i)
        if (tones.smoke.values[i] >= 0.0f)
            tone[i] = tones.hasHeat && tones.hot.values[i] >= 0.0f ? 4
                      : tones.light.values[i] >= 0.0f              ? 3
                      : tones.body.values[i] >= 0.0f               ? 2
                                                                   : 1;
    return tone;
}

// The same of a picture in flat colors: the tone whose color a pixel is nearest to.
std::vector<uint8_t> toneOf(const Image& image, const Palette& palette)
{
    const GfVec3f colors[4] = {palette.shadow, palette.body, palette.light, palette.hot};
    std::vector<uint8_t> tone(size_t(image.width) * size_t(image.height), 0);
    for (size_t i = 0; i < tone.size(); ++i)
    {
        const float* pixel = &image.color[4 * i];
        if (pixel[3] < 0.5f)
            continue;
        float nearest = 1e9f;
        for (int k = 0; k < 4; ++k)
        {
            const float distance = (GfVec3f(pixel[0], pixel[1], pixel[2]) / pixel[3] - colors[k]).GetLengthSq();
            if (distance < nearest)
            {
                nearest = distance;
                tone[i] = uint8_t(k + 1);
            }
        }
    }
    return tone;
}

// Counts over a row of drawings how much of the smoke has another tone than in the drawing before, and how much of
// that has the old tone again in the drawing after: a tone for one drawing only, which the eye sees as a flicker.
class Flicker
{
public:
    void add(std::vector<uint8_t> drawing)
    {
        if (!_before.empty())
            for (size_t i = 0; i < drawing.size(); ++i)
            {
                const uint8_t a = _before[i], b = _last[i], c = drawing[i];
                if (!a && !b)
                    continue;
                ++_smoke;
                if (a == b)
                    continue;
                ++_changed;
                if (c == a)
                    ++_once;
            }
        _before = std::move(_last);
        _last = std::move(drawing);
    }
    // In percent of the smoke.
    double changed() const { return _smoke ? 100.0 * double(_changed) / double(_smoke) : 0.0; }
    double once() const { return _smoke ? 100.0 * double(_once) / double(_smoke) : 0.0; }

private:
    std::vector<uint8_t> _before, _last;
    size_t _smoke = 0, _changed = 0, _once = 0;
};

// How much a pixel of the smoke changes from one drawing to the next, as a screen shows it, in percent of the way
// from black to white.
class Change
{
public:
    void add(const Image& image, const GfVec3f& ground, const std::vector<uint8_t>& smoke)
    {
        std::vector<float> shown(smoke.size() * 3);
        for (size_t i = 0; i < smoke.size(); ++i)
            for (size_t c = 0; c < 3; ++c)
                shown[3 * i + c] = fromLinear(std::clamp(image.color[4 * i + c] + (1.0f - image.color[4 * i + 3]) * ground[c], 0.0f, 1.0f));
        if (!_shown.empty())
            for (size_t i = 0; i < smoke.size(); ++i)
            {
                if (!smoke[i] && !_smoke[i])
                    continue;
                for (size_t c = 0; c < 3; ++c)
                    _sum += double(std::abs(shown[3 * i + c] - _shown[3 * i + c])) / 3.0;
                ++_count;
            }
        _shown = std::move(shown);
        _smoke = smoke;
    }
    double mean() const { return _count ? 100.0 * _sum / double(_count) : 0.0; }

private:
    std::vector<float> _shown;
    std::vector<uint8_t> _smoke;
    double _sum = 0.0;
    size_t _count = 0;
};

// The places of the strokes, from one drawing to the next.
class Keeper
{
public:
    std::vector<Seed> seeds;

    // Before a drawing: sees each place again as it is now. Those that have no smoke any more, or lie deep behind
    // smoke, or have too many others next to them go. Where the picture has too few, new ones come.
    void keep(const Marcher& marcher, const Tones& tones, int count, int key, int width, int height)
    {
        if (_cell <= 0.0f)
        {
            size_t smoke = 0;
            for (const float value : tones.smoke.values)
                smoke += value >= 0.0f ? 1 : 0;
            // A square of the picture this wide has from 2 to 4 places.
            _cell = std::max(8.0f, std::sqrt(2.5f * float(smoke) / float(std::max(count, 1))));
        }
        const int columns = int(float(width) / _cell) + 1, rows = int(float(height) / _cell) + 1;
        const auto cellOf = [&](const GfVec2f& pixel) { return size_t(int(pixel[1] / _cell) * columns + int(pixel[0] / _cell)); };
        std::vector<std::vector<std::pair<float, size_t>>> cells(size_t(columns) * size_t(rows));
        std::vector<Seed> seen;
        const size_t before = seeds.size();
        for (Seed& seed : seeds)
        {
            const GfVec2f was = seed.pixel;
            float density, clear;
            if (!marcher.see(seed.world, &seed, &density, &clear) || density < 0.08f || clear < 0.08f ||
                tones.smoke.sample(seed.pixel) < kBeyond)
                continue;
            _moved += double((seed.pixel - was).GetLength());
            ++_seen;
            cells[cellOf(seed.pixel)].push_back({clear, seen.size()});
            seen.push_back(seed);
        }
        // Of too many in a square, those that lie deepest behind smoke go.
        std::vector<bool> stays(seen.size(), true);
        for (std::vector<std::pair<float, size_t>>& cell : cells)
        {
            std::sort(cell.begin(), cell.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            for (size_t i = 4; i < cell.size(); ++i)
                stays[cell[i].second] = false;
            cell.resize(std::min<size_t>(cell.size(), 4));
        }
        seeds.clear();
        for (size_t i = 0; i < seen.size(); ++i)
            if (stays[i])
                seeds.push_back(seen[i]);
        const size_t stayed = seeds.size();
        for (Seed& seed : marcher.seeds(count, 0.3, key + 1000 + 7919 * _drawings))
        {
            std::vector<std::pair<float, size_t>>& cell = cells[cellOf(seed.pixel)];
            if (cell.size() >= 2 || tones.smoke.sample(seed.pixel) < kBeyond)
                continue;
            cell.push_back({1.0f, 0});
            seed.id = _next++;
            seeds.push_back(seed);
        }
        if (_drawings > 0)
        {
            _gone += before - stayed;
            _new += seeds.size() - stayed;
            _all += seeds.size();
        }
        ++_drawings;
    }

    // After a frame: each place goes on with the smoke, for the time to the next frame.
    void carry(const Marcher& marcher, double seconds)
    {
        for (Seed& seed : seeds)
        {
            const GfVec3d half = seed.world + marcher.flow(seed.world) * (0.5 * seconds);
            seed.world += marcher.flow(half) * seconds;
        }
    }

    // Draws them, and counts what the strokes that were there before do.
    Drawn draw(const Tones& tones, const Palette& palette, int key, int width, int height)
    {
        const std::vector<Seed> before = seeds;
        Drawn drawn = carried(tones, seeds, palette, key, width, height);
        for (size_t i = 0; i < seeds.size(); ++i)
        {
            if (before[i].tone < 0)
                continue;
            ++_again;
            _otherTone += seeds[i].tone != before[i].tone ? 1 : 0;
            _turned += std::acos(std::clamp(double(GfDot(seeds[i].way, before[i].way)), -1.0, 1.0)) * 180.0 / M_PI;
        }
        return drawn;
    }

    void report(const char* name) const
    {
        const double all = double(std::max<size_t>(_all, 1)), again = double(std::max<size_t>(_again, 1));
        std::printf("%-26s %5zu places in a drawing. %4.1f %% are new, %4.1f %% of the last one's are gone. One that stays "
                    "goes %.1f pixels, turns by %.1f degrees, and %.1f %% get another tone\n",
                    name, _drawings > 1 ? _all / size_t(_drawings - 1) : seeds.size(), 100.0 * double(_new) / all,
                    100.0 * double(_gone) / all, _seen ? _moved / double(_seen) : 0.0, _turned / again,
                    100.0 * double(_otherTone) / again);
    }

private:
    // A place where the picture has no smoke, only a wisp that hides less than a third, gets no stroke.
    static constexpr float kBeyond = -0.7f;
    float _cell = 0.0f;
    uint32_t _next = 0;
    int _drawings = 0;
    size_t _new = 0, _gone = 0, _all = 0, _seen = 0, _again = 0, _otherTone = 0;
    double _moved = 0.0, _turned = 0.0;
};

}  // namespace

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::string out, paletteName = "shimmer";
    int width = 880, height = 1040, key = 1, most = 256, seedCount = 1800, frames = 48, on = 2, size = 160;
    double thick = 4.0, smooth = 2.2, shadowPart = 0.36, lightPart = 0.26, fps = 24.0, rough = 0.0;
    bool keepFiles = false;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        const auto value = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (arg == "--palette") paletteName = value();
        else if (arg == "--width") width = std::stoi(value());
        else if (arg == "--height") height = std::stoi(value());
        else if (arg == "--seed") key = std::stoi(value());
        else if (arg == "--strokes") seedCount = std::stoi(value());
        else if (arg == "--frames") frames = std::stoi(value());
        else if (arg == "--on") on = std::max(1, std::stoi(value()));
        else if (arg == "--size") size = std::stoi(value());
        else if (arg == "--fps") fps = std::stod(value());
        else if (arg == "--thick") thick = std::stod(value());
        else if (arg == "--smooth") smooth = std::stod(value());
        else if (arg == "--shadow") shadowPart = std::stod(value());
        else if (arg == "--light") lightPart = std::stod(value());
        else if (arg == "--rough") rough = std::stod(value());
        else if (arg == "--keep") keepFiles = true;
        else out = arg;
    }
    if (out.empty() || !kPalettes.count(paletteName) || frames < 3)
    {
        std::printf("usage: sequence <folder for the pictures> [--frames 48] [--fps 24] [--on 2] [--palette shimmer|smoke|fire]\n"
                    "                [--width n] [--height n] [--thick 4] [--smooth 2.2] [--shadow 0.36] [--light 0.26]\n"
                    "                [--strokes 1800] [--size 160] [--seed 1] [--rough 0] [--keep]\n");
        return 2;
    }
    const Palette& palette = kPalettes.at(paletteName);
    for (const char* folder : {"vdb", "sheet", "shapes", "strokes"})
        std::filesystem::create_directories(out + "/" + folder);

    const double begin = now();
    double readSeconds = 0.0, mapSeconds = 0.0, drawSeconds = 0.0;
    Volume like;  // the first frame's densest and hottest
    const auto name = [&](const char* folder, int frame, const char* ending) {
        char number[16];
        std::snprintf(number, sizeof(number), "%04d", frame);
        return out + "/" + folder + "/" + (std::string(ending) == ".vdb" ? "smoke." : "") + number + ending;
    };
    // A frame's smoke: written to a file as a simulation would, and read from it as a delegate would.
    const auto load = [&](int frame, Volume* volume) {
        const double start = now();
        const std::string file = name("vdb", frame, ".vdb");
        std::string report;
        if (!makeSmoke(file, size, key, &report, double(frame) / fps, rough) ||
            !readVolume(file, "", "", most, volume, &report, like.most > 0.0f ? &like : nullptr))
        {
            std::printf("frame %d: %s\n", frame, report.c_str());
            return false;
        }
        if (like.most <= 0.0f)
        {
            like.most = volume->most;
            like.hottest = volume->hottest;
            std::printf("%s\n", report.c_str());
        }
        if (!keepFiles)
            std::filesystem::remove(file);
        readSeconds += now() - start;
        return true;
    };

    // One camera for all frames: it sees the smoke at any time.
    GfVec3d low(1e30), high(-1e30);
    for (const int frame : {0, frames / 4, frames / 2, 3 * frames / 4, frames - 1})
    {
        Volume volume;
        if (!load(frame, &volume))
            return 1;
        extend(volume, &low, &high);
    }
    const Camera camera = cameraFor(low, high, width, height);
    // How much the smoke hides and where the tones are cut is chosen once, on the frame in the middle, as one would
    // set them by eye. A renderer that draws one frame at a time knows no other frames to choose them from.
    double strength = 0.0;
    float cutLow = 0.0f, cutHigh = 0.0f;
    {
        Volume volume;
        if (!load(frames / 2, &volume))
            return 1;
        const Marcher marcher(volume, camera, width, height, thick);
        strength = marcher.strength();
        const Tones tones = tonesOf(marcher.toneMap(), smooth, shadowPart, lightPart);
        cutLow = tones.low;
        cutHigh = tones.high;
        std::printf("from frame %d: shadow below %.3f, light above %.3f\n", frames / 2, cutLow, cutHigh);
    }

    struct Variant
    {
        const char* name;
        Flicker ones, twos;
    };
    Variant variants[3] = {{"cut for each picture"}, {"cut at the same tones"}, {"and over three frames"}};
    Flicker drawnEach, drawnHeld;
    float eachLow[2] = {1e9f, -1e9f}, eachHigh[2] = {1e9f, -1e9f};
    Keeper stay, move;
    Drawn lines, ink, gouache, wet, oilNew, oilStay, oilMove;
    constexpr int kWays = 7;
    size_t strokes[kWays] = {};
    double seconds[kWays] = {};
    Change changes[kWays];
    int drawings = 0;

    const auto finish = [&](int g, const Moment* before, Moment& frame, const Moment* after) {
        const double start = now();
        const Tones each = tonesOf(frame.soft, shadowPart, lightPart);
        const Tones same = tonesOf(frame.soft, shadowPart, lightPart, cutLow, cutHigh);
        // With the frame before and the one after, a quarter of each: what is there for one frame only counts less.
        Soft mixed = mixOf(frame.soft, 0.5f, before ? before->soft : frame.soft, 0.25f);
        mixed = mixOf(mixed, 1.0f, after ? after->soft : frame.soft, 0.25f);
        const Tones held = tonesOf(mixed, shadowPart, lightPart, cutLow, cutHigh);
        if (each.smoke.values.empty() || held.smoke.values.empty())
        {
            std::printf("frame %d: the camera sees no smoke\n", g);
            return;
        }
        eachLow[0] = std::min(eachLow[0], each.low);
        eachLow[1] = std::max(eachLow[1], each.low);
        eachHigh[0] = std::min(eachHigh[0], each.high);
        eachHigh[1] = std::max(eachHigh[1], each.high);
        const bool isDrawing = g % on == 0;
        const Tones* const all[3] = {&each, &same, &held};
        for (int i = 0; i < 3; ++i)
        {
            std::vector<uint8_t> tone = toneOf(*all[i]);
            if (isDrawing)
                variants[i].twos.add(tone);
            variants[i].ones.add(std::move(tone));
        }
        // What one would do first: each frame by itself.
        const Drawn inkEach = flatShapes(each, palette, Fill::kInk, width, height);
        drawnEach.add(toneOf(inkEach.image, palette));
        if (isDrawing)
        {
            lines = outlines(held, width, height);
            ink = flatShapes(held, palette, Fill::kInk, width, height);
            drawnHeld.add(toneOf(ink.image, palette));
            gouache = flatShapes(held, palette, Fill::kGouache, width, height);
            wet = washes(held, palette, true, width, height);
            // Strokes three ways: at new places in every drawing, as a still by itself has them. At places that
            // stay where they are in the world for as long as there is smoke. And at places that the smoke carries.
            std::vector<Seed> fresh = frame.marcher->seeds(seedCount, 0.3, key + 31 * drawings);
            fresh.erase(std::remove_if(fresh.begin(), fresh.end(), [&](const Seed& seed) { return held.smoke.sample(seed.pixel) < -0.7f; }),
                        fresh.end());
            oilNew = carried(held, fresh, palette, key + drawings, width, height);
            stay.keep(*frame.marcher, held, seedCount, key, width, height);
            oilStay = stay.draw(held, palette, key, width, height);
            move.keep(*frame.marcher, held, seedCount, key, width, height);
            oilMove = move.draw(held, palette, key, width, height);
            const Drawn* const ways[kWays] = {&lines, &ink, &gouache, &wet, &oilNew, &oilStay, &oilMove};
            const GfVec3f grounds[kWays] = {kSheet, palette.ground, palette.ground, kSheet, palette.ground, palette.ground, palette.ground};
            const std::vector<uint8_t> smoke = toneOf(held);
            for (int i = 0; i < kWays; ++i)
            {
                strokes[i] += ways[i]->strokes;
                seconds[i] += ways[i]->seconds;
                changes[i].add(ways[i]->image, grounds[i], smoke);
            }
            ++drawings;
        }
        move.carry(*frame.marcher, 1.0 / fps);
        drawSeconds += now() - start;

        const Image soft = softPicture(frame.map, palette);
        const Image sheet = sheetOf({{&soft, palette.ground}, {&lines.image, kSheet}, {&ink.image, palette.ground},
                                     {&gouache.image, palette.ground}, {&wet.image, kSheet}, {&oilMove.image, palette.ground}}, 3);
        const Image shapes = sheetOf({{&inkEach.image, palette.ground}, {&ink.image, palette.ground}}, 2);
        const Image strokesSheet =
            sheetOf({{&oilNew.image, palette.ground}, {&oilStay.image, palette.ground}, {&oilMove.image, palette.ground}}, 3);
        if (!writePicture(name("sheet", g, ".png"), sheet, GfVec3f(1.0f)) ||
            !writePicture(name("shapes", g, ".png"), shapes, GfVec3f(1.0f)) ||
            !writePicture(name("strokes", g, ".png"), strokesSheet, GfVec3f(1.0f)))
            std::printf("could not write the pictures of frame %d\n", g);
        std::printf("frame %3d%s  %.0f s\n", g, isDrawing ? ", a drawing" : "", now() - begin);
    };

    std::deque<std::unique_ptr<Moment>> window;
    for (int f = 0; f < frames; ++f)
    {
        auto frame = std::make_unique<Moment>();
        if (!load(f, &frame->volume))
            return 1;
        const double start = now();
        frame->marcher = std::make_unique<Marcher>(frame->volume, camera, width, height, thick, true, strength);
        frame->map = frame->marcher->toneMap();
        frame->soft = softOf(frame->map, smooth);
        mapSeconds += now() - start;
        window.push_back(std::move(frame));
        if (f == 1)
            finish(0, nullptr, *window[0], window[1].get());
        else if (f >= 2)
        {
            finish(f - 1, window[0].get(), *window[1], window[2].get());
            window.pop_front();
        }
    }
    finish(frames - 1, window[window.size() - 2].get(), *window.back(), nullptr);

    std::printf("\n%d frames of %d x %d, %d drawings, in %.0f s: %.2f s a frame to make and read the file, %.2f s for "
                "the tone map, %.2f s to draw\n", frames, width, height, drawings, now() - begin, readSeconds / (frames + 6),
                mapSeconds / frames, drawSeconds / frames);
    std::printf("cut for each picture, shadow is below %.3f to %.3f and light above %.3f to %.3f\n\n", eachLow[0], eachLow[1],
                eachHigh[0], eachHigh[1]);
    std::printf("%% of the smoke                 a drawing for each frame        a drawing for every %d frames\n", on);
    std::printf("                               another tone  for one only      another tone  for one only\n");
    for (const Variant& variant : variants)
        std::printf("%-28s %10.2f %12.3f %17.2f %12.3f\n", variant.name, variant.ones.changed(), variant.ones.once(),
                    variant.twos.changed(), variant.twos.once());
    std::printf("\nas drawn in ink:\n");
    std::printf("%-28s %10.2f %12.3f\n", "cut for each picture", drawnEach.changed(), drawnEach.once());
    std::printf("%-28s %40.2f %12.3f\n\n", "and over three frames", drawnHeld.changed(), drawnHeld.once());
    stay.report("places that stay");
    move.report("places that move with it");
    const char* const names[kWays] = {"outlines", "shapes in ink", "shapes in gouache", "shapes in wet watercolor",
                                      "strokes at new places", "strokes, places stay", "strokes, places move"};
    std::printf("\na drawing:                                             a pixel of the smoke changes to the next by\n");
    for (int i = 0; i < kWays; ++i)
        std::printf("%-28s %6zu strokes  %6.2f s  %10.1f %%\n", names[i], strokes[i] / size_t(std::max(drawings, 1)),
                    seconds[i] / std::max(drawings, 1), changes[i].mean());
    return 0;
}
