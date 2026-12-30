// Spike: smoke in contour lines and in engraved lines, as stills and as a sequence, from the renderer's own tone map
// and next to what the renderer draws today. See README.md.
#include "lines.h"
#include "plume.h"

#include "core/renderer.h"
#include "core/scene.h"
#ifdef WITH_OPENVDB
#include "hydra/vdb.h"
#endif

#include <pxr/base/gf/frustum.h>
#include <pxr/base/gf/rotation.h>
#include <pxr/base/work/loops.h>
#include <pxr/imaging/hio/image.h>

#include <chrono>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

using namespace pxr;
using namespace usdcc_npr;

namespace {

double now()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

const GfVec3f kPaper(0.80f, 0.77f, 0.67f), kMiddle(0.29f, 0.36f, 0.42f), kBlock(0.012f, 0.012f, 0.014f);

bool write(const std::string& path, const Image& image, const GfVec3f& ground)
{
    std::vector<unsigned char> data(size_t(image.width) * size_t(image.height) * 3);
    for (int y = 0; y < image.height; ++y)
        for (int x = 0; x < image.width; ++x)
        {
            const float* in = &image.color[4 * (size_t(image.height - 1 - y) * size_t(image.width) + size_t(x))];
            for (int c = 0; c < 3; ++c)
            {
                const float v = std::clamp(in[c] + (1.0f - in[3]) * ground[c], 0.0f, 1.0f);
                data[3 * (size_t(y) * size_t(image.width) + size_t(x)) + size_t(c)] =
                    (unsigned char)std::lround(255.0f * (v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f));
            }
        }
    HioImage::StorageSpec storage;
    storage.width = image.width;
    storage.height = image.height;
    storage.format = HioFormatUNorm8Vec3srgb;
    storage.data = data.data();
    const HioImageSharedPtr file = HioImage::OpenForWriting(path);
    return file && file->Write(storage);
}

Frame frameFor(const Volume& volume, int width, int height, double turned, const GfVec3d& half)
{
    const GfVec3d middle = volume.toObject.Transform(0.5 * GfVec3d(volume.size[0] - 1, volume.size[1] - 1, volume.size[2] - 1));
    const GfVec3d back = GfRotation(GfVec3d(0, 1, 0), 17.0 + turned).TransformDir(GfVec3d(0.0, 0.12, 1.0)).GetNormalized();
    const double tangent = std::tan(15.0 * M_PI / 180.0), aspect = double(width) / height;
    const double away = std::max(half[1] / tangent, std::max(half[0], half[2]) / (tangent * aspect)) * 1.02 + std::max(half[0], half[2]);
    GfFrustum frustum;
    GfMatrix4d placed;
    placed.SetLookAt(middle + back * away, middle, GfVec3d(0, 1, 0));
    frustum.SetPositionAndRotationFromMatrix(placed.GetInverse());
    frustum.SetPerspective(30.0, aspect, 0.2 * away, 3.0 * away);
    Frame frame;
    frame.view = frustum.ComputeViewMatrix();
    frame.projection = frustum.ComputeProjectionMatrix();
    frame.width = width;
    frame.height = height;
    frame.fullHeight = height;
    frame.window = GfRect2i(GfVec2i(0), width, height);
    return frame;
}

// As the renderer draws it today: flat shapes in the colors given, and lines if they are wanted.
Image today(const std::shared_ptr<const Volume>& volume, const Frame& given, double strength, VolumeLook::Fill fill,
            std::vector<GfVec3f> colors, std::vector<float> cuts, bool hasLines)
{
    Frame frame = given;
    frame.settings.styles.line.color = GfVec3f(0.012f, 0.014f, 0.022f);
    frame.settings.styles.line.show = hasLines;
    frame.settings.styles.types[kLineOutline].width = 4.0f;
    frame.settings.styles.types[kLineCrease].width = 1.8f;
    VolumePlacement placement;
    placement.instances = {GfMatrix4d(1.0)};
    placement.styles = {{}};
    placement.instanceStyles = {0};
    placement.primId = 1;
    placement.look.fill = fill;
    placement.look.colors = std::move(colors);
    placement.look.cuts = std::move(cuts);
    placement.look.strength = strength;
    placement.look.heatCuts = {2.0f};  // nothing is as hot as that
    Scene scene;
    scene.setVolume(SdfPath("/Smoke"), volume, placement);
    scene.applyEdits();
    Image image;
    RenderStats stats;
    render(scene, frame, [] { return false; }, &image, &stats);
    return image;
}

// Which lines a look has drawn, and where. Nothing of the renderer's own.
using Lines = std::map<int, std::vector<GfVec2f>>;

struct Look
{
    std::string name;
    GfVec3f ground;
    std::function<Lines(Image*)> draw;
};

// How gray a picture is over its ground, as a screen has it.
Field grayOf(const Image& image, const GfVec3f& ground)
{
    Field gray(image.width, image.height);
    for (size_t i = 0; i < gray.values.size(); ++i)
    {
        const float* in = &image.color[4 * i];
        const float v = 0.2126f * (in[0] + (1.0f - in[3]) * ground[0]) + 0.7152f * (in[1] + (1.0f - in[3]) * ground[1]) +
                        0.0722f * (in[2] + (1.0f - in[3]) * ground[2]);
        gray.values[i] = std::pow(std::clamp(v, 0.0f, 1.0f), 1.0f / 2.2f);
    }
    return gray;
}

// Pixels. Smoke moves by up to about as many from one frame to the next.
constexpr float kNear = 16.0f;

// What changes in a look from frame to frame, in percent of the way from black to white, over all pixels of smoke.
struct Change
{
    std::deque<Field> sharp, soft;
    double moved = 0.0, flashed = 0.0, movedSoft = 0.0, flashedSoft = 0.0;
    double pixels = 0.0, middles = 0.0;
    // Points of lines, and those of them that are further than kNear from the same line in the frame before.
    double points = 0.0, news = 0.0;
    Lines before;

