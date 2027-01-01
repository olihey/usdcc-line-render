#include "core/hairFlow.h"

#include "core/hair.h"
#include "core/hiding.h"
#include "core/locks.h"
#include "core/noise.h"
#include "core/visibility.h"

#include <pxr/base/gf/range2d.h>
#include <pxr/base/gf/rect2i.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

constexpr float kFar = std::numeric_limits<float>::infinity();

// Lengths are pixels as those of a style are.

// How wide a strand is at least in the picture of all of them, and at most where they are far apart. It gets thin over
// the last part of its length, so that locks have a point.
constexpr double kStrandRadius = 1.5, kMostRadius = 8.0, kTip = 0.3;
// By how much the border is evened.
constexpr double kEven = 1.5;
// The picture is made from no more strands than this of one prim: they are wider then.
constexpr size_t kMostStrands = 40000;
// How far beside the window a strand still counts, as a part of it, and how many say how long the strands are.
constexpr double kBesideWindow = 0.1;
constexpr size_t kMeasured = 4096;
// How far beside a strand hair is looked for that is deeper, and how much deeper that has to be. Parts of the length of
// a strand, as the next two are.
constexpr double kBeside = 4.0, kDeeper = 0.015;
// How far under the others a strand still shows, and how far behind the hair a line is hidden.
constexpr double kUnder = 0.025, kBehind = 0.002;
// How much room a line has, against StrandLook::spacing: along the flow where it is the darkest, and at the edge of a lock.
constexpr double kFlowRoom = 11.0 / 6.0, kEdgeRoom = 4.0 / 6.0;
// A line gets thinner from this many times its room on.
constexpr double kFading = 1.35;
// What is wanted of StrandLook::shadow for that room.
constexpr double kUsualShadow = 0.8;
// The light on hair, from 0 to 1, at which lines get fewer and at which there are none.
constexpr double kDark = 0.15, kBright = 0.8;
// How wide lines are against the style, whose width the border has.
constexpr double kFlowPen = 0.55, kEdgePen = 0.85;
// How far apart places on a line are looked at, and over how many of them to each side its width is evened. Every third
// one is a point of the stroke.
constexpr double kStep = 2.0;
constexpr int kEvened = 12, kEvery = 3;
// A strand that is drawn is looked at in up to this many times as many places as the others, one for every few steps.
constexpr int kFiner = 6;
// Of a line: thinner than this part of its pen it is not drawn, and how long it has to be, to be there and to be whole.
constexpr float kThinnest = 0.12f;
constexpr double kShort = 27.0, kLong = 58.0;
// The same for a border, and how far it gets thin at its ends.
constexpr double kShortBorder = 22.0, kBorderTaper = 30.0;
// A hole in the hair has a border if that is longer.
constexpr double kShortHole = 100.0;
// How many points to each side a color is evened over, and how much it changes before a stroke goes on in the next one:
// the most of red, green and blue, as square roots of what they are.
constexpr int kColorEvened = 8;
constexpr float kColorStep = 0.05f;
// Of locks. So many rings near the scalp have no outline: all locks start there, and that would be a knot.
constexpr int kBareRings = 3;
// An outline is drawn where what is this far beside it lies deeper by so many pixels, and where hair is this near.
constexpr double kBesideOutline = 4.0, kDeeperOutline = 5.0, kNearHair = 3.0;
// The border of the hair is left out this near to the outline of a lock, and what is left has to be this long: it is for
// the crown, and not for the scraps beside the tips.
constexpr double kNearOutline = 9.0, kShortRest = 70.0;
// Lines on a lock are at every so many sides of it, and a part of the way before it that does not hide them.
constexpr int kSideStep = 3;
constexpr double kOnTube = 2e-3;
// How far around a border hair and the body are looked for.
constexpr double kAround = 5.0;

double smooth(double from, double to, double x)
{
    return ease(std::clamp((x - from) / (to - from), 0.0, 1.0));
}

// The curves of one instance.
struct Job
{
    const StrandsInstance* instance = nullptr;
    const Strands* strands = nullptr;
    const StrandLook* look = nullptr;
    const HairGuides* guides = nullptr;
    const HairLocks* locks = nullptr;
    GfMatrix4d toWorld{1.0}, fromWorld{1.0};
    double scale = 1.0;   // of lengths in the world against those of the curves
    double length = 0.0;  // of a strand in the middle of all, in the world
    int style = 0;
    double pen = 0.0;  // pixels: the width of the style
    int primId = -1, instanceId = 0;
    uint32_t key = 0;
    size_t every = 1;     // every so many strands are in the picture
};

// A strand in the picture.
struct Place
{
    GfVec2f p{0.0f};
    float depth = 1.0f, distance = 0.0f;
    bool isInside = false, isHidden = false;  // by a surface
};
struct Strand
{
    Place places[kHairPoints];
};

enum Cover : char
{
    kNothing,
    kBlocked,  // hair behind a surface
    kHair,
};

// The nearest strand at every pixel of the frame's window.
struct Picture
{
    GfVec2i origin{0};
    int width = 0, height = 0;
    std::vector<float> distance;
    std::vector<int> job, strand;
    std::vector<char> cover;
    std::vector<float> even;   // how much hair there is around a pixel, from 0 to 1
    std::vector<float> front;  // the distance, evened over the hair around it
    std::vector<float> wider;  // by how much the strand is wider here than it is, to each side
    std::vector<float> along;  // where on the strand it is, from 0 to 1

    void reset(const GfRect2i& window)
    {
        origin = window.GetMin();
        width = window.GetWidth();
        height = window.GetHeight();
        const size_t pixels = size_t(width) * size_t(height);
        distance.assign(pixels, kFar);
        job.assign(pixels, -1);
        strand.assign(pixels, -1);
        cover.assign(pixels, kNothing);
        wider.assign(pixels, 0.0f);
        along.assign(pixels, 0.0f);
    }
    // The number of the pixel that a place is in, or -1 beside the picture.
    std::ptrdiff_t at(const GfVec2f& p) const
    {
        const double x = std::floor(double(p[0])) - origin[0], y = std::floor(double(p[1])) - origin[1];
        if (!(x >= 0.0 && y >= 0.0 && x < width && y < height))
            return -1;
        return std::ptrdiff_t(y) * width + std::ptrdiff_t(x);
    }
    std::ptrdiff_t hairAt(const GfVec2f& p) const
    {
        const std::ptrdiff_t i = at(p);
        return i >= 0 && cover[size_t(i)] == kHair ? i : -1;
    }
};

// Evens numbers by a few box filters. Beyond the picture there is nothing to count.
void blur(std::vector<float>* values, int width, int height, int radius)
{
    std::vector<float> other(values->size());
    for (int pass = 0; pass < 3; ++pass)
        for (const bool isAcross : {true, false})
        {
            const int lines = isAcross ? height : width, length = isAcross ? width : height;
            const size_t by = isAcross ? 1 : size_t(width), next = isAcross ? size_t(width) : 1;
            WorkParallelForN(size_t(lines), [&](size_t begin, size_t end) {
                for (size_t line = begin; line < end; ++line)
                {
                    const float* const in = values->data() + line * next;
                    float* const out = other.data() + line * next;
                    double sum = 0.0;
                    int count = 0;
                    for (int i = -radius; i < length; ++i)
                    {
                        if (i + radius < length)
                        {
                            sum += double(in[size_t(i + radius) * by]);
                            ++count;
                        }
                        if (i - radius - 1 >= 0)
                        {
                            sum -= double(in[size_t(i - radius - 1) * by]);
                            --count;
                        }
                        if (i >= 0)
                            out[size_t(i) * by] = float(std::max(sum, 0.0) / count);
                    }
                }
            });
            std::swap(*values, other);
        }
}

