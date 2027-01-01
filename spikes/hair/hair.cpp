// Spike: long hair as lines, two ways. Outlines and a few lines along the flow, found in a picture of all strands, and
// the lines of surfaces that are put around locks of strands. See README.md.
#include "core/rasterizer.h"
#include "core/renderer.h"
#include "core/scene.h"
#include "core/stroke.h"
#include "core/strands.h"
#include "core/visibility.h"

#include <pxr/base/gf/camera.h>
#include <pxr/base/gf/frustum.h>
#include <pxr/base/work/loops.h>
#include <pxr/imaging/hio/image.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/basisCurves.h>
#include <pxr/usd/usdGeom/camera.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/xformCache.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <numeric>
#include <random>

using namespace pxr;
using namespace usdcc_npr;

namespace {

const GfVec3f kSheet(0.93f, 0.92f, 0.87f), kInk(0.03f, 0.022f, 0.02f);
const auto kGoOn = [] { return false; };
constexpr int kAlong = 32;  // points of a strand, the same share of its length apart
constexpr float kFar = std::numeric_limits<float>::infinity();

double now()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

double smooth(double from, double to, double x)
{
    const double t = std::clamp((x - from) / (to - from), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// What the numbers of the program are. Lengths are pixels of a picture 1080 high.
struct Options
{
    double radius = 2.0;    // of a strand in the coat
    double blur = 3.0;      // how much the edge of the hair is evened
    double reach = 4.0;     // how far beside a strand another lock is looked for
    double step = 0.015;    // how much deeper that has to be, as a part of the length of a strand
    double apart = 7.0;     // between two edges of locks
    double flow = 11.0;     // between two lines along the flow, where the hair is dark
    double shortest = 45.0;
    double pen = 2.4;
    int locks = 90;
    int sides = 12;
};

// ---- What a stage has ----------------------------------------------------------------------------------------------

struct Surface3
{
    std::string name;
    VtVec3fArray points;
    VtVec3iArray triangles;
};

struct Model
{
    std::vector<Surface3> body, hairMeshes;
    std::vector<GfVec3f> strands;  // kAlong points each
    double length = 1.0;           // of a strand in the middle of all
    size_t count() const { return strands.size() / kAlong; }
    GfVec3d at(size_t strand, double along) const
    {
        const double x = std::clamp(along, 0.0, 1.0) * (kAlong - 1);
        const int i = std::min(int(x), kAlong - 2);
        const GfVec3f* p = &strands[strand * kAlong + size_t(i)];
        return GfVec3d(p[0]) + GfVec3d(p[1] - p[0]) * (x - i);
    }
};

Model readModel(const UsdStageRefPtr& stage, double time)
{
    Model model;
    UsdGeomXformCache places{UsdTimeCode(time)};
    std::vector<double> lengths;
    for (const UsdPrim& prim : stage->Traverse())
    {
        const GfMatrix4d place = places.GetLocalToWorldTransform(prim);
        VtVec3fArray points;
        if (const UsdGeomMesh mesh{prim})
        {
            VtIntArray counts, indices;
            if (!mesh.GetPointsAttr().Get(&points, time) || !mesh.GetFaceVertexCountsAttr().Get(&counts, time) ||
                !mesh.GetFaceVertexIndicesAttr().Get(&indices, time))
                continue;
            Surface3 surface;
            surface.name = prim.GetName().GetString();
            for (const GfVec3f& p : points)
                surface.points.push_back(GfVec3f(place.Transform(GfVec3d(p))));
            size_t first = 0;
            for (const int count : counts)
            {
                for (int i = 1; i + 1 < count; ++i)
                    surface.triangles.push_back(GfVec3i(indices[first], indices[first + size_t(i)], indices[first + size_t(i) + 1]));
                first += size_t(count);
            }
            const bool isHair = prim.GetParent().GetName() == TfToken("HairMesh");
            (isHair ? model.hairMeshes : model.body).push_back(std::move(surface));
        }
        else if (const UsdGeomBasisCurves curves{prim})
        {
            VtIntArray counts;
            TfToken type, basis, wrap;
            if (!curves.GetPointsAttr().Get(&points, time) || !curves.GetCurveVertexCountsAttr().Get(&counts, time))
                continue;
            curves.GetTypeAttr().Get(&type);
            curves.GetBasisAttr().Get(&basis);
            curves.GetWrapAttr().Get(&wrap);
            StrandsInput input;
            for (const GfVec3f& p : points)
                input.points.push_back(GfVec3f(place.Transform(GfVec3d(p))));
            input.counts.assign(counts.cbegin(), counts.cend());
            input.kind = type == UsdGeomTokens->linear     ? CurveKind::kLinear
                         : basis == UsdGeomTokens->bezier  ? CurveKind::kBezier
                         : basis == UsdGeomTokens->bspline ? CurveKind::kBSpline
                                                           : CurveKind::kCatmullRom;
            input.wrap = wrap == UsdGeomTokens->pinned ? CurveWrap::kPinned : CurveWrap::kOpen;
            const Strands strands(input);
            for (size_t s = 0; s < strands.count(); ++s)
            {
                const size_t first = strands.firsts()[s], end = strands.firsts()[s + 1];
                std::vector<double> sums{0.0};
                for (size_t i = first + 1; i < end; ++i)
                    sums.push_back(sums.back() + double((strands.points()[i] - strands.points()[i - 1]).GetLength()));
                lengths.push_back(sums.back());
                size_t piece = 0;
                for (int k = 0; k < kAlong; ++k)
                {
                    const double wanted = sums.back() * k / (kAlong - 1);
                    while (piece + 2 < sums.size() && sums[piece + 1] < wanted)
                        ++piece;
                    const double size = std::max(sums[piece + 1] - sums[piece], 1e-12);
                    const GfVec3f a = strands.points()[first + piece], b = strands.points()[first + piece + 1];
                    model.strands.push_back(a + (b - a) * float(std::clamp((wanted - sums[piece]) / size, 0.0, 1.0)));
                }
            }
        }
    }
    if (!lengths.empty())
    {
        std::nth_element(lengths.begin(), lengths.begin() + long(lengths.size() / 2), lengths.end());
        model.length = lengths[lengths.size() / 2];
    }
    return model;
}

// ---- The camera ----------------------------------------------------------------------------------------------------

struct View
{
    Frame frame;
    GfMatrix4d toClip, fromClip;
    GfVec3d eye, light;
    double scale = 1.0;  // pixels for one of a picture 1080 high

    struct Seen
    {
        GfVec2f p{0.0f};
        float depth = 0.0f;
        double distance = 0.0;
        bool isBefore = false;
    };
    Seen at(const GfVec3d& world) const
    {
        const GfVec4d clip = GfVec4d(world[0], world[1], world[2], 1.0) * toClip;
        Seen seen;
        seen.isBefore = clip[3] > 1e-3;
        if (!seen.isBefore)
            return seen;
        seen.p = GfVec2f(float((clip[0] / clip[3] * 0.5 + 0.5) * frame.width), float((clip[1] / clip[3] * 0.5 + 0.5) * frame.height));
        seen.depth = float(clip[2] / clip[3] * 0.5 + 0.5);
        seen.distance = clip[3];
        return seen;
    }
    bool isIn(const Seen& seen, double guard = 0.1) const
    {
        return seen.isBefore && seen.p[0] > -guard * frame.width && seen.p[0] < (1.0 + guard) * frame.width &&
               seen.p[1] > -guard * frame.height && seen.p[1] < (1.0 + guard) * frame.height;
    }
};

View viewOf(const UsdStageRefPtr& stage, double time, int height)
{
    const GfCamera camera = UsdGeomCamera(stage->GetPrimAtPath(SdfPath("/Camera"))).GetCamera(time);
    const GfFrustum frustum = camera.GetFrustum();
    View view;
    view.frame.height = height;
    view.frame.width = int(std::lround(height * camera.GetAspectRatio()));
    view.frame.fullHeight = height;
    view.frame.window = GfRect2i(GfVec2i(0), view.frame.width, height);
    view.frame.view = frustum.ComputeViewMatrix();
    view.frame.projection = frustum.ComputeProjectionMatrix();
    view.toClip = view.frame.view * view.frame.projection;
    view.fromClip = view.toClip.GetInverse();
    const GfMatrix4d toWorld = view.frame.view.GetInverse();
    view.eye = toWorld.ExtractTranslation();
    view.light = toWorld.TransformDir(GfVec3d(-0.45, 0.75, 0.5)).GetNormalized();
    view.scale = height / 1080.0;
    Settings& settings = view.frame.settings;
    settings.styles.referenceHeight = 1080.0f;
    settings.styles.paper.show = true;
    settings.styles.paper.color = kSheet;
    settings.styles.line.color = kInk;
    settings.styles.line.width = 1.6f;
    return view;
}

// ---- The coat: a picture of all strands ----------------------------------------------------------------------------

enum Cover : char
{
    kNothing,
    kHair,
    kBlocked,  // hair, but something of the body is before it
};

struct Coat
{
    int width = 0, height = 0;
    std::vector<float> distance;  // of the nearest strand
    std::vector<int> strand;
    std::vector<float> along;
    std::vector<char> cover;
    std::vector<float> even;      // how much hair there is around a pixel, from 0 to 1
    std::vector<float> front;     // the distance, evened over the hair around it

    bool isIn(int x, int y) const { return x >= 0 && y >= 0 && x < width && y < height; }
    size_t index(const GfVec2f& p) const
    {
        return size_t(std::clamp(int(p[1]), 0, height - 1)) * size_t(width) + size_t(std::clamp(int(p[0]), 0, width - 1));
    }
    bool isIn(const GfVec2f& p) const { return isIn(int(std::floor(p[0])), int(std::floor(p[1]))); }
};

// Evens numbers by a few box filters, which count only where `weight` is.
void blur(std::vector<float>* values, int width, int height, int radius)
{
    std::vector<float> other(values->size());
    for (int pass = 0; pass < 3; ++pass)
        for (const bool isAcross : {true, false})
        {
            const int lines = isAcross ? height : width, length = isAcross ? width : height;
            const int by = isAcross ? 1 : width, next = isAcross ? width : 1;
            WorkParallelForN(size_t(lines), [&](size_t begin, size_t end) {
                for (size_t line = begin; line < end; ++line)
                {
                    const float* in = &(*values)[line * size_t(next)];
                    float* out = &other[line * size_t(next)];
                    double sum = 0.0;
                    for (int i = -radius; i < length; ++i)
                    {
                        if (i + radius < length)
                            sum += double(in[(i + radius) * by]);
                        if (i - radius - 1 >= 0)
                            sum -= double(in[(i - radius - 1) * by]);
                        if (i >= 0)
                            out[i * by] = float(sum / (2 * radius + 1));
                    }
                }
            });
            std::swap(*values, other);
        }
}

struct Strand2
{
    View::Seen seen[kAlong];
    bool isHidden[kAlong];  // by the body
};

std::vector<Strand2> project(const Model& model, const View& view, const Scene& body)
{
    std::vector<Strand2> all(model.count());
    WorkParallelForN(all.size(), [&](size_t begin, size_t end) {
        for (size_t s = begin; s < end; ++s)
            for (int k = 0; k < kAlong; ++k)
            {
                const GfVec3d world(model.strands[s * kAlong + size_t(k)]);
                const View::Seen seen = all[s].seen[k] = view.at(world);
                all[s].isHidden[k] = view.isIn(seen) && body.firstHit(view.eye, world) < 1.0 - 1e-3;
            }
    });
    return all;
}

Coat coatOf(const std::vector<Strand2>& strands, const View& view, const Options& options)
{
    Coat coat;
    const int width = coat.width = view.frame.width, height = coat.height = view.frame.height;
    const size_t pixels = size_t(width) * size_t(height);
    coat.distance.assign(pixels, kFar);
    coat.strand.assign(pixels, -1);
    coat.along.assign(pixels, 0.0f);
    coat.cover.assign(pixels, kNothing);
    const int radius = std::max(1, int(std::lround(options.radius * view.scale)));
    // Bands of rows, so that threads do not meet.
    const size_t bands = 16;
    WorkParallelForN(bands, [&](size_t begin, size_t end) {
        for (size_t band = begin; band < end; ++band)
        {
            const int low = int(band * size_t(height) / bands), high = int((band + 1) * size_t(height) / bands);
            for (size_t s = 0; s < strands.size(); ++s)
                for (int k = 0; k + 1 < kAlong; ++k)
                {
                    const View::Seen &a = strands[s].seen[k], &b = strands[s].seen[k + 1];
                    if (!view.isIn(a) || !view.isIn(b) || std::max(a.p[1], b.p[1]) + radius < low || std::min(a.p[1], b.p[1]) - radius >= high)
                        continue;
                    const int steps = std::max(1, int(std::ceil((b.p - a.p).GetLength())));
                    for (int i = 0; i <= steps; ++i)
                    {
                        const float t = float(i) / float(steps), distance = float(a.distance + (b.distance - a.distance) * t);
                        const GfVec2f p = a.p + (b.p - a.p) * t;
                        const bool isHidden = strands[s].isHidden[t < 0.5f ? k : k + 1];
                        const int x = int(std::floor(p[0])), y = int(std::floor(p[1]));
                        for (int v = std::max(low, y - radius); v <= std::min(high - 1, y + radius); ++v)
                            for (int u = std::max(0, x - radius); u <= std::min(width - 1, x + radius); ++u)
                            {
                                if ((u - x) * (u - x) + (v - y) * (v - y) > radius * radius)
                                    continue;
                                const size_t at = size_t(v) * size_t(width) + size_t(u);
                                if (isHidden)
                                {
                                    if (coat.cover[at] == kNothing)
                                        coat.cover[at] = kBlocked;
                                    continue;
                                }
                                if (distance >= coat.distance[at])
                                    continue;
                                coat.distance[at] = distance;
                                coat.strand[at] = int(s);
                                coat.along[at] = (float(k) + t) / float(kAlong - 1);
                                coat.cover[at] = kHair;
                            }
                    }
                }
        }
    });
    coat.even.resize(pixels);
    coat.front.resize(pixels);
    for (size_t i = 0; i < pixels; ++i)
    {
        coat.even[i] = coat.cover[i] == kHair ? 1.0f : 0.0f;
        coat.front[i] = coat.cover[i] == kHair ? coat.distance[i] : 0.0f;
    }
    std::vector<float> weight(pixels);
    for (size_t i = 0; i < pixels; ++i)
        weight[i] = coat.cover[i] == kHair ? 1.0f : 0.0f;
    blur(&coat.even, width, height, std::max(1, int(std::lround(options.blur * view.scale))));
    blur(&coat.front, width, height, 1);
    blur(&weight, width, height, 1);
    for (size_t i = 0; i < pixels; ++i)
        coat.front[i] = weight[i] > 0.05f ? coat.front[i] / weight[i] : kFar;
    return coat;
}

// ---- Strokes -------------------------------------------------------------------------------------------------------

struct InkPoint
{
    GfVec2f p;
    float depth, width;
};

void addStroke(const std::vector<InkPoint>& points, int style, int id, bool isClosed, Strokes* strokes)
{
    if (points.size() < 2)
        return;
    Stroke stroke{strokes->points.size(), 0, style, strokes->strokes.size(), isClosed, false, false};
    for (const InkPoint& ink : points)
    {
        StrokePoint point;
        point.p = ink.p;
        point.depth = ink.depth;
        point.width = ink.width;
        const bool isFirst = strokes->points.size() == stroke.begin;
        point.distance = isFirst ? 0.0f : strokes->points.back().distance + (ink.p - strokes->points.back().p).GetLength();
        point.primId = 100;
        point.instanceId = 0;
        point.elementId = id;
        strokes->points.push_back(point);
    }
    stroke.end = strokes->points.size();
    stroke.brush = uint32_t(id) * 2u + 1u;
    strokes->strokes.push_back(stroke);
}

// Thin at both ends.
void taper(std::vector<InkPoint>* points, double length)
{
    std::vector<double> sums{0.0};
    for (size_t i = 1; i < points->size(); ++i)
        sums.push_back(sums.back() + double(((*points)[i].p - (*points)[i - 1].p).GetLength()));
    const double reach = std::max(1e-6, std::min(length, 0.45 * sums.back()));
    for (size_t i = 0; i < points->size(); ++i)
        (*points)[i].width *= float(std::max(0.12, smooth(0.0, 1.0, std::min(sums[i], sums.back() - sums[i]) / reach)));
}

// ---- The first way: from the strands -------------------------------------------------------------------------------

// The border of the hair, as the level line of how much hair there is around a pixel. Left out where the body is
// before the hair: it has its own lines there.
//
// With `fills` it is drawn only where no line of a lock is near.
size_t addBorder(const Coat& coat, const Scene& body, const View& view, const Options& options, int style, bool fills, Strokes* strokes)
{
    std::vector<char> taken;
    if (fills)
    {
        taken.assign(size_t(coat.width) * size_t(coat.height), 0);
        const int r = int(std::lround(9.0 * view.scale));
        for (const Stroke& stroke : strokes->strokes)
            for (size_t i = stroke.begin; i + 1 < stroke.end && strokes->points[stroke.begin].primId >= 100; ++i)
            {
                const GfVec2f a = strokes->points[i].p, way = strokes->points[i + 1].p - a;
                const int steps = std::max(1, int(way.GetLength() / 3.0f));
                for (int k = 0; k <= steps; ++k)
                    for (int v = -r; v <= r; ++v)
                        for (int u = -r; u <= r; ++u)
                            if (const GfVec2f q = a + way * (float(k) / float(steps)) + GfVec2f(float(u), float(v)); u * u + v * v <= r * r && coat.isIn(q))
                                taken[coat.index(q)] = 1;
            }
    }
    const int w = coat.width, h = coat.height;
    constexpr float kLevel = 0.5f;
    const auto value = [&](int x, int y) { return coat.even[size_t(y) * size_t(w) + size_t(x)] - kLevel; };
    // Where the line crosses each edge between two pixels: to the right, and up.
    std::map<std::pair<int64_t, int>, std::vector<std::pair<int64_t, int>>> links;
    const auto place = [&](const std::pair<int64_t, int>& edge) {
        const int x = int(edge.first % w), y = int(edge.first / w);
        const float a = value(x, y), b = edge.second == 0 ? value(x + 1, y) : value(x, y + 1), t = a / (a - b);
        return edge.second == 0 ? GfVec2f(float(x) + t + 0.5f, float(y) + 0.5f) : GfVec2f(float(x) + 0.5f, float(y) + t + 0.5f);
    };
    for (int y = 0; y + 1 < h; ++y)
        for (int x = 0; x + 1 < w; ++x)
        {
            const float v[4] = {value(x, y), value(x + 1, y), value(x + 1, y + 1), value(x, y + 1)};
            const int mask = (v[0] > 0) | (v[1] > 0) << 1 | (v[2] > 0) << 2 | (v[3] > 0) << 3;
            if (mask == 0 || mask == 15)
                continue;
            const int64_t at = int64_t(y) * w + x;
            const std::pair<int64_t, int> edges[4] = {{at, 0}, {at + 1, 1}, {at + w, 0}, {at, 1}};
            std::vector<int> crossed;
            for (int e = 0; e < 4; ++e)
                if ((v[e] > 0) != (v[(e + 1) % 4] > 0))
                    crossed.push_back(e);
            for (size_t i = 0; i + 1 < crossed.size(); i += 2)
            {
                links[edges[crossed[i]]].push_back(edges[crossed[i + 1]]);
                links[edges[crossed[i + 1]]].push_back(edges[crossed[i]]);
            }
        }
    std::map<std::pair<int64_t, int>, bool> used;
    size_t made = 0;
    const int look = std::max(2, int(std::lround(5.0 * view.scale)));
    for (const auto& [start, others] : links)
    {
        if (used[start])
            continue;
        std::vector<GfVec2f> line;
        for (std::pair<int64_t, int> edge = start;;)
        {
            used[edge] = true;
            line.push_back(place(edge));
            bool goesOn = false;
            for (const auto& other : links[edge])
                if (!used[other])
                {
                    edge = other;
                    goesOn = true;
                    break;
                }
            if (!goesOn)
                break;
        }
        // Evened along itself, as a hand draws it.
        const int n = int(line.size()), span = std::max(1, int(std::lround(4 * view.scale)));
        if (n < 12 * span)
            continue;
        std::vector<InkPoint> run;
        const auto end = [&] {
            double length = 0.0;
            for (size_t i = 1; i < run.size(); ++i)
                length += double((run[i].p - run[i - 1].p).GetLength());
            if (length > options.shortest * 0.5 * view.scale)
            {
                taper(&run, 30.0 * view.scale);
                addStroke(run, style, int(made), false, strokes);
                ++made;
            }
            run.clear();
        };
        for (int i = 0; i <= n; ++i)
        {
            GfVec2f p(0.0f);
            for (int k = -span; k <= span; ++k)
                p += line[size_t(((i + k) % n + n) % n)];
            p /= float(2 * span + 1);
            bool isBlocked = false;
            float nearest = kFar;
            for (int v = -look; v <= look; v += 2)
                for (int u = -look; u <= look; u += 2)
                {
                    const GfVec2f q = p + GfVec2f(float(u), float(v));
                    if (!coat.isIn(q))
                        continue;
                    nearest = std::min(nearest, coat.distance[coat.index(q)]);
                }
            // Hair that goes behind the body ends at a line of the body, and not at one of its own.
            if (nearest < kFar)
                for (const GfVec2f& by : {GfVec2f(0, 0), GfVec2f(1, 0), GfVec2f(-1, 0), GfVec2f(0, 1), GfVec2f(0, -1)})
                {
                    const GfVec2f q = p + by * float(look);
                    const GfVec3d away = view.fromClip.Transform(GfVec3d(2.0 * q[0] / w - 1.0, 2.0 * q[1] / h - 1.0, 0.9)) - view.eye;
                    // As far along the camera's axis as the hair there.
                    const double along = -view.frame.view.TransformDir(away)[2];
                    isBlocked = isBlocked || body.firstHit(view.eye, view.eye + away * (double(nearest) / along)) < 1.0;
                }
            const bool isAtEdge = p[0] < 2 || p[1] < 2 || p[0] > w - 3 || p[1] > h - 3;
            if (isBlocked || isAtEdge || nearest == kFar || (fills && coat.isIn(p) && taken[coat.index(p)]))
            {
                end();
                continue;
            }
            const double c = view.frame.projection[2][2], d = view.frame.projection[3][2];
            run.push_back({p, float((-c * nearest + d) / nearest * 0.5 + 0.5), float(options.pen * view.scale)});
        }
        end();
    }
    return made;
}

// A number of its own for each strand, the same in every picture.
std::vector<uint32_t> orderOf(size_t count)
{
    std::vector<uint32_t> order(count);
    std::iota(order.begin(), order.end(), 0u);
    std::mt19937 random(7);
    for (size_t i = count; i > 1; --i)
        std::swap(order[i - 1], order[random() % i]);
    return order;
}

struct FlowCount
{
    size_t edges = 0, lines = 0;
};

// Pieces of strands: first those at which a lock ends before another one, then a few along the flow. Strands come in
// their own order, and a piece is left out where another one is close.
//
// `memory`, if there is one, has the strands that were drawn in the picture before, longest first: they come before all
// others, so a line stays as long as it may. It gets those of this picture.
struct Memory
{
    std::vector<uint32_t> edges, lines;
};

FlowCount addFlow(const Model& model, const std::vector<Strand2>& strands, const Coat& coat, const View& view, const Options& options,
                  int style, Memory* memory, Strokes* strokes)
{
    FlowCount flow;
    const double scale = view.scale;
    const std::vector<uint32_t> own = orderOf(strands.size());
    std::vector<char> taken(size_t(coat.width) * size_t(coat.height), 0);
    const auto take = [&](const GfVec2f& p, double radius) {
        const int r = int(std::ceil(radius)), x = int(p[0]), y = int(p[1]);
        for (int v = std::max(0, y - r); v <= std::min(coat.height - 1, y + r); ++v)
            for (int u = std::max(0, x - r); u <= std::min(coat.width - 1, x + r); ++u)
                if ((u - x) * (u - x) + (v - y) * (v - y) <= radius * radius)
                    taken[size_t(v) * size_t(coat.width) + size_t(u)] = 1;
    };
    struct Sample
    {
        InkPoint ink;
        bool isTop = false, isEdge = false;
        float apart = 0.0f;  // for a line along the flow: how far others have to be, or 0 where none is wanted
    };
    const double deeper = options.step * model.length, slack = 0.012 * model.length;
    std::vector<std::vector<Sample>> all(strands.size());
    WorkParallelForN(strands.size(), [&](size_t begin, size_t end) {
        for (size_t s = begin; s < end; ++s)
        {
            const Strand2& strand = strands[s];
            for (int k = 0; k + 1 < kAlong; ++k)
            {
                const View::Seen &a = strand.seen[k], &b = strand.seen[k + 1];
                if (!view.isIn(a) || !view.isIn(b))
                {
                    all[s].push_back({});
                    continue;
                }
                const GfVec2f way = b.p - a.p;
                const float length = way.GetLength();
                const GfVec2f side = length > 1e-3f ? GfVec2f(-way[1], way[0]) / length : GfVec2f(0.0f);
                const GfVec3d tangent = (GfVec3d(model.strands[s * kAlong + size_t(k) + 1]) - GfVec3d(model.strands[s * kAlong + size_t(k)])).GetNormalized();
                const int steps = std::max(1, int(std::ceil(length / (2.0 * scale))));
                for (int i = 0; i < steps; ++i)
                {
                    const float t = float(i) / float(steps);
                    const GfVec2f p = a.p + way * t;
                    const double distance = a.distance + (b.distance - a.distance) * t;
                    Sample sample;
                    sample.ink = {p, a.depth + (b.depth - a.depth) * t, float(options.pen * scale)};
                    if (coat.isIn(p) && !strand.isHidden[k] && !strand.isHidden[k + 1] && coat.cover[coat.index(p)] == kHair)
                    {
                        sample.isTop = distance <= double(coat.distance[coat.index(p)]) + slack;
                        for (const float sign : {-1.0f, 1.0f})
                        {
                            const GfVec2f q = p + side * (sign * float(options.reach * scale));
                            if (coat.isIn(q) && coat.cover[coat.index(q)] == kHair &&
                                double(coat.front[coat.index(q)]) > distance + deeper)
                                sample.isEdge = sample.isTop;
                        }
                        // Hair shines where the light and the eye are square to it.
                        const GfVec3d half = (view.light + (view.eye - model.at(s, (k + double(t)) / (kAlong - 1))).GetNormalized()).GetNormalized();
                        const double along = GfDot(tangent, half), shine = std::pow(std::max(0.0, 1.0 - along * along), 12.0);
                        const double lit = GfDot(tangent, view.light), dull = 1.0 - std::sqrt(std::max(0.0, 1.0 - lit * lit));
                        const double light = std::clamp(shine * 0.9 + 0.25 - 0.25 * dull, 0.0, 1.0);
                        sample.apart = light > 0.75 ? 0.0f : float(options.flow * scale * (1.0 + 2.5 * smooth(0.15, 0.75, light)));
                    }
                    all[s].push_back(sample);
                }
            }
        }
    });
    for (const bool wantsEdges : {true, false})
    {
        std::vector<uint32_t> order;
        std::vector<char> isOld(strands.size(), 0);
        if (memory)
            for (const uint32_t s : wantsEdges ? memory->edges : memory->lines)
                if (!isOld[s])
                {
                    isOld[s] = 1;
                    order.push_back(s);
                }
        for (const uint32_t s : own)
            if (!isOld[s])
                order.push_back(s);
        std::vector<std::pair<double, uint32_t>> drawn;
        for (const uint32_t s : order)
        {
            const std::vector<Sample>& samples = all[s];
            std::vector<std::pair<size_t, size_t>> runs;
            size_t start = 0;
            int missed = 0;
            bool isOpen = false;
            size_t last = 0;
            // Small gaps do not end a piece.
            for (size_t i = 0; i <= samples.size(); ++i)
            {
                const bool isWanted = i < samples.size() && samples[i].isTop && (wantsEdges ? samples[i].isEdge : samples[i].apart > 0.0f) &&
                                      coat.isIn(samples[i].ink.p) && !taken[coat.index(samples[i].ink.p)];
                if (isWanted)
                {
                    if (!isOpen)
                        start = i;
                    isOpen = true;
                    missed = 0;
                    last = i;
                }
                else if (isOpen && (i == samples.size() || ++missed > 4))
                {
                    runs.push_back({start, last + 1});
                    isOpen = false;
                }
            }
            for (const auto& [from, to] : runs)
            {
                std::vector<InkPoint> points;
                double length = 0.0;
                for (size_t i = from; i < to; ++i)
                {
                    points.push_back(samples[i].ink);
                    if (i > from)
                        length += double((samples[i].ink.p - samples[i - 1].ink.p).GetLength());
                }
                // One that is there goes on until it is much shorter.
                if (length < options.shortest * scale * (wantsEdges ? 1.0 : 1.4) * (isOld[s] ? 0.6 : 1.0))
                    continue;
                drawn.push_back({-length, s});
                for (InkPoint& point : points)
                    point.width *= wantsEdges ? 0.85f : 0.55f;
                taper(&points, (wantsEdges ? 40.0 : 70.0) * scale);
                addStroke(points, style, int(s), false, strokes);
                for (size_t i = from; i < to; ++i)
                    take(samples[i].ink.p, wantsEdges ? options.apart * scale : std::max(double(samples[i].apart), 2.0));
                ++(wantsEdges ? flow.edges : flow.lines);
            }
        }
        if (memory)
        {
            std::sort(drawn.begin(), drawn.end());
            std::vector<uint32_t>& kept = wantsEdges ? memory->edges : memory->lines;
            kept.clear();
            for (const auto& [length, s] : drawn)
                kept.push_back(s);
        }
    }
    return flow;
}

// Cuts away what the hair hides of the lines of the body.
void hideBehind(const Coat& coat, const View& view, double slack, Strokes* strokes)
{
    Strokes left;
    const double c = view.frame.projection[2][2], d = view.frame.projection[3][2];
    for (const Stroke& stroke : strokes->strokes)
    {
        const auto isSeen = [&](const StrokePoint& point) {
            if (!coat.isIn(point.p))
                return true;
            // The distance from the camera again.
            const double distance = d / (2.0 * double(point.depth) - 1.0 + c);
            const size_t at = coat.index(point.p);
            return !(coat.even[at] > 0.5f && double(coat.front[at]) < distance - slack);
        };
        size_t begin = left.points.size();
        const auto end = [&] {
            if (left.points.size() - begin >= 2)
            {
                Stroke piece = stroke;
                piece.begin = begin;
                piece.end = left.points.size();
                piece.closed = false;
                left.strokes.push_back(piece);
            }
            else
                left.points.resize(begin);
            begin = left.points.size();
        };
        for (size_t i = stroke.begin; i + 1 < stroke.end; ++i)
        {
            const StrokePoint &a = strokes->points[i], &b = strokes->points[i + 1];
            const int steps = std::max(1, int(std::ceil((b.p - a.p).GetLength() / 2.0f)));
            for (int k = i == stroke.begin ? 0 : 1; k <= steps; ++k)
            {
                const StrokePoint point = k == 0 ? a : k == steps ? b : mix(a, b, double(k) / steps);
                if (isSeen(point))
                    left.points.push_back(point);
                else
                    end();
            }
        }
        end();
    }
    *strokes = std::move(left);
}

// ---- The second way: locks -----------------------------------------------------------------------------------------

// Which lock each strand is of: those that lie close along all of their way. Found once.
std::vector<int> locksOf(const Model& model, int count)
{
    constexpr int kParts = 6;
    const size_t strands = model.count();
    std::vector<float> features(strands * kParts * 3);
    for (size_t s = 0; s < strands; ++s)
        for (int k = 0; k < kParts; ++k)
        {
            const GfVec3d p = model.at(s, double(k) / (kParts - 1));
            for (int c = 0; c < 3; ++c)
                features[(s * kParts + size_t(k)) * 3 + size_t(c)] = float(p[c]);
        }
    const size_t size = kParts * 3;
    const auto away = [&](size_t s, const float* middle) {
        float sum = 0.0f;
        for (size_t i = 0; i < size; ++i)
        {
            const float d = features[s * size + i] - middle[i];
            sum += d * d;
        }
        return sum;
    };
    // The first middles are far from each other.
    std::mt19937 random(3);
    std::vector<float> middles(&features[0], &features[size]), nearest(strands, kFar);
    for (int m = 1; m < count; ++m)
    {
        double sum = 0.0;
        for (size_t s = 0; s < strands; ++s)
            sum += double(nearest[s] = std::min(nearest[s], away(s, &middles[size_t(m - 1) * size])));
        double at = std::uniform_real_distribution<double>(0.0, sum)(random);
        size_t pick = 0;
        while (pick + 1 < strands && (at -= double(nearest[pick])) > 0.0)
            ++pick;
        middles.insert(middles.end(), &features[pick * size], &features[pick * size] + size);
    }
    std::vector<int> lock(strands, 0);
    for (int round = 0; round < 25; ++round)
    {
        WorkParallelForN(strands, [&](size_t begin, size_t end) {
            for (size_t s = begin; s < end; ++s)
            {
                float least = kFar;
                for (int m = 0; m < count; ++m)
                    if (const float d = away(s, &middles[size_t(m) * size]); d < least)
                    {
                        least = d;
                        lock[s] = m;
                    }
            }
        });
        std::vector<double> sums(middles.size(), 0.0);
        std::vector<size_t> counts(size_t(count), 0);
        for (size_t s = 0; s < strands; ++s)
        {
            ++counts[size_t(lock[s])];
            for (size_t i = 0; i < size; ++i)
                sums[size_t(lock[s]) * size + i] += double(features[s * size + i]);
        }
        for (int m = 0; m < count; ++m)
            for (size_t i = 0; i < size && counts[size_t(m)]; ++i)
                middles[size_t(m) * size + i] = float(sums[size_t(m) * size + i] / double(counts[size_t(m)]));
    }
    return lock;
}

// A tube around each lock: along the middle of its strands, as wide and as flat as they are spread, closed at both ends.
std::vector<Surface3> tubesOf(const Model& model, const std::vector<int>& lock, const Options& options)
{
    std::vector<std::vector<uint32_t>> members(size_t(options.locks));
    for (size_t s = 0; s < lock.size(); ++s)
        members[size_t(lock[s])].push_back(uint32_t(s));
    std::vector<Surface3> tubes(members.size());
    const int sides = options.sides;
    WorkParallelForN(members.size(), [&](size_t begin, size_t end) {
        for (size_t m = begin; m < end; ++m)
        {
            if (members[m].size() < 4)
                continue;
            GfVec3d middles[kAlong];
            for (int k = 0; k < kAlong; ++k)
            {
                GfVec3d sum(0.0);
                for (const uint32_t s : members[m])
                    sum += GfVec3d(model.strands[size_t(s) * kAlong + size_t(k)]);
                middles[k] = sum / double(members[m].size());
            }
            Surface3& tube = tubes[m];
            tube.name = "Lock" + std::to_string(m);
            GfVec3d u(1, 0, 0);
            for (int k = 0; k < kAlong; ++k)
            {
                const GfVec3d way = (middles[std::min(k + 1, kAlong - 1)] - middles[std::max(k - 1, 0)]).GetNormalized();
                u -= way * GfDot(u, way);
                if (u.GetLengthSq() < 1e-6)
                    u = GfCross(way, std::abs(way[2]) < 0.9 ? GfVec3d(0, 0, 1) : GfVec3d(0, 1, 0));
                u.Normalize();
                const GfVec3d v = GfCross(way, u);
                // How the strands are spread across the way, and the square root of that.
                double uu = 1e-8, uv = 0.0, vv = 1e-8;
                for (const uint32_t s : members[m])
                {
                    const GfVec3d d = GfVec3d(model.strands[size_t(s) * kAlong + size_t(k)]) - middles[k];
                    const double x = GfDot(d, u), y = GfDot(d, v);
                    uu += x * x / double(members[m].size());
                    uv += x * y / double(members[m].size());
                    vv += y * y / double(members[m].size());
                }
                const double root = std::sqrt(std::max(uu * vv - uv * uv, 0.0)), t = std::sqrt(uu + vv + 2.0 * root);
                const double a = (uu + root) / t, b = uv / t, c = (vv + root) / t;
                const double x = double(k) / (kAlong - 1);
                // Of a disc that is filled evenly the spread is half the radius. Pointed at its end.
                const double size = 1.8 * std::sqrt(std::max(0.0, 1.0 - std::pow(x, 5.0))) * (k == 0 ? 0.3 : 1.0) + 1e-3;
                for (int i = 0; i < sides; ++i)
                {
                    const double turn = 2.0 * M_PI * i / sides, p = std::cos(turn), q = std::sin(turn);
                    tube.points.push_back(GfVec3f(middles[k] + (u * (a * p + b * q) + v * (b * p + c * q)) * size));
                }
            }
            for (int k = 0; k + 1 < kAlong; ++k)
                for (int i = 0; i < sides; ++i)
                {
                    const int p = k * sides + i, q = k * sides + (i + 1) % sides;
                    tube.triangles.push_back(GfVec3i(p, q, q + sides));
                    tube.triangles.push_back(GfVec3i(p, q + sides, p + sides));
                }
            for (const int first : {0, (kAlong - 1) * sides})
                for (int i = 1; i + 1 < sides; ++i)
                    tube.triangles.push_back(first == 0 ? GfVec3i(first, first + i + 1, first + i) : GfVec3i(first, first + i, first + i + 1));
        }
    });
    tubes.erase(std::remove_if(tubes.begin(), tubes.end(), [](const Surface3& tube) { return tube.points.empty(); }), tubes.end());
    return tubes;
}

// A few lines along each tube, always at the same places on it: what is seen of them, and only where the hair is dark.
size_t addTubeFlow(const std::vector<Surface3>& tubes, const Scene& scene, const View& view, const Options& options, int style, Strokes* strokes)
{
    size_t made = 0;
    std::vector<char> taken(size_t(view.frame.width) * size_t(view.frame.height), 0);
    const auto index = [&](const GfVec2f& p) { return size_t(p[1]) * size_t(view.frame.width) + size_t(p[0]); };
    const auto isIn = [&](const GfVec2f& p) { return p[0] >= 0 && p[1] >= 0 && p[0] < view.frame.width && p[1] < view.frame.height; };
    const int sides = options.sides;
    for (int round = 0; round < 3; ++round)
        for (size_t m = 0; m < tubes.size(); ++m)
            for (int i = round; i < sides; i += 3)
            {
                std::vector<InkPoint> run;
                const auto end = [&] {
                    double length = 0.0;
                    for (size_t k = 1; k < run.size(); ++k)
                        length += double((run[k].p - run[k - 1].p).GetLength());
                    if (length > 1.4 * options.shortest * view.scale)
                    {
                        taper(&run, 70.0 * view.scale);
                        addStroke(run, style, int(m) * sides + i, false, strokes);
                        ++made;
                        const int r = int(std::lround(options.flow * view.scale));
                        for (const InkPoint& ink : run)
                            for (int v = -r; v <= r; ++v)
                                for (int u = -r; u <= r; ++u)
                                    if (const GfVec2f q = ink.p + GfVec2f(float(u), float(v)); u * u + v * v <= r * r && isIn(q))
                                        taken[index(q)] = 1;
                    }
                    run.clear();
                };
                for (int k = 2; k + 2 < kAlong; ++k)
                {
                    const GfVec3d a(tubes[m].points[size_t(k * sides + i)]), b(tubes[m].points[size_t((k + 1) * sides + i)]);
                    const GfVec3d tangent = (b - a).GetNormalized();
                    for (int part = 0; part < 6; ++part)
                    {
                        const GfVec3d world = a + (b - a) * (part / 6.0), toEye = (view.eye - world).GetNormalized();
                        const View::Seen seen = view.at(world);
                        bool isWanted = view.isIn(seen) && isIn(seen.p) && !taken[index(seen.p)];
                        if (isWanted)
                        {
                            const double along = GfDot(tangent, (view.light + toEye).GetNormalized());
                            const double shine = std::pow(std::max(0.0, 1.0 - along * along), 12.0);
                            isWanted = shine < 0.55 && scene.firstHit(view.eye, world - (world - view.eye) * 2e-3) >= 1.0;
                        }
                        if (isWanted)
                            run.push_back({seen.p, seen.depth, float(0.55 * options.pen * view.scale)});
                        else
                            end();
                    }
                }
                end();
            }
    return made;
}

// ---- Pictures ------------------------------------------------------------------------------------------------------

void addSurface(Scene* scene, const Surface3& surface, const char* style, int id)
{
    MeshInput input;
    input.points = surface.points;
    input.triangles = surface.triangles;
    for (size_t t = 0; t < surface.triangles.size(); ++t)
        input.triangleFaces.push_back(int(t));
    input.smooth = true;
    input.normals.assign(surface.points.size(), GfVec3f(0.0f));
    // Points that are at one place have one normal: an exporter splits them along seams.
    const std::vector<int> weld = weldPoints(surface.points.cdata(), surface.points.size());
    for (const GfVec3i& t : surface.triangles)
    {
        const GfVec3f facing = GfCross(surface.points[size_t(t[1])] - surface.points[size_t(t[0])], surface.points[size_t(t[2])] - surface.points[size_t(t[0])]);
        for (int c = 0; c < 3; ++c)
            input.normals[size_t(weld[size_t(t[c])])] += facing;
    }
    for (size_t i = 0; i < input.normals.size(); ++i)
        input.normals[i] = input.normals[size_t(weld[i])].GetNormalized();
    const auto mesh = std::make_shared<Mesh>();
    mesh->build(input);
    Placement placement;
    placement.instances = {GfMatrix4d(1.0)};
    placement.styles = {{}};
    placement.styles[0].all = SdfPath(style);
    placement.instanceStyles = {0};
    placement.primId = id;
    scene->setMesh(SdfPath("/" + surface.name), mesh, placement);
}

std::map<SdfPath, StyleEdits> looksOf(const Options& options)
{
    std::map<SdfPath, StyleEdits> looks;
    looks[SdfPath("/Body")].width = 1.6f;
    looks[SdfPath("/Hair")].width = float(options.pen * 0.85);
    return looks;
}

struct Picture
{
    Image image;
    size_t strokes = 0;
    double seconds = 0.0;
};

// The lines of the meshes, and then what `add` makes of the hair.
// `bare` is the first faces of a lock, near the scalp: all locks start there, and their outlines would be a knot.
constexpr int kLockId = 200;  // and up: the prims of locks
Picture draw(Scene& scene, const View& view, const std::map<SdfPath, StyleEdits>& looks, int bare, const std::function<void(int, Strokes*)>& add)
{
    const Frame& frame = view.frame;
    StyleTable styles(frame.settings.styles, [&](const SdfPath& path) {
        const auto found = looks.find(path);
        return found == looks.end() ? nullptr : &found->second;
    }, frame.fullHeight);
    scene.commit(frame, kGoOn);
    std::vector<int> bases;
    for (const Instance& instance : scene.instances())
        bases.push_back(styles.add(instance.mesh->placement.styles[size_t(instance.styles)]));
    scene.intersect(std::vector<char>(bases.size(), 0), kGoOn);
    std::vector<Segment> segments;
    findSegments(scene, frame, styles, bases, kGoOn, &segments);
    Strokes strokes;
    segments.erase(std::remove_if(segments.begin(), segments.end(), [&](const Segment& s) { return s.primId >= kLockId && s.elementId < bare; }), segments.end());
    joinSegments(segments, styles, &strokes, frame.settings.creaseAngle);
    // Where locks run through each other, bits of their outlines show.
    strokes.strokes.erase(std::remove_if(strokes.strokes.begin(), strokes.strokes.end(), [&](const Stroke& stroke) {
        return strokes.points[stroke.begin].primId >= kLockId && double(strokes.points[stroke.end - 1].distance) < 24.0 * view.scale;
    }), strokes.strokes.end());
    for (size_t i = 0; i < strokes.strokes.size(); ++i)
        strokes.strokes[i].line = i;
    StyleBinding hair;
    hair.all = SdfPath("/Hair");
    const int style = styles.add(hair) + StyleTable::index(kLineOutline, false);
    Picture picture;
    if (add)
        add(style, &strokes);
    picture.strokes = strokes.strokes.size();
    picture.image.reset(frame.width, frame.height);
    rasterize(strokes, styles, frame.window, &picture.image);
    return picture;
}

float fromLinear(float v) { return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f; }

bool writePicture(const std::string& path, const Image& image)
{
    std::vector<unsigned char> data(size_t(image.width) * size_t(image.height) * 3);
    for (int y = 0; y < image.height; ++y)
        for (int x = 0; x < image.width; ++x)
        {
            const float* in = &image.color[4 * (size_t(image.height - 1 - y) * size_t(image.width) + size_t(x))];
            for (int c = 0; c < 3; ++c)
                data[3 * (size_t(y) * size_t(image.width) + size_t(x)) + size_t(c)] =
                    (unsigned char)std::lround(255.0f * fromLinear(std::clamp(in[c] + (1.0f - in[3]) * kSheet[c], 0.0f, 1.0f)));
        }
    HioImage::StorageSpec storage;
    storage.width = image.width;
    storage.height = image.height;
    storage.format = HioFormatUNorm8Vec3srgb;
    storage.data = data.data();
    const HioImageSharedPtr file = HioImage::OpenForWriting(path);
    return file && file->Write(storage);
}

// ---- How steady it is ----------------------------------------------------------------------------------------------

// Whether there is ink within a few pixels of each pixel.
std::vector<char> inkOf(const Image& image, int radius, float darkest)
{
    const int w = image.width, h = image.height;
    std::vector<char> ink(size_t(w) * size_t(h), 0), wide(ink.size(), 0);
    for (size_t i = 0; i < ink.size(); ++i)
        ink[i] = image.color[4 * i] < darkest;
    if (radius == 0)
        return ink;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (ink[size_t(y) * size_t(w) + size_t(x)])
                for (int v = std::max(0, y - radius); v <= std::min(h - 1, y + radius); ++v)
                    for (int u = std::max(0, x - radius); u <= std::min(w - 1, x + radius); ++u)
                        if ((u - x) * (u - x) + (v - y) * (v - y) <= radius * radius)
                            wide[size_t(v) * size_t(w) + size_t(u)] = 1;
    return wide;
}

// What a frame leaves for the next one.
struct Before
{
    Coat coat;
    std::vector<Strand2> strands;
    std::map<std::string, Image> images;
};

// The part of the ink on the hair of one picture that is not there in the other, where the strand that it lies on has
// gone by then and is still seen.
double lostInk(const Image& from, const Coat& coatFrom, const Image& to, const Coat& coatTo, const std::vector<Strand2>& strandsTo,
               const View& view, double slack)
{
    const std::vector<char> ink = inkOf(from, 0, 0.45f), wide = inkOf(to, std::max(2, int(std::lround(3.0 * view.scale))), 0.75f);
    size_t all = 0, lost = 0;
    for (size_t i = 0; i < ink.size(); ++i)
    {
        if (!ink[i] || coatFrom.cover[i] != kHair)
            continue;
        const Strand2& strand = strandsTo[size_t(coatFrom.strand[i])];
        const double x = double(coatFrom.along[i]) * (kAlong - 1);
        const int k = std::min(int(x), kAlong - 2);
        const View::Seen &a = strand.seen[k], &b = strand.seen[k + 1];
        if (!view.isIn(a, 0.0) || !view.isIn(b, 0.0) || strand.isHidden[k] || strand.isHidden[k + 1])
            continue;
        const float t = float(x - k);
        const size_t at = coatTo.index(a.p + (b.p - a.p) * t);
        if (a.distance + (b.distance - a.distance) * double(t) > double(coatTo.distance[at]) + slack)
            continue;
        ++all;
        lost += !wide[at];
    }
    return all ? double(lost) / double(all) : 0.0;
}

}  // namespace

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::string file, out;
    int height = 1080, first = 0, last = -1, rest = -1;
    bool saves = true;
    Options options;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        const auto value = [&]() { return i + 1 < argc ? std::stod(argv[++i]) : 0.0; };
        if (arg == "--height") height = int(value());
        else if (arg == "--first") first = int(value());
        else if (arg == "--last") last = int(value());
        else if (arg == "--rest") rest = int(value());
        else if (arg == "--locks") options.locks = int(value());
        else if (arg == "--flow") options.flow = value();
        else if (arg == "--apart") options.apart = value();
        else if (arg == "--step") options.step = value();
        else if (arg == "--reach") options.reach = value();
        else if (arg == "--radius") options.radius = value();
        else if (arg == "--blur") options.blur = value();
        else if (arg == "--shortest") options.shortest = value();
        else if (arg == "--pen") options.pen = value();
        else if (arg == "--quiet") saves = false;
        else if (file.empty()) file = arg;
        else out = arg;
    }
    const UsdStageRefPtr stage = file.empty() || out.empty() ? nullptr : UsdStage::Open(file);
    if (!stage)
    {
        std::printf("usage: hair <stage.usd> <folder for the pictures> [--first f] [--last f] [--rest f] [--height 1080] [--quiet]\n");
        return 2;
    }
    if (last < first)
        last = first;
    double start = now();
    const Model atRest = readModel(stage, rest < 0 ? stage->GetStartTimeCode() : rest);
    const std::vector<int> lock = locksOf(atRest, options.locks);
    std::printf("%zu strands in %d locks in %.2f s\n", atRest.count(), options.locks, now() - start);