    void addLines(const Lines& lines)
    {
        if (!before.empty())
            for (const auto& [line, places] : lines)
            {
                // The places of before by squares, so that only those next to a point are looked at.
                std::map<std::pair<int, int>, std::vector<GfVec2f>> squares;
                const auto found = before.find(line);
                if (found != before.end())
                    for (const GfVec2f& p : found->second)
                        squares[{int(std::floor(p[0] / kNear)), int(std::floor(p[1] / kNear))}].push_back(p);
                for (const GfVec2f& p : places)
                {
                    bool isNear = false;
                    const int column = int(std::floor(p[0] / kNear)), row = int(std::floor(p[1] / kNear));
                    for (int square = 0; square < 9 && !isNear; ++square)
                    {
                        const auto at = squares.find({column + square % 3 - 1, row + square / 3 - 1});
                        if (at != squares.end())
                            for (const GfVec2f& other : at->second)
                                isNear = isNear || (other - p).GetLengthSq() < kNear * kNear;
                    }
                    points += 1.0, news += isNear ? 0.0 : 1.0;
                }
            }
        before = lines;
    }

    void add(const Image& image, const GfVec3f& ground, const std::vector<char>& smoke)
    {
        sharp.push_back(grayOf(image, ground));
        soft.push_back(blur(sharp.back(), 8.0));  // as from so far away that lines run together to a tone
        const auto count = [&](const std::deque<Field>& f, double* way, double* flash) {
            const size_t last = f.size() - 1;
            for (size_t i = 0; i < smoke.size(); ++i)
            {
                if (!smoke[i])
                    continue;
                const double step = double(f[last].values[i]) - double(f[last - 1].values[i]);
                *way += std::abs(step);
                // There and back again: what is in the middle one of three frames only.
                if (last >= 2)
                {
                    const double before = double(f[last - 1].values[i]) - double(f[last - 2].values[i]);
                    if (before * step < 0.0)
                        *flash += std::min(std::abs(before), std::abs(step));
                }
            }
        };
        if (sharp.size() >= 2)
        {
            count(sharp, &moved, &flashed);
            count(soft, &movedSoft, &flashedSoft);
            for (const char is : smoke)
                pixels += is, middles += sharp.size() > 2 ? is : 0;
        }
        while (sharp.size() > 2)
            sharp.pop_front(), soft.pop_front();
    }
};

// The simulated smoke on disk, so that it is made once and drawn often: its size, then a whole number for each voxel.
std::string smokeName(const std::string& folder, int index)
{
    char name[32];
    std::snprintf(name, sizeof name, "/smoke_%04d.raw", index);
    return folder + name;
}

bool save(const std::string& path, const Volume& volume)
{
    std::vector<uint16_t> values(volume.density.size());
    for (size_t i = 0; i < values.size(); ++i)
        values[i] = uint16_t(std::lround(std::clamp(volume.density[i], 0.0f, 1.0f) * 65535.0f));
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(volume.size), sizeof volume.size);
    file.write(reinterpret_cast<const char*>(values.data()), std::streamsize(values.size() * sizeof values[0]));
    if (!file)
        std::printf("could not write %s\n", path.c_str());
    return bool(file);
}