// A point of a line that is being made.
struct InkPoint
{
    GfVec2f p;
    float depth, distance, pen;  // the width, in pixels
    float part;                  // what is left of it
    int job, strand;
    float along;  // on its strand, from 0 to 1
    GfVec3d world;
};

class HairLines
{
public:
    HairLines(const Scene& scene, const Frame& frame, double scale, std::vector<Job> jobs)
        : _scene(scene), _frame(frame), _hairs(scene, frame, scale), _scale(scale), _jobs(std::move(jobs))
    {
    }

    // Puts the strands into the picture. False when `cancelled` stopped it.
    bool look(const std::function<bool()>& cancelled)
    {
        _picture.reset(_frame.window);
        for (size_t j = 0; j < _jobs.size(); ++j)
        {
            Job& job = _jobs[j];
            job.length = _lengthOf(job);
            const std::vector<uint32_t> chosen = _inView(&job);
            std::vector<Strand> strands(chosen.size());
            WorkParallelForN(strands.size(), [&](size_t begin, size_t end) {
                for (size_t i = begin; i < end; ++i)
                    _see(job, chosen[i], &strands[i]);
            });
            if (cancelled())
                return false;
            _cover(int(j), chosen, strands);
            if (cancelled())
                return false;
        }
        const size_t pixels = _picture.distance.size();
        std::vector<float> weight(pixels);
        _picture.front.resize(pixels);
        for (size_t i = 0; i < pixels; ++i)
        {
            weight[i] = _picture.cover[i] == kHair ? 1.0f : 0.0f;
            _picture.front[i] = _picture.cover[i] == kHair ? _picture.distance[i] : 0.0f;
        }
        _picture.even = weight;
        const int w = _picture.width, h = _picture.height;
        blur(&_picture.even, w, h, std::max(1, int(std::lround(kEven * _scale))));
        blur(&_picture.front, w, h, 1);
        blur(&weight, w, h, 1);
        for (size_t i = 0; i < pixels; ++i)
            _picture.front[i] = weight[i] > 0.05f ? _picture.front[i] / weight[i] : kFar;
        return !cancelled();
    }

    // Whether hair lies before a place in the picture.
    bool hides(const GfVec2f& p, double depth) const
    {
        const std::ptrdiff_t i = _picture.hairAt(p);
        // Strands are wider in the picture than they are: it hides what is within the border, which is drawn back by that.
        return i >= 0 && _evenAt(p) > 0.5f && _evenAt(p - _inwards(p) * _picture.wider[size_t(i)]) > 0.5f &&
               double(_picture.front[size_t(i)]) <
                   _hairs.camera().distanceOf(depth) - kBehind * _jobs[size_t(_picture.job[size_t(i)])].length;
    }

    void tell(HairPixels* pixels) const
    {
        pixels->window = GfRect2i(_picture.origin, _picture.width, _picture.height);
        pixels->all.assign(_picture.cover.size(), {});
        WorkParallelForN(pixels->all.size(), [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                if (_picture.cover[i] == kHair)
                {
                    const Job& job = _jobs[size_t(_picture.job[i])];
                    const GfVec2f p(float(_picture.origin[0]) + float(i % size_t(_picture.width)) + 0.5f,
                                    float(_picture.origin[1]) + float(i / size_t(_picture.width)) + 0.5f);
                    const double distance = double(_picture.distance[i]);
                    pixels->all[i] = {job.primId, job.instanceId, job.strands->curveOf(size_t(_picture.strand[i])),
                                      _hairs.camera().at(_hairs.camera().worldAt(p, distance)).depth};
                }
        });
    }

    // The border, as the level line of how much hair there is around a pixel.
    size_t addBorder(Strokes* strokes) const
    {
        const std::vector<std::vector<GfVec2f>> lines = _levelLines();
        std::vector<std::vector<std::vector<InkPoint>>> found(lines.size());
        WorkParallelForN(
            lines.size(),
            [&](size_t begin, size_t end) {
                for (size_t i = begin; i < end; ++i)
                    _ink(lines[i], &found[i]);
            },
            1);
        size_t made = 0;
        for (const auto& runs : found)
            for (const std::vector<InkPoint>& run : runs)
                made += _add(run, 0u, strokes);
        return made;
    }

    // The outlines of locks, and lines along them. Before the border, which goes where those are not. False when
    // `cancelled` stopped it.
    bool addLocks(const std::function<bool()>& cancelled, Strokes* strokes, StrandStats* stats)
    {
        std::vector<Tube> tubes;
        for (size_t j = 0; j < _jobs.size(); ++j)
            for (size_t m = 0; _jobs[j].locks && m < _jobs[j].locks->strands.size(); ++m)
                tubes.push_back({int(j), _jobs[j].locks->middle[m], uint32_t(m), {}});
        if (tubes.empty())
            return true;
        WorkParallelForN(
            tubes.size(),
            [&](size_t begin, size_t end) {
                for (size_t i = begin; i < end; ++i)
                    tubes[i].points = tubeOf(*_jobs[size_t(tubes[i].job)].strands,
                                             _jobs[size_t(tubes[i].job)].locks->strands[tubes[i].number],
                                             _jobs[size_t(tubes[i].job)].toWorld);
            },
            1);
        if (cancelled())
            return false;
        // Tubes hide each other, and nothing else: they are in a scene of their own.
        Scene scene;
        std::vector<Segment> segments;
        StyleSettings plain;
        plain.referenceHeight = 0.0f;
        StyleTable styles(plain, [](const SdfPath&) { return nullptr; });
        if (!_outlines(tubes, cancelled, &scene, &styles, &segments))
            return false;
        Strokes outlines;
        joinSegments(segments, styles, &outlines);
        std::vector<Runs> found(outlines.strokes.size());
        WorkParallelForN(
            found.size(),
            [&](size_t begin, size_t end) {
                for (size_t i = begin; i < end; ++i)
                    _trace(scene, tubes, outlines, outlines.strokes[i], &found[i]);
            },
            1);
        if (cancelled())
            return false;
        _outlined.assign(_picture.distance.size(), 0);
        std::vector<char> isDrawn(tubes.size(), 0);
        const auto add = [&](const std::vector<InkPoint>& run, size_t tube) {
            const uint32_t key = scramble(tubes[tube].number * 64u + 17u) ^ _jobs[size_t(tubes[tube].job)].key;
            stats->strokes += _add(run, scramble(key) | 1u, strokes);
            isDrawn[tube] = 1;
        };
        for (size_t i = 0; i < found.size(); ++i)
            for (const std::vector<InkPoint>& run : found[i])
            {
                add(run, size_t(outlines.points[outlines.strokes[i].begin].primId));
                _mark(run, kNearOutline * _scale, &_outlined);
            }
        if (!_addAlong(scene, tubes, cancelled, add))
            return false;
        stats->drawn += size_t(std::count(isDrawn.begin(), isDrawn.end(), 1));
        return true;
    }