    const std::map<SdfPath, StyleEdits> looks = looksOf(options);
    Before before;
    Memory memory;
    std::map<std::string, std::vector<double>> lost, came;
    for (int frame = first; frame <= last; ++frame)
    {
        const Model model = readModel(stage, frame);
        const View view = viewOf(stage, frame, height);
        std::map<std::string, Image> images;
        const auto save = [&](const std::string& name, Picture&& picture) {
            char number[16];
            std::snprintf(number, sizeof number, ".%04d.png", frame);
            if (saves)
                writePicture(out + "/" + name + number, picture.image);
            if (frame == first)
                std::printf("%-8s %6zu strokes  %6.3f s\n", name.c_str(), picture.strokes, picture.seconds);
            images[name] = std::move(picture.image);
        };

        // The hair as meshes, to compare with.
        Scene body, meshes, locks;
        for (size_t i = 0; i < model.body.size(); ++i)
            for (Scene* scene : {&body, &meshes, &locks})
                addSurface(scene, model.body[i], "/Body", int(i));
        for (size_t i = 0; i < model.hairMeshes.size(); ++i)
            addSurface(&meshes, model.hairMeshes[i], "/Hair", 100 + int(i));
        for (Scene* scene : {&body, &meshes})
            scene->applyEdits();
        if (!model.hairMeshes.empty())
        {
            start = now();
            Picture picture = draw(meshes, view, looks, 0, {});
            picture.seconds = now() - start;
            save("mesh", std::move(picture));
        }

        body.commit(view.frame, kGoOn);
        start = now();
        const std::vector<Strand2> strands = project(model, view, body);
        Coat coat = coatOf(strands, view, options);
        const double coated = now() - start;
        for (const bool remembers : {false, true})
        {
            start = now();
            FlowCount flow;
            size_t borders = 0;
            Picture picture = draw(body, view, looks, 0, [&](int style, Strokes* strokes) {
                hideBehind(coat, view, 0.01 * model.length, strokes);
                borders = addBorder(coat, body, view, options, style, false, strokes);
                flow = addFlow(model, strands, coat, view, options, style, remembers ? &memory : nullptr, strokes);
            });
            picture.seconds = now() - start + coated;
            save(remembers ? "kept" : "strands", std::move(picture));
            if (frame == first)
                std::printf("         %zu borders, %zu edges of locks, %zu along the flow; the coat %.3f s\n", borders, flow.edges, flow.lines, coated);
        }
        {
            start = now();
            const std::vector<Surface3> tubes = tubesOf(model, lock, options);
            for (size_t i = 0; i < tubes.size(); ++i)
                addSurface(&locks, tubes[i], "/Hair", kLockId + int(i));
            locks.applyEdits();
            const double made = now() - start;
            for (const bool isBoth : {false, true})
            {
                start = now();
                size_t lines = 0, borders = 0;
                Picture picture = draw(locks, view, looks, 2 * options.sides * 3, [&](int style, Strokes* strokes) {
                    lines = addTubeFlow(tubes, locks, view, options, style, strokes);
                    if (isBoth)
                        borders = addBorder(coat, body, view, options, style, true, strokes);
                });
                picture.seconds = now() - start + made + (isBoth ? coated : 0.0);
                save(isBoth ? "both" : "locks", std::move(picture));
                if (frame == first)
                    std::printf("         %zu along the flow, %zu borders\n", lines, borders);
            }
        }
        if (frame > first)
            for (const char* const name : {"strands", "kept", "locks", "both"})
            {
                const double slack = 0.02 * model.length;
                lost[name].push_back(lostInk(before.images[name], before.coat, images[name], coat, strands, view, slack));
                came[name].push_back(lostInk(images[name], coat, before.images[name], before.coat, before.strands, view, slack));
            }
        before = {std::move(coat), strands, std::move(images)};
    }
    for (const auto& [name, parts] : lost)
    {
        const auto mean = [](const std::vector<double>& all) { return 100.0 * std::accumulate(all.begin(), all.end(), 0.0) / double(all.size()); };
        std::printf("%-8s from one frame to the next %.1f %% of the ink on the hair goes, at most %.1f %%, and %.1f %% is new\n", name.c_str(),
                    mean(parts), 100.0 * *std::max_element(parts.begin(), parts.end()), mean(came[name]));
    }
    return 0;
}
