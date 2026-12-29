// Spike: a volume of smoke as a still that looks painted, three ways, with nothing but strokes of the renderer's
// own media. See README.md.
#include "grid.h"
#include "ways.h"

#include <cstdio>

using namespace pxr;
using namespace usdcc_npr;

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IOLBF, 0);  // every line at once, also into a file
    std::string out, file, densityName, heatName, paletteName = "shimmer";
    int width = 880, height = 1040, key = 1, most = 256, seedCount = 1800;
    double thick = 4.0, smooth = 2.2, shadowPart = 0.36, lightPart = 0.26;
    bool seesForm = true;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        const auto value = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (arg == "--grid") densityName = value();
        else if (arg == "--heat") heatName = value();
        else if (arg == "--palette") paletteName = value();
        else if (arg == "--width") width = std::stoi(value());
        else if (arg == "--height") height = std::stoi(value());
        else if (arg == "--seed") key = std::stoi(value());
        else if (arg == "--most") most = std::stoi(value());
        else if (arg == "--strokes") seedCount = std::stoi(value());
        else if (arg == "--thick") thick = std::stod(value());
        else if (arg == "--smooth") smooth = std::stod(value());
        else if (arg == "--shadow") shadowPart = std::stod(value());
        else if (arg == "--light") lightPart = std::stod(value());
        else if (arg == "--no-form") seesForm = false;
        else if (out.empty()) out = arg;
        else file = arg;
    }
    if (out.empty() || !kPalettes.count(paletteName))
    {
        std::printf("usage: paint <folder for the pictures> [file.vdb] [--grid name] [--heat name] [--palette shimmer|smoke|fire]\n"
                    "             [--width n] [--height n] [--thick 4] [--smooth 2.2] [--shadow 0.36] [--light 0.26]\n"
                    "             [--strokes 1800] [--most 256] [--seed 1] [--no-form]\n");
        return 2;
    }
    const Palette& palette = kPalettes.at(paletteName);

    double start = now();
    std::string report;
    if (file.empty())
    {
        file = out + "/smoke.vdb";
        if (!makeSmoke(file, 160, key, &report))
        {
            std::printf("could not write %s: %s\n", file.c_str(), report.c_str());
            return 1;
        }
        std::printf("made %s in %.2f s\n", file.c_str(), now() - start);
        start = now();
    }
    Volume volume;
    if (!readVolume(file, densityName, heatName, most, &volume, &report))
    {
        std::printf("could not read %s: %s\n", file.c_str(), report.c_str());
        return 1;
    }
    std::printf("%s\nas %d x %d x %d in %.2f s\n", report.c_str(), volume.size[0], volume.size[1], volume.size[2], now() - start);

    start = now();
    const Marcher marcher(volume, cameraFor(volume, width, height), width, height, thick, seesForm);
    const double lightSeconds = marcher.seconds;
    const ToneMap map = marcher.toneMap();
    std::printf("tone map of %d x %d in %.2f s, of which the light took %.2f s\n", width, height, now() - start, lightSeconds);
    start = now();
    const Tones tones = tonesOf(map, smooth, shadowPart, lightPart);
    if (tones.smoke.values.empty())
    {
        std::printf("the camera sees no smoke\n");
        return 1;
    }
    std::printf("tones in %.2f s: shadow below %.3f, light above %.3f%s\n", now() - start, tones.low, tones.high,
                tones.hasHeat ? ", and a hot part" : "");

    const auto save = [&](const char* name, const Drawn& drawn, const GfVec3f& ground) {
        const std::string path = out + "/" + name + ".png";
        if (!writePicture(path, drawn.image, ground))
            std::printf("could not write %s\n", path.c_str());
        else if (drawn.strokes)
            std::printf("%-22s %6zu strokes  %6.2f s\n", name, drawn.strokes, drawn.seconds);
    };
    Drawn soft;
    soft.image = softPicture(map, palette);
    save("0_volume", soft, palette.ground);
    Drawn fill;
    fill.image = filled(tones, palette);
    save("0_filled", fill, palette.ground);
    const Drawn lines = outlines(tones, width, height);
    save("1_outlines", lines, kSheet);
    const Drawn ink = flatShapes(tones, palette, Fill::kInk, width, height);
    save("2_shapes_ink", ink, palette.ground);
    {
        // How well strokes side by side fill an area: against the same tones filled pixel by pixel.
        size_t smoke = 0, open = 0, other = 0, far = 0;
        const auto differ = [](const float* a, const float* b) {
            return std::abs(a[0] - b[0]) > 0.05f || std::abs(a[1] - b[1]) > 0.05f || std::abs(a[2] - b[2]) > 0.05f;
        };
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const size_t i = size_t(y) * size_t(width) + size_t(x);
                const float* a = &fill.image.color[4 * i];
                const float* b = &ink.image.color[4 * i];
                if (a[3] < 0.999f)
                    continue;
                ++smoke;
                if (b[3] < 0.999f)
                    ++open;
                else if (differ(a, b))
                {
                    ++other;
                    // Is a border between two tones within three pixels?
                    bool near = false;
                    for (int v = std::max(0, y - 3); v <= std::min(height - 1, y + 3) && !near; ++v)
                        for (int u = std::max(0, x - 3); u <= std::min(width - 1, x + 3) && !near; ++u)
                            near = differ(a, &fill.image.color[4 * (size_t(v) * size_t(width) + size_t(u))]);
                    if (!near)
                        ++far;
                }
            }
        std::printf("of %zu pixels of smoke the strokes leave %zu open, and %zu have another tone, %zu of them more than "
                    "3 pixels from a border\n", smoke, open, other, far);
    }
    const Drawn gouache = flatShapes(tones, palette, Fill::kGouache, width, height);
    save("2_shapes_gouache", gouache, palette.ground);
    save("2_shapes_watercolor", washes(tones, palette, false, width, height), kSheet);
    const Drawn wet = washes(tones, palette, true, width, height);
    save("2_shapes_wet", wet, kSheet);
    start = now();
    std::vector<Seed> seeds = marcher.seeds(seedCount, 0.3, key);
    std::printf("%zu places in the smoke in %.2f s\n", seeds.size(), now() - start);
    const Drawn oil = carried(tones, seeds, palette, key, width, height);
    save("3_strokes_oil", oil, palette.ground);
    // The volume as it is, then the three ways: outlines, flat shapes in ink, gouache and wet watercolor, and strokes.
    Drawn sheet;
    sheet.image = sheetOf({{&soft.image, palette.ground}, {&lines.image, kSheet}, {&ink.image, palette.ground},
                           {&gouache.image, palette.ground}, {&wet.image, kSheet}, {&oil.image, palette.ground}}, 3);
    save("sheet", sheet, GfVec3f(1.0f));
    return 0;
}