    // Lines on the guides. False when `cancelled` stopped it.
    bool addLines(const std::function<bool()>& cancelled, Strokes* strokes, StrandStats* stats) const
    {
        for (size_t j = 0; j < _jobs.size(); ++j)
        {
            const Job& job = _jobs[j];
            if (!job.guides)
                continue;
            std::vector<std::vector<std::vector<InkPoint>>> found(job.guides->strands.size());
            WorkParallelForN(found.size(), [&](size_t begin, size_t end) {
                for (size_t g = begin; g < end; ++g)
                    if (job.guides->strands[g] < job.strands->count())
                        _follow(int(j), g, &found[g]);
            });
            if (cancelled())
                return false;
            for (size_t g = 0; g < found.size(); ++g)
            {
                stats->drawn += !found[g].empty();
                for (const std::vector<InkPoint>& run : found[g])
                    stats->strokes += _add(run, scramble(job.guides->strands[g] ^ job.key) | 1u, strokes);
            }
        }
        return true;
    }

private:
    using Runs = std::vector<std::vector<InkPoint>>;
    // The form of a lock.
    struct Tube
    {
        int job;
        uint32_t strand;  // that stands for it
        uint32_t number;
        std::vector<GfVec3d> points;  // in the world, see tubeOf()
    };

    // The outlines of tubes, as far as other tubes do not hide them. Each tube is a prim with its number.
    bool _outlines(const std::vector<Tube>& tubes, const std::function<bool()>& cancelled, Scene* scene, StyleTable* styles,
                   std::vector<Segment>* segments) const
    {
        std::vector<std::shared_ptr<Mesh>> meshes(tubes.size());
        WorkParallelForN(
            tubes.size(),
            [&](size_t begin, size_t end) {
                for (size_t i = begin; i < end; ++i)
                    if (!tubes[i].points.empty())
                    {
                        meshes[i] = std::make_shared<Mesh>();
                        meshes[i]->build(_meshOf(tubes[i].points));
                    }
            },
            1);
        for (size_t i = 0; i < tubes.size(); ++i)
        {
            if (!meshes[i])
                continue;
            Placement placement;
            placement.instances = {GfMatrix4d(1.0)};
            placement.styles = {{}};
            placement.instanceStyles = {0};
            placement.primId = int(i);
            scene->setMesh(SdfPath("/Lock" + std::to_string(i)), meshes[i], placement);
        }
        scene->applyEdits();
        Frame frame = _frame;
        frame.settings = {};
        frame.renderTags.clear();
        if (!scene->commit(frame, cancelled))
            return false;
        const std::vector<int> bases(scene->instances().size(), styles->add({}));
        if (!scene->intersect(std::vector<char>(bases.size(), 0), cancelled) ||
            !findSegments(*scene, frame, *styles, bases, cancelled, segments))
            return false;
        const int outline = (bases.empty() ? 0 : bases[0]) + StyleTable::index(kLineOutline, false);
        segments->erase(std::remove_if(segments->begin(), segments->end(),
                                       [&](const Segment& segment) {
                                           return segment.style != outline || segment.elementId < 2 * kLockSides * kBareRings;
                                       }),
                        segments->end());
        return !cancelled();
    }

    // With two faces for each side, from ring to ring, and a cap at both ends.
    static MeshInput _meshOf(const std::vector<GfVec3d>& points)
    {
        MeshInput input;
        for (const GfVec3d& p : points)
            input.points.push_back(GfVec3f(p));
        for (int k = 0; k + 1 < kHairPoints; ++k)
            for (int i = 0; i < kLockSides; ++i)
            {
                const int p = k * kLockSides + i, q = k * kLockSides + (i + 1) % kLockSides;
                input.triangles.push_back(GfVec3i(p, q, q + kLockSides));
                input.triangles.push_back(GfVec3i(p, q + kLockSides, p + kLockSides));
            }
        const int last = (kHairPoints - 1) * kLockSides;
        for (int i = 1; i + 1 < kLockSides; ++i)
        {
            input.triangles.push_back(GfVec3i(0, i + 1, i));
            input.triangles.push_back(GfVec3i(last, last + i, last + i + 1));
        }
        input.smooth = true;
        input.normals.assign(points.size(), GfVec3f(0.0f));
        for (size_t t = 0; t < input.triangles.size(); ++t)
        {
            const GfVec3i& corners = input.triangles[t];
            input.triangleFaces.push_back(int(t));
            const GfVec3d a = points[size_t(corners[0])];
            const GfVec3f facing(GfCross(points[size_t(corners[1])] - a, points[size_t(corners[2])] - a).GetNormalized());
            for (int c = 0; c < 3; ++c)
                input.normals[size_t(corners[c])] += facing;
        }
        for (GfVec3f& normal : input.normals)
            normal.Normalize();
        return input;
    }

    // Whether the body lets a place be seen, or nothing hides.
    bool _isFree(const Scene& scene, const GfVec3d& world) const
    {
        if (!_frame.settings.hideOccluded)
            return true;
        const HairCamera::Seen seen = _hairs.camera().at(world);
        return seen.isInside && scene.firstHit(_hairs.camera().start(seen), world) >= 1.0 - 1e-3;
    }

    // What is drawn of the outline of a tube.
    void _trace(const Scene& tubes, const std::vector<Tube>& all, const Strokes& strokes, const Stroke& stroke, Runs* runs) const
    {
        const HairCamera& camera = _hairs.camera();
        const int number = strokes.points[stroke.begin].primId;
        const Tube& tube = all[size_t(number)];
        const Job& job = _jobs[size_t(tube.job)];
        std::vector<InkPoint> line;
        std::vector<float> wanted;
        // Places that are the same number of pixels apart, as _even() has them.
        double rest = 0.0;
        for (size_t i = stroke.begin; i + 1 < stroke.end; ++i)
        {
            const StrokePoint &a = strokes.points[i], &b = strokes.points[i + 1];
            const GfVec2f way = b.p - a.p;
            const double length = double(way.GetLength()), step = kStep * _scale;
            if (!(length > 0.0))
                continue;
            const GfVec2f side = GfVec2f(-way[1], way[0]) / float(length);
            const int ring = std::clamp(a.elementId / (2 * kLockSides), 0, kHairPoints - 2);
            for (; rest < length; rest += step)
            {
                const float t = float(rest / length);
                const double distance = camera.distanceOf(double(a.depth + (b.depth - a.depth) * t));
                const GfVec2f p = a.p + way * t;
                const GfVec3d world = camera.worldAt(p, distance);
                line.push_back({p, a.depth + (b.depth - a.depth) * t, float(distance), float(job.pen * kEdgePen), 1.0f,
                                tube.job, int(tube.strand), (float(ring) + 0.5f) / float(kHairPoints - 1), world});
                const bool isHair = _picture.hairAt(p) >= 0 || _picture.hairAt(p + side * float(kNearHair * _scale)) >= 0 ||
                                    _picture.hairAt(p - side * float(kNearHair * _scale)) >= 0;
                wanted.push_back(isHair && _isStep(tubes, p, side, distance) && _isFree(_scene, world) ? 1.0f : 0.0f);
            }
            rest -= length;
        }
        _even(line, wanted, runs);
    }