std::shared_ptr<const Volume> load(const std::string& path)
{
    auto volume = std::make_shared<Volume>();
    std::ifstream file(path, std::ios::binary);
    file.read(reinterpret_cast<char*>(volume->size), sizeof volume->size);
    if (!file)
    {
        std::printf("no smoke in %s: make it with --simulate\n", path.c_str());
        return nullptr;
    }
    std::vector<uint16_t> values(size_t(volume->size[0]) * size_t(volume->size[1]) * size_t(volume->size[2]));
    file.read(reinterpret_cast<char*>(values.data()), std::streamsize(values.size() * sizeof values[0]));
    volume->density.resize(values.size());
    for (size_t i = 0; i < values.size(); ++i)
        volume->density[i] = float(values[i]) / 65535.0f;
    volume->toObject = Plume::placed(volume->size);
    return volume;
}

}  // namespace

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::string out, file, only;
    int width = 880, height = 1040, frames = 0, warm = 130, every = 1;
    double turn = 0.0, fine = 160.0;
    bool isStill = false, isSimulation = false;
    Plume::Kind kind;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        const auto value = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string("0"); };
        if (arg == "--frames") frames = std::stoi(value());
        else if (arg == "--warm") warm = std::stoi(value());
        else if (arg == "--width") width = std::stoi(value());
        else if (arg == "--height") height = std::stoi(value());
        else if (arg == "--on") every = std::max(std::stoi(value()), 1);
        else if (arg == "--turn") turn = std::stod(value());
        else if (arg == "--still") isStill = true;
        else if (arg == "--only") only = value();
        else if (arg == "--simulate") isSimulation = true;
        else if (arg == "--fine") fine = std::stod(value());
        else if (arg == "--lift") kind.lift = std::stof(value());
        else if (arg == "--swirl") kind.swirl = std::stof(value());
        else if (arg == "--hole") kind.hole = std::stof(value());
        else if (arg == "--thinner") kind.thinner = std::stof(value());
        else if (out.empty()) out = arg;
        else file = arg;
    }
    if (out.empty())
    {
        std::printf("usage: volume_lines <folder> --simulate [--frames 72] [--warm 130] [--fine 160]: makes the smoke\n"
                    "       volume_lines <folder> [file.vdb, or one of those] [--frames 0] [--on 1] [--width 880] [--height 1040]\n"
                    "                    [--turn degrees over all frames] [--still: the smoke stands] [--only part of a look's name]\n");
        return 2;
    }
    std::filesystem::create_directories(out);

    double start = now();
    if (isSimulation)
    {
        Plume plume(int(0.64 * fine), int(fine), int(0.64 * fine), kind);
        for (int i = 0; i < warm + std::max(frames, 1); ++i)
        {
            plume.step();
            if (i >= warm && !save(smokeName(out, i - warm), plume.volume()))
                return 1;
        }
        std::printf("%.1f s, and the smoke moves %.2f voxels in a frame and %.2f at most\n", now() - start, plume.meanSpeed(),
                    plume.topSpeed());
        return 0;
    }
    std::shared_ptr<const Volume> volume;
    const bool isOwn = file.empty() || std::filesystem::is_directory(file);
    const std::string folder = file.empty() ? out : file;
    if (!isOwn)
    {
#ifdef WITH_OPENVDB
        HdUsdccNprVdbSmoke smoke;
        smoke.density.file = file;
        smoke.resolution = 256;
        std::string problem;
        volume = HdUsdccNprReadVdb(smoke, &problem);
        if (!volume)
            std::printf("could not read %s: %s\n", file.c_str(), problem.c_str());
#else
        std::printf("this OpenUSD has no OpenVDB\n");
#endif
        isStill = true;
    }
    else
        volume = load(smokeName(folder, 0));
    if (!volume)
        return 1;
    std::printf("%d x %d x %d voxels\n", volume->size[0], volume->size[1], volume->size[2]);
    GfVec3d half(0.62, 0.98, 0.62);
    if (!isOwn)
        for (int i = 0; i < 3; ++i)
            half[i] = 0.5 * GfAbs(volume->toObject.GetRow3(0)[i] * volume->size[0]) + 0.5 * GfAbs(volume->toObject.GetRow3(1)[i] * volume->size[1]) +
                      0.5 * GfAbs(volume->toObject.GetRow3(2)[i] * volume->size[2]);

    double strength = 0.0;
    Range range;
    std::map<std::string, Change> changes;
    std::map<std::string, std::pair<double, size_t>> costs;
    double looked = 0.0;
    const int count = std::max(frames, 1);
    for (int index = 0; index < count; ++index)
    {
        if (index % every)
            continue;
        if (index > 0 && !isStill && !(volume = load(smokeName(folder, index))))
            return 1;
        const Frame frame = frameFor(*volume, width, height, frames > 1 ? turn * index / (frames - 1) : 0.0, half);
        start = now();
        const Smoke smoke(*volume, GfMatrix4d(1.0), frame, strength);
        ToneMap map;
        smoke.look(frame, nullptr, nullptr, &map);
        if (index == 0)
        {
            // What a user would set once for a sequence.
            strength = smoke.strength();
            range = rangeOf(map);
            std::printf("strength %.2f, lit from %.3f to %.3f\n", strength, range.low, range.high);
        }
        const SmokeView view = viewOf(map, frame, smoke.middle(), range, {});
        looked += now() - start;
        std::vector<char> isSmoke(view.alpha.values.size());
        for (size_t i = 0; i < isSmoke.size(); ++i)
            isSmoke[i] = view.alpha.values[i] > 0.5f;

        // The same smoke with softer forms in the same border.
        const SmokeView calm = viewOf(map, frame, smoke.middle(), range, {2.2, 9.0, 18.0});
        const auto contours = [&](Contours look, bool hasFill, bool isCalm = false) {
            return [&, look, hasFill, isCalm](Image* image) {
                if (hasFill)
                    *image = today(volume, frame, strength, VolumeLook::Fill::kShapes, {kMiddle}, {}, false);
                Pen pen(height);
                drawContours(isCalm ? calm : view, look, &pen);
                pen.draw(frame, image);
                return pen.lines();
            };
        };
        const auto engraved = [&](Engraving look, bool isCalm = false) {
            return [&, look, isCalm](Image* image) {
                Pen pen(height);
                drawEngraving(isCalm ? calm : view, look, &pen);
                pen.draw(frame, image);
                return pen.lines();
            };
        };
        const float a = range.low + 0.36f * (range.high - range.low), b = range.low + 0.68f * (range.high - range.low);
        std::vector<Look> looks;
        looks.push_back({"0_today_shapes", kPaper, [&](Image* image) {
            *image = today(volume, frame, strength, VolumeLook::Fill::kShapes, {kMiddle * 0.25f, kMiddle, GfVec3f(0.8f, 0.78f, 0.72f)}, {a, b}, true);
            return Lines();
        }});
        looks.push_back({"0_today_outlines", kPaper, [&](Image* image) {
            *image = today(volume, frame, strength, VolumeLook::Fill::kNone, {kMiddle * 0.25f, kMiddle, GfVec3f(0.8f)}, {a, b}, true);
            return Lines();
        }});
        Contours relief;
        looks.push_back({"1_contours_relief", kPaper, contours(relief, true)});
        looks.push_back({"1_contours_relief_calm", kPaper, contours(relief, true, true)});
        Contours inked = relief;
        inked.hasLight = false;
        looks.push_back({"1_contours_ink", kPaper, contours(inked, false)});
        Contours bands = inked;
        bands.isEven = true;
        bands.interval = 26.0f;
        bands.width = 9.0f;
        looks.push_back({"1_contours_bands", kPaper, contours(bands, false)});
        Contours tones = inked;
        tones.of = Contours::Of::kTone;
        tones.interval = 0.11f;
        tones.width = 3.0f;
        looks.push_back({"1_contours_tones", kPaper, contours(tones, false)});
        Engraving plate;
        looks.push_back({"2_engraved", kPaper, engraved(plate)});
        looks.push_back({"2_engraved_calm", kPaper, engraved(plate, true)});
        Engraving crossed = plate;
        crossed.crosses = true;
        crossed.ground = 0.16f;
        looks.push_back({"2_engraved_sky", kPaper, engraved(crossed)});
        Engraving spiral = plate;
        spiral.lines = Engraving::Lines::kSpiral;
        looks.push_back({"2_engraved_spiral", kPaper, engraved(spiral)});
        Engraving white = plate;
        white.isWhite = true;
        white.angle = -20.0f;
        looks.push_back({"2_engraved_white", kBlock, engraved(white)});

        looks.erase(std::remove_if(looks.begin(), looks.end(), [&](const Look& look) {
            return !only.empty() && look.name.find(only) == std::string::npos;
        }), looks.end());
        for (const Look& look : looks)  // so that threads need not add any
            changes[look.name], costs[look.name];
        const auto drawOne = [&](const Look& look) {
            Image image;
            image.reset(width, height);
            const double began = now();
            const Lines lines = look.draw(&image);
            costs[look.name].first += now() - began;
            costs[look.name].second += lines.size();
            if (frames > 1)
            {
                changes[look.name].add(image, look.ground, isSmoke);
                changes[look.name].addLines(lines);
            }
            char name[32];
            std::snprintf(name, sizeof name, "%04d.png", index / every);
            const std::string where = frames > 0 ? out + "/" + look.name : out;
            std::filesystem::create_directories(where);
            if (!write(frames > 0 ? where + "/" + name : where + "/" + look.name + ".png", image, look.ground))
                std::printf("could not write to %s\n", where.c_str());
        };
        // One after the other for a still, where the seconds count.
        if (frames > 1)
            WorkParallelForN(looks.size(), [&](size_t begin, size_t end) {
                for (size_t i = begin; i < end; ++i)
                    drawOne(looks[i]);
            }, 1);
        else
            for (const Look& look : looks)
                drawOne(look);
        if (index % 12 == 0 && frames > 1)
            std::printf("frame %d\n", index);
    }
    const int drawn = (count + every - 1) / every;
    std::printf("tone map and blurs %.3f s a picture\n%-24s %8s %8s", looked / drawn, "", "lines", "seconds");
    std::printf(frames > 2 ? " | sharp: change  flash | from afar: change  flash | new lines\n" : "\n");
    for (const auto& [name, cost] : costs)
    {
        std::printf("%-24s %8zu %8.3f", name.c_str(), cost.second / size_t(drawn), cost.first / drawn);
        const Change& c = changes[name];
        if (frames > 2)
            std::printf(" | %13.2f %6.2f | %17.2f %6.3f | %9.2f", 100.0 * c.moved / c.pixels, 100.0 * c.flashed / std::max(c.middles, 1.0),
                        100.0 * c.movedSoft / c.pixels, 100.0 * c.flashedSoft / std::max(c.middles, 1.0), 100.0 * c.news / std::max(c.points, 1.0));
        std::printf("\n");
    }
    return 0;
}
