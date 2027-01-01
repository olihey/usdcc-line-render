// Spike: fur as lines, two ways. The strands of a groom, of which a few are drawn, and strokes that are made up on
// the skin from the direction and the length of the fur there. See README.md.
#include "groom.h"

#include "core/rasterizer.h"
#include "core/scene.h"
#include "core/stroke.h"
#include "core/visibility.h"

#include <pxr/base/gf/frustum.h>
#include <pxr/imaging/hio/image.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

using namespace pxr;
using namespace usdcc_npr;

namespace {

const GfVec3f kSheet(0.93f, 0.92f, 0.87f), kInk(0.03f, 0.022f, 0.02f);
const auto kGoOn = [] { return false; };

double now()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

float unitOf(uint32_t a, uint32_t b)
{
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return float(h >> 8) / float(1u << 24);
}

double smooth(double from, double to, double x)
{
    const double t = std::clamp((x - from) / (to - from), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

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

// Several pictures side by side, with white between them: at half their size, or as they are.
Image sheetOf(const std::vector<const Image*>& pictures, int columns, bool isHalf)
{
    const int gap = 8, by = isHalf ? 2 : 1, w = pictures[0]->width / by, h = pictures[0]->height / by;
    const int rows = (int(pictures.size()) + columns - 1) / columns;
    Image sheet;
    sheet.reset(columns * w + (columns - 1) * gap, rows * h + (rows - 1) * gap);
    std::fill(sheet.color.begin(), sheet.color.end(), 1.0f);
    for (size_t i = 0; i < pictures.size(); ++i)
    {
        const Image& image = *pictures[i];
        const int left = int(i) % columns * (w + gap), bottom = (rows - 1 - int(i) / columns) * (h + gap);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                float* out = &sheet.color[4 * (size_t(bottom + y) * size_t(sheet.width) + size_t(left + x))];
                for (int c = 0; c < 3; ++c)
                {
                    float sum = 0.0f;
                    for (int part = 0; part < by * by; ++part)
                    {
                        const float* in = &image.color[4 * (size_t(by * y + part / by) * size_t(image.width) + size_t(by * x + part % by))];
                        sum += in[c] + (1.0f - in[3]) * kSheet[c];
                    }
                    out[c] = sum / float(by * by);
                }
            }
    }
    return sheet;
}

// The camera, and where it sees a place.
struct View
{
    Frame frame;
    GfMatrix4d toClip;
    GfVec3d eye, light;  // the light: towards it, one long

    struct Seen
    {
        GfVec2f p;
        float depth = 0.0f;
        double distance = 0.0;  // along the camera's axis
        bool isBefore = false;  // the camera
    };
    Seen at(const GfVec3d& world) const
    {
        const GfVec4d clip = GfVec4d(world[0], world[1], world[2], 1.0) * toClip;
        Seen seen;
        seen.isBefore = clip[3] > 1e-6;
        if (!seen.isBefore)
            return seen;
        const GfRect2i& window = frame.window;
        seen.p = GfVec2f(float(window.GetMinX() + (clip[0] / clip[3] * 0.5 + 0.5) * window.GetWidth()),
                         float(window.GetMinY() + (clip[1] / clip[3] * 0.5 + 0.5) * window.GetHeight()));
        seen.depth = float(clip[2] / clip[3] * 0.5 + 0.5);
        seen.distance = clip[3];
        return seen;
    }
    // How many pixels a length of 1 is that far away.
    double pixelsAt(double distance) const { return 1.0 / (pixelSize(frame) * distance); }
};

// From the front, a little from the side and from above, `turn` degrees further around the animal, and `away` times
// as far as it takes to see all of it.
View viewOf(const GfRange3d& bounds, int width, int height, double turn, double away)
{
    const GfVec3d middle = bounds.GetMidpoint();
    const double angle = GfDegreesToRadians(28.0 + turn), reach = 0.5 * bounds.GetSize().GetLength();
    const GfVec3d from = GfVec3d(std::sin(angle), 0.3, std::cos(angle)).GetNormalized();
    constexpr double kAngle = 30.0;
    View view;
    view.eye = middle + from * (away * 1.02 * reach / std::tan(GfDegreesToRadians(0.5 * kAngle)));
    view.frame.view.SetLookAt(view.eye, middle, GfVec3d(0, 1, 0));
    GfFrustum frustum;
    frustum.SetPerspective(kAngle, false, double(width) / double(height), 0.1, 100.0);
    view.frame.projection = frustum.ComputeProjectionMatrix();
    view.frame.width = width;
    view.frame.height = height;
    view.frame.window = GfRect2i(GfVec2i(0), width, height);
    view.toClip = view.frame.view * view.frame.projection;
    // From the upper left of the picture, and a little from the front.
    const GfMatrix4d toWorld = view.frame.view.GetInverse();
    view.light = (toWorld.TransformDir(GfVec3d(-0.55, 0.65, 0.5))).GetNormalized();
    Settings& settings = view.frame.settings;
    settings.styles.referenceHeight = 0.0f;  // widths are pixels of this picture
    settings.styles.paper.show = true;
    settings.styles.paper.color = kSheet;
    settings.styles.line.color = kInk;
    settings.styles.line.width = 2.0f;
    return view;
}

// Where a stroke starts on a skin, and what is known of the fur there.
struct Place
{
    GfVec3d root, normal;
    GfVec3d combed{0.0};  // along the surface. Not for a strand, which has its own way
    float length = 0.0f, lift = 0.0f;
    uint32_t id = 0;
    double area = 0.0;  // of the skin that it stands for
};

// How many strokes are wanted: `spacing` pixels from one to the next where all of them are wanted.
struct Wish
{
    double spacing = 6.0;
    double rim = 1.0;     // where the skin turns away from the camera
    double shadow = 0.8;  // where it is dark
    double rest = 0.03;   // everywhere else that faces the camera
};

// The part of the places like this one that get a stroke: more at the rim of what the camera sees and in the shadow.
// Every place has a number of its own, and gets its stroke if that is below the part. So a place that is drawn stays
// drawn while its part grows, and the same ones are there in the next picture.
double partOf(const Place& place, const View& view, const Scene& scene, const Wish& wish)
{
    const GfVec3d toEye = view.eye - place.root;
    const double distance = view.at(place.root).distance, facing = GfDot(place.normal, toEye.GetNormalized());
    if (distance <= 0.0)
        return 0.0;
    // Also a little behind the rim: the fur there stands out over it.
    const double rim = smooth(-0.45, -0.15, facing) * (1.0 - smooth(0.05, 0.5, facing));
    double dark = 0.0;
    if (facing > 0.0 && wish.shadow > 0.0)
    {
        dark = std::clamp(1.0 - 1.25 * GfDot(place.normal, view.light), 0.0, 1.0);
        if (dark < 0.85 && scene.firstHit(place.root + place.normal * 0.02, place.root + view.light * 20.0) < 1.0)
            dark = 0.85;
        dark = std::pow(dark, 1.5);
    }
    const double weight = std::max(wish.rim * rim, wish.shadow * dark) + (facing > 0.0 ? wish.rest : 0.0);
    const double pixels = view.pixelsAt(distance);
    return weight * place.area * pixels * pixels * std::max(std::abs(facing), 0.35) / (wish.spacing * wish.spacing);
}

std::vector<char> choose(const std::vector<Place>& places, const View& view, const Scene& scene, const Wish& wish)
{
    std::vector<char> chosen(places.size());
    for (size_t i = 0; i < places.size(); ++i)
        chosen[i] = unitOf(places[i].id, 77) < partOf(places[i], view, scene, wish);
    return chosen;
}

// How much of two choices is the same: those in both, as a part of those in either.
double sameOf(const std::vector<char>& a, const std::vector<char>& b)
{
    size_t both = 0, either = 0;
    for (size_t i = 0; i < a.size(); ++i)
        both += a[i] && b[i], either += a[i] || b[i];
    return either ? double(both) / double(either) : 1.0;
}

double areaOf(const Skin& skin)
{
    double area = 0.0;
    for (const GfVec3i& t : skin.triangles)
        area += 0.5 * GfCross(skin.points[size_t(t[1])] - skin.points[size_t(t[0])],
                              skin.points[size_t(t[2])] - skin.points[size_t(t[0])]).GetLength();
    return area;
}

// One for each strand, where it starts. Which way the skin faces there comes from the scene: a ray back along the
// start of the strand meets it. A groom says nothing about its skin.
std::vector<Place> placesOf(const GroomStrands& strands, const std::vector<Skin>& skins, const Scene& scene, size_t* lost)
{
    *lost = 0;
    double area = 0.0;
    bool hasFur = false;
    for (const Skin& skin : skins)
        hasFur |= skin.hasFur();
    for (const Skin& skin : skins)
        area += !hasFur || skin.hasFur() ? areaOf(skin) : 0.0;
    std::vector<Place> places;
    size_t first = 0;
    for (size_t s = 0; s < strands.counts.size(); first += size_t(strands.counts[s]), ++s)
    {
        Place place;
        place.id = uint32_t(s);
        place.area = area / double(strands.counts.size());
        place.root = GfVec3d(strands.points[first]);
        if (strands.counts[s] < 2)
        {
            places.push_back(place);
            continue;
        }
        const GfVec3d start = GfVec3d(strands.points[first + 1]) - place.root;
        const Seen seen = scene.firstSeen(place.root + start * 0.5, place.root - start * 0.5);
        place.normal = seen.instance < 0 ? start.GetNormalized()
                                         : scene.instances()[size_t(seen.instance)].mesh->triangleNormals()[size_t(seen.triangle)];
        *lost += seen.instance < 0;
        if (GfDot(place.normal, start) < 0.0)
            place.normal = -place.normal;
        places.push_back(place);
    }
    return places;
}

// Spread evenly over the skins with fur, with what each says about it there. They are fixed to their triangles, so
// they go with a skin that bends.
std::vector<Place> placesOf(const std::vector<Skin>& skins, int count)
{
    struct Part
    {
        const Skin* skin;
        int triangle;
        double upTo;
    };
    std::vector<Part> parts;
    double area = 0.0;
    for (const Skin& skin : skins)
        for (size_t t = 0; skin.hasFur() && t < skin.triangles.size(); ++t)
        {
            const GfVec3i& c = skin.triangles[t];
            area += 0.5 * GfCross(skin.points[size_t(c[1])] - skin.points[size_t(c[0])],
                                  skin.points[size_t(c[2])] - skin.points[size_t(c[0])]).GetLength();
            parts.push_back({&skin, int(t), area});
        }
    std::vector<Place> places;
    for (int i = 0; i < count && !parts.empty(); ++i)
    {
        const uint32_t id = uint32_t(i);
        const double where = double(unitOf(id, 901)) * area;
        const Part& part = *std::lower_bound(parts.begin(), parts.end(), where, [](const Part& p, double a) { return p.upTo < a; });
        float u = unitOf(id, 902), v = unitOf(id, 903);
        if (u + v > 1.0f)
            u = 1.0f - u, v = 1.0f - v;
        const Skin& skin = *part.skin;
        const GfVec3i& c = skin.triangles[size_t(part.triangle)];
        const auto at = [&](const std::vector<GfVec3f>& values) {
            return GfVec3d(values[size_t(c[0])] * (1.0f - u - v) + values[size_t(c[1])] * u + values[size_t(c[2])] * v);
        };
        Place place;
        place.id = id;
        place.area = area / double(count);
        place.root = at(skin.points);
        place.normal = at(skin.normals).GetNormalized();
        place.combed = at(skin.direction);
        place.combed = (place.combed - place.normal * GfDot(place.combed, place.normal)).GetNormalized();
        place.length = skin.length[size_t(c[0])] * (1.0f - u - v) + skin.length[size_t(c[1])] * u + skin.length[size_t(c[2])] * v;
        place.lift = skin.lift;
        places.push_back(place);
    }
    return places;
}

// How far away the fur is at each pixel: all strands, each as wide as `radius` pixels. Those that are drawn are few,
// and one sees between them. What is behind the coat must not show there.
std::vector<float> coatOf(const GroomStrands& strands, const View& view, int radius)
{
    const int width = view.frame.width, height = view.frame.height;
    std::vector<float> coat(size_t(width) * size_t(height), 1e30f);
    size_t first = 0;
    for (const int count : strands.counts)
    {
        for (int k = 0; k + 1 < count; ++k)
        {
            const View::Seen a = view.at(GfVec3d(strands.points[first + size_t(k)]));
            const View::Seen b = view.at(GfVec3d(strands.points[first + size_t(k) + 1]));
            if (!a.isBefore || !b.isBefore)
                continue;
            const int steps = std::max(1, int(std::ceil((b.p - a.p).GetLength())));
            for (int s = 0; s <= steps; ++s)
            {
                const float t = float(s) / float(steps), distance = float(a.distance + (b.distance - a.distance) * t);
                const GfVec2f p = a.p + (b.p - a.p) * t;
                const int x = int(std::floor(p[0])), y = int(std::floor(p[1]));
                for (int v = std::max(0, y - radius); v <= std::min(height - 1, y + radius); ++v)
                    for (int u = std::max(0, x - radius); u <= std::min(width - 1, x + radius); ++u)
                        if ((u - x) * (u - x) + (v - y) * (v - y) <= radius * radius)
                            coat[size_t(v) * size_t(width) + size_t(u)] = std::min(coat[size_t(v) * size_t(width) + size_t(u)], distance);
            }
        }
        first += size_t(count);
    }
    return coat;
}

// What hides a place of a strand: the skins, and the coat if there is one, but for what is less than `deep` times
// the strand's own length into it. A hair that lies in the coat starts under it, and is still one of the top ones.
struct Cover
{
    const View& view;
    const Scene& scene;
    const std::vector<float>* coat = nullptr;
    double deep = 0.0;
    double length = 0.0;  // of the strand that is looked at

    bool sees(const GfVec3d& world) const
    {
        const View::Seen seen = view.at(world);
        // The start of a strand is on its skin, which must not hide it.
        if (!seen.isBefore || scene.firstHit(view.eye, world) < 1.0 - 1.5e-3)
            return false;
        if (!coat)
            return true;
        const int x = int(std::floor(seen.p[0])), y = int(std::floor(seen.p[1]));
        if (x < 0 || y < 0 || x >= view.frame.width || y >= view.frame.height)
            return true;
        return seen.distance <= double((*coat)[size_t(y) * size_t(view.frame.width) + size_t(x)]) + deep * length;
    }
};

// Draws what is seen of a strand, each run a stroke. `widths` are in the scene's unit.
size_t addStrand(const std::vector<GfVec3d>& points, const std::vector<float>& widths, const Cover& sight, double thinnest,
                 int style, uint32_t id, Strokes* strokes, double pen = 0.0)
{
    const View& view = sight.view;
    // With a pen the strand is at least that wide where it starts, in pixels, and gets thin as it does itself.
    const double least = widths.empty() || widths[0] <= 0.0f ? 0.0 : pen / double(widths[0]);
    std::vector<StrokePoint> run;
    size_t made = 0;
    const auto add = [&](const GfVec3d& world, float width) {
        const View::Seen seen = view.at(world);
        StrokePoint point;
        point.p = seen.p;
        point.depth = seen.depth;
        point.width = float(std::max(thinnest, double(width) * std::max(view.pixelsAt(seen.distance), least)));
        point.distance = run.empty() ? 0.0f : run.back().distance + (seen.p - run.back().p).GetLength();
        point.primId = 1000;
        point.instanceId = 0;
        point.elementId = int(id);
        point.place = GfVec4d(world[0], world[1], world[2], 1.0) / seen.distance;
        run.push_back(point);
    };
    const auto end = [&]() {
        if (run.size() >= 2 && run.back().distance >= 1.5f)
        {
            Stroke stroke{strokes->points.size(), 0, style, strokes->strokes.size(), false, false, false};
            strokes->points.insert(strokes->points.end(), run.begin(), run.end());
            stroke.end = strokes->points.size();
            strokes->strokes.push_back(stroke);
            ++made;
        }
        run.clear();
    };
    // Where between two places the strand comes into sight or leaves it.
    const auto edge = [&](size_t seen, size_t hidden, GfVec3d* world, float* width) {
        double a = 0.0, b = 1.0;
        for (int i = 0; i < 5; ++i)
        {
            const double middle = 0.5 * (a + b);
            (sight.sees(points[seen] + (points[hidden] - points[seen]) * middle) ? a : b) = middle;
        }
        *world = points[seen] + (points[hidden] - points[seen]) * a;
        *width = float(widths[seen] + (widths[hidden] - widths[seen]) * a);
    };
    bool before = false;
    for (size_t k = 0; k < points.size(); ++k)
    {
        const bool seen = sight.sees(points[k]);
        GfVec3d world;
        float width;
        if (k > 0 && seen != before)
        {
            edge(seen ? k : k - 1, seen ? k - 1 : k, &world, &width);
            add(world, width);
        }
        if (seen)
            add(points[k], widths[k]);
        else
            end();
        before = seen;
    }
    end();
    return made;
}

// The first way: strands of the groom as they are.
size_t addStrands(const GroomStrands& strands, const std::vector<char>* chosen, Cover sight, double pen, int style, Strokes* strokes)
{
    size_t made = 0, first = 0;
    std::vector<GfVec3d> points;
    std::vector<float> widths;
    for (size_t s = 0; s < strands.counts.size(); first += size_t(strands.counts[s]), ++s)
    {
        if (chosen && !(*chosen)[s])
            continue;
        points.clear();
        widths.clear();
        for (size_t k = first; k < first + size_t(strands.counts[s]); ++k)
        {
            points.push_back(GfVec3d(strands.points[k]));
            widths.push_back(strands.widths[k]);
        }
        sight.length = 0.0;
        for (size_t k = 1; k < points.size(); ++k)
            sight.length += (points[k] - points[k - 1]).GetLength();
        made += addStrand(points, widths, sight, 0.45, style, uint32_t(s), strokes, pen);
    }
    return made;
}

// The second way: a stroke that is made up at a place on the skin, from the direction and the length of the fur
// there. It is as long as the fur, but at least `least` pixels in the picture, and as wide as a pen, not as a hair.
size_t addTufts(const std::vector<Place>& places, const std::vector<char>& chosen, const Cover& sight, double least,
                double pen, int style, Strokes* strokes)
{
    constexpr int kPieces = 4;
    const View& view = sight.view;
    size_t made = 0;
    std::vector<GfVec3d> points;
    std::vector<float> widths;
    for (size_t i = 0; i < places.size(); ++i)
    {
        if (!chosen[i])
            continue;
        const Place& place = places[i];
        const double pixels = view.pixelsAt(view.at(place.root).distance);
        const double length = std::max(double(place.length) * (0.75 + 0.5 * unitOf(place.id, 31)), least / pixels);
        const GfVec3d stray(unitOf(place.id, 32) - 0.5, unitOf(place.id, 33) - 0.5, unitOf(place.id, 34) - 0.5);
        GfVec3d p = place.root + place.normal * 0.004;
        GfVec3d way = (place.normal * place.lift + place.combed * (1.0 - place.lift) + stray * 0.3).GetNormalized();
        const double droop = 0.18 * std::min(length / 0.15, 2.5);
        points.clear();
        widths.clear();
        for (int k = 0; k <= kPieces; ++k)
        {
            const double part = double(k) / kPieces;
            points.push_back(p);
            widths.push_back(float(pen * (1.0 - 0.8 * part) / pixels));
            p += way * (length / kPieces);
            way = (way + place.combed * 0.4 + GfVec3d(0, -droop, 0)).GetNormalized();
        }
        made += addStrand(points, widths, sight, 0.5, style, place.id, strokes);
    }
    return made;
}

// The styles of a picture by name, and whether the skins with fur show their own lines.
struct Looks
{
    std::map<SdfPath, StyleEdits> edits;

    Looks(bool showsSkin)
    {
        edits[SdfPath("/Skin")].show = showsSkin;
        edits[SdfPath("/Bare")].width = 2.0f;
        edits[SdfPath("/Fur")].width = 1.0f;
    }
};

struct Drawn
{
    Image image;
    size_t strokes = 0;
    double seconds = 0.0;
};

// The lines of the meshes, as the renderer finds them, and then the strokes that `add` makes for the fur. Its number
// is the style they have.
Drawn draw(Scene& scene, const View& view, const Looks& looks, const std::function<size_t(int, Strokes*)>& add)
{
    const double start = now();
    const Frame& frame = view.frame;
    StyleTable styles(frame.settings.styles, [&](const SdfPath& path) {
        const auto found = looks.edits.find(path);
        return found == looks.edits.end() ? nullptr : &found->second;
    }, frame.fullHeight);
    scene.commit(frame, kGoOn);
    std::vector<int> bases;
    for (const Instance& instance : scene.instances())
        bases.push_back(styles.add(instance.mesh->placement.styles[size_t(instance.styles)]));
    // The skins run through each other, as the parts of one animal: no lines for that.
    scene.intersect(std::vector<char>(bases.size(), 0), kGoOn);
    std::vector<Segment> segments;
    findSegments(scene, frame, styles, bases, kGoOn, &segments);
    Strokes strokes;
    joinSegments(segments, styles, &strokes, frame.settings.creaseAngle);
    StyleBinding fur;
    fur.all = SdfPath("/Fur");
    Drawn drawn;
    drawn.strokes = add ? add(styles.add(fur) + StyleTable::index(kLineOutline, false), &strokes) : 0;
    drawn.image.reset(frame.width, frame.height);
    rasterize(strokes, styles, frame.window, &drawn.image);
    drawn.seconds = now() - start;
    return drawn;
}

}  // namespace

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::string out, file;
    int width = 1200, height = 900, count = 30000, seed = 1, radius = 1;
    bool isFull = false;
    double spacing = 6.0, deep = 0.8, away = 1.0, least = 9.0, pen = 2.6, hair = 1.6, rimInCoat = 2.5;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        const auto value = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (arg == "--width") width = std::stoi(value());
        else if (arg == "--height") height = std::stoi(value());
        else if (arg == "--strands") count = std::stoi(value());
        else if (arg == "--seed") seed = std::stoi(value());
        else if (arg == "--spacing") spacing = std::stod(value());
        else if (arg == "--deep") deep = std::stod(value());
        else if (arg == "--radius") radius = std::stoi(value());
        else if (arg == "--away") away = std::stod(value());
        else if (arg == "--least") least = std::stod(value());
        else if (arg == "--pen") pen = std::stod(value());
        else if (arg == "--hair") hair = std::stod(value());
        else if (arg == "--full") isFull = true;
        else if (arg == "--rim") rimInCoat = std::stod(value());
        else if (out.empty()) out = arg;
        else file = arg;
    }
    if (out.empty())
    {
        std::printf("usage: fur <folder for the pictures> [stage.usda] [--strands 30000] [--seed 1] [--width n] [--height n]\n"
                    "           [--spacing 6] [--deep 0.8] [--radius 1] [--away 1] [--least 9] [--pen 2.6] [--hair 1.6] [--rim 2.5] [--full]\n");
        return 2;
    }

    double start = now();
    if (file.empty())
    {
        file = out + "/animal.usda";
        if (!writeGroom(file, makeAnimal(count, seed)))
        {
            std::printf("could not write %s\n", file.c_str());
            return 1;
        }
        std::printf("made %s in %.2f s\n", file.c_str(), now() - start);
        start = now();
    }
    Groom groom;
    std::string report;
    if (!readGroom(file, &groom, &report))
    {
        std::printf("could not read %s: %s\n", file.c_str(), report.c_str());
        return 1;
    }
    std::printf("%s in %.2f s\n", report.c_str(), now() - start);

    // The skins hide what is behind them, and those without fur have lines.
    Scene scene;
    GfRange3d bounds;
    for (size_t s = 0; s < groom.skins.size(); ++s)
    {
        const Skin& skin = groom.skins[s];
        MeshInput input;
        input.points.assign(skin.points.begin(), skin.points.end());
        input.triangles.assign(skin.triangles.begin(), skin.triangles.end());
        for (size_t t = 0; t < skin.triangles.size(); ++t)
            input.triangleFaces.push_back(int(t));
        input.smooth = true;
        input.normals = skin.normals;
        const auto mesh = std::make_shared<Mesh>();
        mesh->build(input);
        Placement placement;
        placement.instances = {GfMatrix4d(1.0)};
        placement.styles = {{}};
        placement.styles[0].all = SdfPath(skin.hasFur() ? "/Skin" : "/Bare");
        placement.instanceStyles = {0};
        placement.primId = int(s);
        scene.setMesh(SdfPath("/" + skin.name), mesh, placement);
        for (const GfVec3f& p : skin.points)
            bounds.UnionWith(GfVec3d(p));
    }
    for (const GfVec3f& p : groom.strands.points)
        bounds.UnionWith(GfVec3d(p));
    scene.applyEdits();
    const View view = viewOf(bounds, width, height, 0.0, away), turned = viewOf(bounds, width, height, 2.0, away);
    scene.commit(view.frame, kGoOn);

    const auto save = [&](const char* name, const Drawn& drawn) {
        const std::string path = out + "/" + name + ".png";
        if (!writePicture(path, drawn.image, kSheet))
            std::printf("could not write %s\n", path.c_str());
        std::printf("%-22s %6zu strokes  %6.2f s\n", name, drawn.strokes, drawn.seconds);
    };
    const Cover plain{view, scene};
    const Wish wish{spacing}, rimOnly{spacing, 1.0, 0.0, 0.0};

    // 1. Strands of the groom.
    const GroomStrands& strands = groom.strands;
    Drawn all, few, coated;
    if (!strands.counts.empty())
    {
        all = draw(scene, view, Looks(false), [&](int style, Strokes* strokes) { return addStrands(strands, nullptr, plain, 0.0, style, strokes); });
        save("1_all_strands", all);
        start = now();
        size_t lost = 0;
        const std::vector<Place> roots = placesOf(strands, groom.skins, scene, &lost);
        if (lost)
            std::printf("%zu strands start on no skin\n", lost);
        const std::vector<char> chosen = choose(roots, view, scene, wish);
        std::printf("chose among %zu strands in %.2f s, and %.0f %% of the choice is the same 2 degrees further around\n",
                    roots.size(), now() - start, 100.0 * sameOf(chosen, choose(roots, turned, scene, wish)));
        few = draw(scene, view, Looks(false), [&](int style, Strokes* strokes) { return addStrands(strands, &chosen, plain, hair, style, strokes); });
        save("1_chosen_strands", few);
        start = now();
        const std::vector<float> coat = coatOf(strands, view, radius);
        std::printf("the coat of all strands in %.2f s\n", now() - start);
        const Cover behind{view, scene, &coat, deep};
        // The coat hides what made the rim dark, so more is wanted there.
        const Wish more{spacing, rimInCoat};
        const std::vector<char> top = choose(roots, view, scene, more);
        coated = draw(scene, view, Looks(false), [&](int style, Strokes* strokes) { return addStrands(strands, &top, behind, hair, style, strokes); });
        save("1_chosen_in_coat", coated);
    }

    // 2. Strokes that are made up on the skin.
    const Drawn today = draw(scene, view, Looks(true), {});
    save("2_meshes_today", today);
    start = now();
    const std::vector<Place> places = placesOf(groom.skins, count);
    const std::vector<char> rim = choose(places, view, scene, rimOnly), both = choose(places, view, scene, wish);
    std::printf("chose among %zu places in %.2f s, and %.0f %% of the choice is the same 2 degrees further around\n",
                places.size(), now() - start, 100.0 * sameOf(both, choose(places, turned, scene, wish)));
    const Drawn tufts = draw(scene, view, Looks(false), [&](int style, Strokes* strokes) { return addTufts(places, rim, plain, least, pen, style, strokes); });
    save("2_tufts_at_rim", tufts);
    const Drawn marks = draw(scene, view, Looks(false), [&](int style, Strokes* strokes) { return addTufts(places, both, plain, least, pen, style, strokes); });
    save("2_tufts_and_shadow", marks);

    if (!strands.counts.empty())
    {
        Drawn sheet;
        sheet.image = sheetOf({&all.image, &few.image, &coated.image, &today.image, &tufts.image, &marks.image}, 3, !isFull);
        const std::string path = out + "/sheet.jpg";
        if (!writePicture(path, sheet.image, GfVec3f(1.0f)))
            std::printf("could not write %s\n", path.c_str());
    }
    return 0;
}