    // Whether what is beside an outline lies far enough behind it: locks that lie on each other are one.
    bool _isStep(const Scene& tubes, const GfVec2f& p, const GfVec2f& side, double distance) const
    {
        const HairCamera& camera = _hairs.camera();
        double deepest = 0.0;
        for (const float sign : {-1.0f, 1.0f})
        {
            const GfVec2f beside = p + side * (sign * float(kBesideOutline * _scale));
            const GfVec3d any = camera.worldAt(beside, distance);
            const GfVec3d start = camera.start(camera.at(any)), way = any - start;
            const Seen seen = tubes.firstSeen(start, start + way * 1000.0);
            if (seen.instance < 0)
                return true;
            deepest = std::max(deepest, camera.at(seen.place).distance);
        }
        return deepest - distance > kDeeperOutline * _scale / camera.pixelsAt(distance);
    }

    // Lines on the tubes, always at the same places of them: what is seen of them where the hair is dark, and where there
    // is none yet.
    bool _addAlong(const Scene& scene, const std::vector<Tube>& tubes, const std::function<bool()>& cancelled,
                   const std::function<void(const std::vector<InkPoint>&, size_t)>& add) const
    {
        std::vector<char> taken(_picture.distance.size(), 0);
        for (int first = 0; first < kSideStep; ++first)
        {
            constexpr size_t kEach = size_t(kLockSides / kSideStep);
            std::vector<std::vector<InkPoint>> lines(tubes.size() * kEach);
            std::vector<std::vector<float>> wanted(lines.size());
            WorkParallelForN(lines.size(), [&](size_t begin, size_t end) {
                for (size_t i = begin; i < end; ++i)
                    _look(scene, tubes[i / kEach], first + int(i % kEach) * kSideStep, &lines[i], &wanted[i]);
            });
            if (cancelled())
                return false;
            for (size_t i = 0; i < lines.size(); ++i)
            {
                for (size_t k = 0; k < lines[i].size(); ++k)
                    if (const std::ptrdiff_t at = _picture.at(lines[i][k].p); at < 0 || taken[size_t(at)])
                        wanted[i][k] = 0.0f;
                Runs runs;
                _even(lines[i], wanted[i], &runs);
                const Job& job = _jobs[size_t(tubes[i / kEach].job)];
                for (const std::vector<InkPoint>& run : runs)
                {
                    add(run, i / kEach);
                    _mark(run, kFlowRoom * double(job.look->spacing) * _scale, &taken);
                }
            }
        }
        return true;
    }

    // A line along one side of a tube, and how much of it is wanted.
    void _look(const Scene& scene, const Tube& tube, int side, std::vector<InkPoint>* line, std::vector<float>* wanted) const
    {
        if (tube.points.empty())
            return;
        const HairCamera& camera = _hairs.camera();
        const Job& job = _jobs[size_t(tube.job)];
        double rest = 0.0;
        for (int k = 2; k + 2 < kHairPoints; ++k)
        {
            const GfVec3d &from = tube.points[size_t(k * kLockSides + side)], &to = tube.points[size_t((k + 1) * kLockSides + side)];
            const HairCamera::Seen a = camera.at(from), b = camera.at(to);
            const double length = double((b.p - a.p).GetLength()), step = kStep * _scale;
            // What is beyond the window is no place for a line, and may be far beyond it.
            if (!a.isInside || !b.isInside || !(length > 0.0))
            {
                if (!line->empty())
                {
                    line->push_back(line->back());
                    wanted->push_back(0.0f);
                }
                continue;
            }
            const GfVec3d along = (to - from).GetNormalized();
            for (; rest < length; rest += step)
            {
                const double t = rest / length;
                const GfVec3d world = from + (to - from) * t;
                const HairCamera::Seen seen = camera.at(world);
                line->push_back({seen.p, seen.depth, float(seen.distance), float(job.pen * kFlowPen), 1.0f, tube.job,
                                 int(tube.strand), float((k + t) / (kHairPoints - 1)), world});
                const double dark = _darkAt(job, world, along);
                const GfVec3d start = camera.start(seen);
                const bool isSeen = dark > 0.0 && _picture.hairAt(seen.p) >= 0 && _isFree(_scene, world) &&
                                    scene.firstHit(start, world - (world - start) * kOnTube) >= 1.0;
                wanted->push_back(isSeen && dark > 0.3 ? 1.0f : 0.0f);
            }
            rest -= length;
        }
    }

    // How dark hair is that goes this way, from 0 to 1, and how much of a line that is worth.
    double _darkAt(const Job& job, const GfVec3d& world, const GfVec3d& along) const
    {
        // Hair shines where it is square to what is half way between the light and the eye.
        const GfVec3d half = (_hairs.light() + _hairs.camera().toEye(world)).GetNormalized();
        const double to = GfDot(along, half), lit = GfDot(along, _hairs.light());
        const double shine = std::pow(std::max(0.0, 1.0 - to * to), 12.0);
        const double light = 0.9 * shine + 0.25 * std::sqrt(std::max(0.0, 1.0 - lit * lit));
        return (1.0 - smooth(kDark, kBright, light)) * double(job.look->shadow) / kUsualShadow;
    }

    // Marks the pixels that are near to a line.
    void _mark(const std::vector<InkPoint>& run, double radius, std::vector<char>* marks) const
    {
        const int r = std::max(1, int(std::lround(radius)));
        for (const InkPoint& ink : run)
        {
            const int x = int(std::floor(ink.p[0])) - _picture.origin[0], y = int(std::floor(ink.p[1])) - _picture.origin[1];
            for (int v = std::max(0, y - r); v <= std::min(_picture.height - 1, y + r); ++v)
                for (int u = std::max(0, x - r); u <= std::min(_picture.width - 1, x + r); ++u)
                    if ((u - x) * (u - x) + (v - y) * (v - y) <= r * r)
                        (*marks)[size_t(v) * size_t(_picture.width) + size_t(u)] = 1;
        }
    }
    bool _isNearOutline(const GfVec2f& p) const
    {
        const std::ptrdiff_t at = _outlined.empty() ? -1 : _picture.at(p);
        return at >= 0 && _outlined[size_t(at)];
    }

    // How long a strand in the middle of all is, in the world. The same from everywhere.
    static double _lengthOf(const Job& job)
    {
        const size_t every = std::max<size_t>(1, job.strands->count() / kMeasured);
        std::vector<double> lengths;
        for (size_t s = 0; s < job.strands->count(); s += every)
        {
            lengths.push_back(0.0);
            for (size_t i = job.strands->firsts()[s]; i + 1 < job.strands->firsts()[s + 1]; ++i)
                lengths.back() += double((job.strands->points()[i + 1] - job.strands->points()[i]).GetLength()) * job.scale;
        }
        if (lengths.empty())
            return 0.0;
        const auto middle = lengths.begin() + std::ptrdiff_t(lengths.size() / 2);
        std::nth_element(lengths.begin(), middle, lengths.end());
        return *middle;
    }

    // The strands that the picture is made from: those in view, or every so many of them. That is a power of two, so that
    // it seldom changes while the camera moves.
    std::vector<uint32_t> _inView(Job* job) const
    {
        const size_t count = job->strands->count();
        std::vector<char> isSeen(count, 0);
        WorkParallelForN(count, [&](size_t begin, size_t end) {
            for (size_t s = begin; s < end; ++s)
            {
                GfRange2d box;
                for (size_t i = job->strands->firsts()[s]; i < job->strands->firsts()[s + 1]; ++i)
                    if (const HairCamera::Seen seen =
                            _hairs.camera().at(job->toWorld.Transform(GfVec3d(job->strands->points()[i])));
                        seen.isInside)
                        box.UnionWith(seen.clip);
                const double most = 1.0 + 2.0 * kBesideWindow;
                isSeen[s] = !box.IsEmpty() && box.GetMin()[0] < most && box.GetMin()[1] < most && box.GetMax()[0] > -most &&
                            box.GetMax()[1] > -most;
            }
        });
        const size_t seen = size_t(std::count(isSeen.begin(), isSeen.end(), 1));
        for (job->every = 1; seen > kMostStrands * job->every;)
            job->every *= 2;
        std::vector<uint32_t> chosen;
        for (size_t s = 0; s < count; s += job->every)
            if (isSeen[s])
                chosen.push_back(uint32_t(s));
        return chosen;
    }

    // Where a strand is in the picture.
    void _see(const Job& job, size_t strand, Strand* seen) const
    {
        GfVec3d points[kHairPoints];
        spreadStrand(*job.strands, strand, job.toWorld, kHairPoints, points);
        _see(points, kHairPoints, seen->places);
    }
    void _see(const GfVec3d* points, int count, Place* places) const
    {
        for (int k = 0; k < count; ++k)
        {
            const HairCamera::Seen at = _hairs.camera().at(points[k]);
            Place& place = places[k];
            place = {at.p, at.depth, float(at.distance), at.isInside, false};
            // Behind the near plane nothing is asked for.
            place.isHidden = at.isInside && _frame.settings.hideOccluded &&
                             _scene.firstHit(_hairs.camera().start(at), points[k]) < 1.0 - 1e-3;
        }
    }

    // How much hair there is around a place, between the middles of the pixels.
    float _evenAt(const GfVec2f& p) const
    {
        const int w = _picture.width, h = _picture.height;
        const float x = std::clamp(p[0] - float(_picture.origin[0]) - 0.5f, 0.0f, float(w - 1)),
                    y = std::clamp(p[1] - float(_picture.origin[1]) - 0.5f, 0.0f, float(h - 1));
        const int left = int(x), low = int(y), right = std::min(left + 1, w - 1), high = std::min(low + 1, h - 1);
        const auto at = [&](int u, int v) { return _picture.even[size_t(v) * size_t(w) + size_t(u)]; };
        const float across = x - float(left), up = y - float(low);
        return (at(left, low) * (1.0f - across) + at(right, low) * across) * (1.0f - up) +
               (at(left, high) * (1.0f - across) + at(right, high) * across) * up;
    }
    // The way to where there is more hair, or nothing in the middle of it.
    GfVec2f _inwards(const GfVec2f& p) const
    {
        const float by = std::max(1.0f, float(_scale));
        const GfVec2f way(_evenAt(p + GfVec2f(by, 0)) - _evenAt(p - GfVec2f(by, 0)),
                          _evenAt(p + GfVec2f(0, by)) - _evenAt(p - GfVec2f(0, by)));
        const float length = way.GetLength();
        return length > 1e-4f ? way / length : GfVec2f(0.0f);
    }
    // A place on the level line, drawn back to where the outermost strand ends. In a thin lock it stops in its middle.
    GfVec2f _drawnBack(const GfVec2f& p) const
    {
        const GfVec2f way = _inwards(p);
        const int look = std::max(2, int(std::lround(2.0 * _scale)));
        float back = -1.0f;
        for (int i = 0; i <= look && back < 0.0f; ++i)
            if (const std::ptrdiff_t at = _picture.hairAt(p + way * float(i)); at >= 0)
                back = _picture.wider[size_t(at)];
        GfVec2f place = p;
        float most = _evenAt(p);
        for (float gone = 0.0f; gone < back;)
        {
            const float step = std::min(0.5f, back - gone);
            const GfVec2f next = place + way * step;
            const float even = _evenAt(next);
            if (even < most)
                break;
            most = even;
            place = next;
            gone += step;
        }
        return place;
    }

    void _cover(int number, const std::vector<uint32_t>& chosen, const std::vector<Strand>& strands)
    {
        const Job& job = _jobs[size_t(number)];
        // Where strands are far apart they are wide enough to touch each other.
        std::vector<float> wide(strands.size());
        for (size_t s = 0; s < strands.size(); ++s)
            wide[s] = float(0.5 * std::sqrt(std::max(0.0, double((*job.strands->areas())[chosen[s]]) * double(job.every))) *
                            job.scale);
        const int width = _picture.width, height = _picture.height;
        // Of those that stand for others as well the gaps are larger.
        const double most = kMostRadius * std::sqrt(double(job.every)) * _scale;
        const auto radiusAt = [&](size_t s, double along, double distance) {
            const double whole = std::clamp(double(wide[s]) * _hairs.camera().pixelsAt(distance), kStrandRadius * _scale, most);
            return int(std::lround(whole * std::min(1.0, (1.0 - along) / kTip)));
        };
        // Half the width that the curve itself has there, in pixels.
        const std::vector<float>& widths = job.strands->widths();
        const auto ownAt = [&](size_t s, double along, double distance) {
            if (widths.empty())
                return 0.0;
            const size_t first = job.strands->firsts()[chosen[s]], last = job.strands->firsts()[chosen[s] + 1] - 1;
            const size_t i = first + size_t(std::lround(along * double(last - first)));
            return 0.5 * double(widths[i]) * job.scale * _hairs.camera().pixelsAt(distance);
        };
        const float margin = float(most + 1.0);
        // Bands of rows, so that threads do not meet.
        const size_t bands = std::min<size_t>(32, size_t(std::max(height, 1)));
        WorkParallelForN(
            bands,
            [&](size_t begin, size_t end) {
                for (size_t band = begin; band < end; ++band)
                {
                    const int low = int(band * size_t(height) / bands), high = int((band + 1) * size_t(height) / bands);
                    for (size_t s = 0; s < strands.size(); ++s)
                        for (int k = 0; k + 1 < kHairPoints; ++k)
                        {
                            const Place &a = strands[s].places[k], &b = strands[s].places[k + 1];
                            if (!a.isInside || !b.isInside ||
                                std::max(a.p[1], b.p[1]) + margin < float(low + _picture.origin[1]) ||
                                std::min(a.p[1], b.p[1]) - margin >= float(high + _picture.origin[1]))
                                continue;
                            // Wide dots need not be at every pixel.
                            const int least = std::min(radiusAt(s, double(k) / (kHairPoints - 1), double(a.distance)),
                                                       radiusAt(s, double(k + 1) / (kHairPoints - 1), double(b.distance)));
                            const int steps = std::max(1, int(std::ceil(double((b.p - a.p).GetLength()) / std::max(1.0, least / 3.0))));
                            for (int i = 0; i <= steps; ++i)
                            {
                                const float t = float(i) / float(steps), distance = a.distance + (b.distance - a.distance) * t;
                                const GfVec2f p = a.p + (b.p - a.p) * t;
                                const bool isHidden = (t < 0.5f ? a : b).isHidden;
                                const double along = (double(k) + double(t)) / (kHairPoints - 1);
                                const int radius = radiusAt(s, along, double(distance));
                                const double wider = std::max(0.0, double(radius) + 0.5 - ownAt(s, along, double(distance)));
                                _dot(int(std::floor(p[0])) - _picture.origin[0], int(std::floor(p[1])) - _picture.origin[1],
                                     radius, low, high, width, distance, float(wider), float(along), isHidden, number,
                                     int(chosen[s]));
                            }
                        }
                }
            },
            1);
    }

    void _dot(int x, int y, int radius, int low, int high, int width, float distance, float wider, float along,
              bool isHidden, int job, int strand)
    {
        for (int v = std::max(low, y - radius); v <= std::min(high - 1, y + radius); ++v)
            for (int u = std::max(0, x - radius); u <= std::min(width - 1, x + radius); ++u)
            {
                if ((u - x) * (u - x) + (v - y) * (v - y) > radius * radius)
                    continue;
                const size_t at = size_t(v) * size_t(width) + size_t(u);
                if (isHidden)
                {
                    if (_picture.cover[at] == kNothing)
                        _picture.cover[at] = kBlocked;
                }
                else if (distance < _picture.distance[at])
                {
                    _picture.distance[at] = distance;
                    _picture.job[at] = job;
                    _picture.strand[at] = strand;
                    _picture.cover[at] = kHair;
                    _picture.wider[at] = wider;
                    _picture.along[at] = along;
                }
            }
    }

    // Where there is hair to one side of a line and none to the other, as chains of points. One that goes around has its
    // first point again at its end.
    std::vector<std::vector<GfVec2f>> _levelLines() const
    {
        const int w = _picture.width, h = _picture.height;
        const auto value = [&](int x, int y) { return _picture.even[size_t(y) * size_t(w) + size_t(x)] - 0.5f; };
        // Between a pixel and the next one to the right is edge 2i, and to the next one up 2i + 1. Each has up to two
        // others that its line goes on to, one in each of the squares beside it.
        std::vector<int64_t> links(size_t(w) * size_t(h) * 4, -1);
        std::vector<int64_t> crossed;
        const auto link = [&](int64_t a, int64_t b) {
            for (const auto& [from, to] : {std::make_pair(a, b), std::make_pair(b, a)})
            {
                int64_t* const both = &links[size_t(from) * 2];
                if (both[0] < 0)
                    crossed.push_back(from);
                both[both[0] < 0 ? 0 : 1] = to;
            }
        };
        for (int y = 0; y + 1 < h; ++y)
            for (int x = 0; x + 1 < w; ++x)
            {
                const bool in[4] = {value(x, y) > 0.0f, value(x + 1, y) > 0.0f, value(x + 1, y + 1) > 0.0f,
                                    value(x, y + 1) > 0.0f};
                if (in[0] == in[1] && in[1] == in[2] && in[2] == in[3])
                    continue;
                const int64_t at = int64_t(y) * w + x;
                const int64_t edges[4] = {2 * at, 2 * (at + 1) + 1, 2 * (at + w), 2 * at + 1};
                int64_t ends[4];
                int count = 0;
                for (int e = 0; e < 4; ++e)
                    if (in[e] != in[(e + 1) % 4])
                        ends[count++] = edges[e];
                for (int i = 0; i + 1 < count; i += 2)
                    link(ends[i], ends[i + 1]);
            }
        const auto place = [&](int64_t edge) {
            const int x = int(edge / 2 % w), y = int(edge / 2 / w);
            const bool isUp = edge % 2 != 0;
            const float a = value(x, y), b = isUp ? value(x, y + 1) : value(x + 1, y), t = a / (a - b);
            return GfVec2f(float(_picture.origin[0] + x) + 0.5f + (isUp ? 0.0f : t),
                           float(_picture.origin[1] + y) + 0.5f + (isUp ? t : 0.0f));
        };
        std::vector<char> used(size_t(w) * size_t(h) * 2, 0);
        std::vector<std::vector<GfVec2f>> lines;
        // Those that end somewhere first, from one of their ends.
        for (const bool isOpen : {true, false})
            for (const int64_t start : crossed)
            {
                if (used[size_t(start)] || (isOpen && links[size_t(start) * 2 + 1] >= 0))
                    continue;
                std::vector<GfVec2f> line;
                for (int64_t edge = start; edge >= 0;)
                {
                    used[size_t(edge)] = 1;
                    line.push_back(place(edge));
                    const int64_t* const next = &links[size_t(edge) * 2];
                    edge = next[0] >= 0 && !used[size_t(next[0])] ? next[0]
                           : next[1] >= 0 && !used[size_t(next[1])] ? next[1]
                                                                   : -1;
                }
                if (!isOpen)
                    line.push_back(line.front());
                lines.push_back(std::move(line));
            }
        return lines;
    }

    // The runs of a border that are drawn.
    void _ink(const std::vector<GfVec2f>& line, std::vector<std::vector<InkPoint>>* runs) const
    {
        const bool isRound = line.size() > 2 && line.front() == line.back();
        const int n = int(line.size()) - (isRound ? 1 : 0), span = std::max(1, int(std::lround(4.0 * _scale)));
        if (n < 12 * span || (isRound && _isSmallHole(line)))
            return;
        const HairCamera& camera = _hairs.camera();
        const int look = std::max(2, int(std::lround(kAround * _scale)));
        std::vector<GfVec2f> back(line.size());
        for (size_t i = 0; i < line.size(); ++i)
            back[i] = _drawnBack(line[i]);
        std::vector<InkPoint> run;
        const auto end = [&] {
            _taper(&run, runs);
            run.clear();
        };
        // Every point is a pixel from the next, which is more than a stroke needs.
        const int step = std::max(1, int(std::lround(2.0 * _scale)));
        for (int i = 0; i < n + (isRound ? step : 0); i += step)
        {
            // Evened along itself, as a hand draws it.
            GfVec2f p(0.0f);
            for (int k = -span; k <= span; ++k)
                p += back[size_t(isRound ? ((i + k) % n + n) % n : std::clamp(i + k, 0, n - 1))];
            p /= float(2 * span + 1);
            std::ptrdiff_t nearest = -1;
            for (int v = -look; v <= look; ++v)
                for (int u = -look; u <= look; ++u)
                    if (const std::ptrdiff_t at = _picture.hairAt(p + GfVec2f(float(u), float(v)));
                        at >= 0 && (nearest < 0 || _picture.distance[size_t(at)] < _picture.distance[size_t(nearest)]))
                        nearest = at;
            if (nearest < 0 || _isNearOutline(p) || _isBlocked(p, double(_picture.distance[size_t(nearest)]), look))
            {
                end();
                continue;
            }
            const int job = _picture.job[size_t(nearest)];
            if (!run.empty() && run.back().job != job)
                end();
            const float distance = _picture.distance[size_t(nearest)];
            const GfVec3d world = camera.worldAt(p, double(distance));
            run.push_back({p, camera.at(world).depth, distance, float(_jobs[size_t(job)].pen), 1.0f, job,
                           _picture.strand[size_t(nearest)], _picture.along[size_t(nearest)], world});
        }
        end();
    }

    bool _isSmallHole(const std::vector<GfVec2f>& line) const
    {
        double length = 0.0;
        for (size_t i = 0; i + 1 < line.size(); ++i)
            length += double((line[i + 1] - line[i]).GetLength());
        if (length >= kShortHole * _scale)
            return false;
        // The hair is beyond it, as seen from its leftmost place.
        const GfVec2f left = *std::min_element(line.begin(), line.end(),
                                               [](const GfVec2f& a, const GfVec2f& b) { return a[0] < b[0]; });
        return _inwards(left)[0] < 0.0f;
    }

    // Whether a surface lies before the border there: hair that goes behind the body ends at a line of the body, and not
    // at one of its own.
    bool _isBlocked(const GfVec2f& p, double distance, int look) const
    {
        if (!_frame.settings.hideOccluded)
            return false;
        for (const GfVec2f& by : {GfVec2f(0, 0), GfVec2f(1, 0), GfVec2f(-1, 0), GfVec2f(0, 1), GfVec2f(0, -1)})
        {
            const GfVec3d world = _hairs.camera().worldAt(p + by * float(look), distance);
            const HairCamera::Seen seen = _hairs.camera().at(world);
            if (_scene.firstHit(_hairs.camera().start(seen), world) < 1.0 - 1e-3)
                return true;
        }
        return false;
    }

    // Makes a border thin at its ends, if it is long enough.
    void _taper(std::vector<InkPoint>* run, std::vector<std::vector<InkPoint>>* runs) const
    {
        if (run->size() < 2)
            return;
        std::vector<double> sums{0.0};
        for (size_t i = 1; i < run->size(); ++i)
            sums.push_back(sums.back() + double(((*run)[i].p - (*run)[i - 1].p).GetLength()));
        const bool isRest = _jobs[size_t(run->front().job)].locks;
        if (sums.back() < (isRest ? kShortRest : kShortBorder) * _scale)
            return;
        if (run->front().p != run->back().p)
        {
            const double reach = std::min(kBorderTaper * _scale, 0.45 * sums.back());
            for (size_t i = 0; i < run->size(); ++i)
                (*run)[i].part = std::max(kThinnest, float(smooth(0.0, 1.0, std::min(sums[i], sums.back() - sums[i]) / reach)));
        }
        runs->push_back(*run);
    }

    // What is drawn of a guide.
    void _follow(int number, size_t guide, std::vector<std::vector<InkPoint>>* runs) const
    {
        const Job& job = _jobs[size_t(number)];
        const size_t strand = job.guides->strands[guide];
        const float* const room = &job.guides->room[guide * size_t(kHairPoints)];
        GfVec3d coarse[kHairPoints];
        spreadStrand(*job.strands, strand, job.toWorld, kHairPoints, coarse);
        double across = 0.0;
        HairCamera::Seen last = _hairs.camera().at(coarse[0]);
        for (int k = 1; k < kHairPoints; ++k)
        {
            const HairCamera::Seen next = _hairs.camera().at(coarse[k]);
            if (last.isInside && next.isInside)
                across += double((next.p - last.p).GetLength());
            last = next;
        }
        // So many places for each of those that the room is known for.
        const int finer = std::clamp(int(across / (kHairPoints * 2.0 * kStep * _scale)), 1, kFiner);
        const int count = (kHairPoints - 1) * finer + 1;
        std::vector<GfVec3d> world(static_cast<size_t>(count));
        std::vector<Place> places(static_cast<size_t>(count));
        spreadStrand(*job.strands, strand, job.toWorld, count, world.data());
        _see(world.data(), count, places.data());
        std::vector<InkPoint> line;
        std::vector<float> wanted;
        const auto end = [&] {
            _even(line, wanted, runs);
            line.clear();
            wanted.clear();
        };
        for (int n = 0; n + 1 < count; ++n)
        {
            const size_t k = size_t(n);
            const Place &a = places[k], &b = places[k + 1];
            if (!a.isInside || !b.isInside || a.isHidden || b.isHidden)
            {
                end();
                continue;
            }
            const GfVec2f way = b.p - a.p;
            const float length = way.GetLength();
            const GfVec2f side = length > 1e-3f ? GfVec2f(-way[1], way[0]) / length : GfVec2f(0.0f);
            const GfVec3d along = (world[k + 1] - world[k]).GetNormalized();
            const int steps = std::max(1, int(std::lround(double(length) / (kStep * _scale))));
            for (int i = 0; i < steps; ++i)
            {
                const float t = float(i) / float(steps);
                InkPoint point{a.p + way * t,
                               a.depth + (b.depth - a.depth) * t,
                               a.distance + (b.distance - a.distance) * t,
                               0.0f,
                               1.0f,
                               number,
                               int(strand),
                               (float(n) + t) / float(count - 1),
                               world[k] + (world[k + 1] - world[k]) * double(t)};
                double atEdge = 0.0;
                const int c = n / finer;
                const float part = (float(n % finer) + t) / float(finer);
                wanted.push_back(
                    float(_wanted(job, point, side, along, double(room[c] + (room[c + 1] - room[c]) * part), &atEdge)));
                point.pen = float(job.pen * (kFlowPen + (kEdgePen - kFlowPen) * atEdge));
                line.push_back(point);
            }
        }
        end();
    }

    // How much of a line is wanted at a place of a guide, from 0 to 1. `room` is as the curves have it.
    double _wanted(const Job& job, const InkPoint& point, const GfVec2f& side, const GfVec3d& along, double room,
                   double* atEdge) const
    {
        const std::ptrdiff_t at = _picture.hairAt(point.p);
        if (at < 0)
            return 0.0;
        const double distance = double(point.distance), under = kUnder * job.length, deeper = kDeeper * job.length;
        const double onTop = 1.0 - smooth(0.5 * under, under, distance - double(_picture.front[size_t(at)]));
        double edge = 0.0;
        for (const float sign : {-1.0f, 1.0f})
            if (const std::ptrdiff_t beside = _picture.hairAt(point.p + side * (sign * float(kBeside * _scale))); beside >= 0)
                edge = std::max(edge, smooth(0.6 * deeper, 1.4 * deeper, double(_picture.front[size_t(beside)]) - distance));
        const double dark = _darkAt(job, point.world, along);
        // In the pixels of a style, and against what is asked for.
        const double wide = room * job.scale * _hairs.camera().pixelsAt(distance) / (_scale * double(job.look->spacing));
        *atEdge = edge * smooth(1.0, kFading, wide / kEdgeRoom);
        return onTop * std::max(*atEdge, smooth(1.0, kFading, wide * dark / kFlowRoom));
    }

    // Evens how wide a line is along it, which also makes its ends thin, and cuts out what is too thin.
    void _even(const std::vector<InkPoint>& line, const std::vector<float>& wanted,
               std::vector<std::vector<InkPoint>>* runs) const
    {
        const int n = int(line.size());
        std::vector<float> sums(size_t(n) + 1, 0.0f);
        for (int i = 0; i < n; ++i)
            sums[size_t(i) + 1] = sums[size_t(i)] + wanted[size_t(i)];
        const auto widthAt = [&](int i) {
            const int a = std::max(0, i - kEvened), b = std::min(n, i + kEvened + 1);
            return std::min(1.0f, 1.25f * (sums[size_t(b)] - sums[size_t(a)]) / float(2 * kEvened + 1));
        };
        int begin = 0;
        for (int i = 0; i <= n; ++i)
        {
            if (i < n && widthAt(i) > kThinnest)
                continue;
            // Short ones get thin too, so that none comes or goes at once.
            const float whole = float(smooth(kShort, kLong, (i - begin) * kStep));
            if (whole > 0.05f && i - begin >= 2)
            {
                std::vector<InkPoint> run;
                for (int k = begin; k < i; ++k)
                    if ((k - begin) % kEvery == 0 || k == i - 1)
                    {
                        run.push_back(line[size_t(k)]);
                        run.back().part = widthAt(k) * whole;
                    }
                runs->push_back(std::move(run));
            }
            begin = i + 1;
        }
    }

    size_t _add(const std::vector<InkPoint>& run, uint32_t brush, Strokes* strokes) const
    {
        const Job& job = _jobs[size_t(run.front().job)];
        const bool isRound = run.size() > 2 && run.front().p == run.back().p;
        Stroke stroke{strokes->points.size(), 0, job.style, strokes->strokes.size(), isRound, false, false};
        for (const InkPoint& ink : run)
        {
            StrokePoint point;
            point.p = ink.p;
            point.depth = ink.depth;
            point.width = ink.pen * ink.part;
            point.part = float(double(point.width) / std::max(job.pen, 1e-6));
            const bool isFirst = strokes->points.size() == stroke.begin;
            point.distance = isFirst ? 0.0f : strokes->points.back().distance + (ink.p - strokes->points.back().p).GetLength();
            point.primId = job.primId;
            point.instanceId = job.instanceId;
            point.elementId = _jobs[size_t(ink.job)].strands->curveOf(size_t(ink.strand));
            const GfVec3d own = job.fromWorld.Transform(ink.world) * job.scale;
            point.place = GfVec4d(own[0], own[1], own[2], 1.0) / _hairs.camera().divisor(double(ink.distance));
            strokes->points.push_back(point);
        }
        stroke.end = strokes->points.size();
        stroke.brush = brush;
        _addColored(run, stroke, strokes);
        return 1;
    }

    // Adds a stroke as it is, or in pieces if its strands have colors that change on the way.
    void _addColored(const std::vector<InkPoint>& run, Stroke stroke, Strokes* strokes) const
    {
        const size_t count = run.size();
        std::vector<GfVec3f> colors;
        for (const InkPoint& ink : run)
            if (const std::optional<GfVec3f> color =
                    _jobs[size_t(ink.job)].instance->lineColorAt(size_t(ink.strand), double(ink.along)))
                colors.push_back(*color);
        if (colors.size() != count)
        {
            strokes->strokes.push_back(stroke);
            return;
        }
        // Sums up to each point: strands beside each other may have colors of their own.
        std::vector<GfVec3d> sums(count + 1, GfVec3d(0.0));
        for (size_t i = 0; i < count; ++i)
            sums[i + 1] = sums[i] + GfVec3d(colors[i]);
        const auto meanOf = [&](size_t from, size_t to) { return GfVec3f((sums[to] - sums[from]) / double(to - from)); };
        for (size_t i = 0; i < count; ++i)
            colors[i] = meanOf(i > size_t(kColorEvened) ? i - size_t(kColorEvened) : 0, std::min(i + size_t(kColorEvened) + 1, count));
        const auto isOther = [](const GfVec3f& a, const GfVec3f& b) {
            float most = 0.0f;
            for (int c = 0; c < 3; ++c)
                most = std::max(most, std::abs(std::sqrt(std::max(a[c], 0.0f)) - std::sqrt(std::max(b[c], 0.0f))));
            return most > kColorStep;
        };
        std::vector<size_t> cuts{0};
        for (size_t i = 1; i + 1 < count; ++i)
            if (isOther(colors[i], colors[cuts.back()]))
                cuts.push_back(i);
        cuts.push_back(count - 1);
        // Each has points of its own.
        const std::vector<StrokePoint> points(strokes->points.begin() + std::ptrdiff_t(stroke.begin), strokes->points.end());
        strokes->points.resize(stroke.begin);
        for (size_t c = 0; c + 1 < cuts.size(); ++c)
        {
            Stroke piece = stroke;
            piece.color = colors[(cuts[c] + cuts[c + 1]) / 2];
            if (cuts.size() > 2)
            {
                piece.closed = false;
                piece.ends[0] = c > 0 || stroke.closed ? kEndCut : stroke.ends[0];
                piece.ends[1] = c + 2 < cuts.size() || stroke.closed ? kEndCut : stroke.ends[1];
            }
            piece.begin = strokes->points.size();
            strokes->points.insert(strokes->points.end(), points.begin() + std::ptrdiff_t(cuts[c]),
                                   points.begin() + std::ptrdiff_t(cuts[c + 1]) + 1);
            piece.end = strokes->points.size();
            strokes->strokes.push_back(piece);
        }
    }

    const Scene& _scene;
    const Frame& _frame;
    HairDrawer _hairs;
    double _scale;
    std::vector<Job> _jobs;
    Picture _picture;
    std::vector<char> _outlined;  // pixels near the outlines of locks. Empty without any
};

}  // namespace

bool addHairFlow(const Scene& scene, const Frame& frame, const std::function<bool()>& cancelled, StyleTable* styles,
                 Strokes* strokes, StrandStats* stats, HairPixels* pixels)
{
    std::vector<Job> jobs;
    for (const StrandsInstance& instance : scene.strands())
    {
        const StrandPlacement& placement = *instance.placement;
        if (!isLongHair(placement.look.draw))
            continue;
        const size_t count = instance.strands->count();
        const size_t binding = size_t(placement.instanceStyles[size_t(instance.index)]);
        const int style = styles->add(placement.styles[binding]) + StyleTable::index(kLineAuthored, false);
        if (!styles->draws(style))
            continue;
        Job job;
        job.instance = &instance;
        job.strands = instance.strands;
        job.look = &placement.look;
        job.guides = placement.look.draw == StrandLook::Draw::kFlow ? placement.guides.get() : nullptr;
        job.locks = placement.look.draw == StrandLook::Draw::kLocks ? placement.locks.get() : nullptr;
        job.toWorld = placement.instances[size_t(instance.index)];
        job.fromWorld = job.toWorld.GetInverse();
        job.scale = std::cbrt(std::abs(job.toWorld.GetDeterminant3()));
        job.style = style;
        job.pen = double(styles->styles()[size_t(style)].width);
        job.primId = placement.primId;
        job.instanceId = instance.index;
        job.key = scramble(hairKeyOf(*instance.id) + uint32_t(instance.index));
        jobs.push_back(job);
        ++stats->prims;
        stats->strands += count;
    }
    if (jobs.empty() || frame.window.IsEmpty())
        return true;
    HairLines flow(scene, frame, styles->scale(), std::move(jobs));
    if (!flow.look(cancelled))
        return false;
    if (frame.settings.hideOccluded)
        hideWhere([&flow](const GfVec2f& p, double depth) { return flow.hides(p, depth); }, *styles, strokes);
    if (pixels)
        flow.tell(pixels);
    if (!flow.addLocks(cancelled, strokes, stats))
        return false;
    stats->strokes += flow.addBorder(strokes);
    return flow.addLines(cancelled, strokes, stats) && !cancelled();
}

}  // namespace usdcc_npr
