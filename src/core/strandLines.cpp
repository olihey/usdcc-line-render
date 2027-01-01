#include "core/strandLines.h"

#include "core/hair.h"
#include "core/noise.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Strands that one thread puts into the coat at a time.
constexpr size_t kBlock = 256;
// Pixels, as lengths of a style are. Around each strand this much counts as coat.
constexpr double kCoatRadius = 1.0;

// How far away the nearest strand is at each pixel. Threads may add to it at once: the nearest is the same in any order.
struct Coat
{
    GfRect2i window;
    std::vector<std::atomic<float>> nearest;

    bool isThere() const { return !nearest.empty(); }
    void reset(const GfRect2i& size)
    {
        window = size;
        nearest = std::vector<std::atomic<float>>(size_t(size.GetWidth()) * size_t(size.GetHeight()));
        for (std::atomic<float>& there : nearest)
            there.store(std::numeric_limits<float>::infinity(), std::memory_order_relaxed);
    }
    float at(const GfVec2f& p) const
    {
        const int x = int(std::floor(p[0])) - window.GetMinX(), y = int(std::floor(p[1])) - window.GetMinY();
        if (x < 0 || y < 0 || x >= window.GetWidth() || y >= window.GetHeight())
            return std::numeric_limits<float>::infinity();
        return nearest[size_t(y) * size_t(window.GetWidth()) + size_t(x)].load(std::memory_order_relaxed);
    }
    // A piece of a strand, `radius` pixels wide to each side.
    void add(const HairCamera::Seen& a, const HairCamera::Seen& b, int radius)
    {
        const int width = window.GetWidth(), height = window.GetHeight();
        const int steps = std::max(1, int(std::ceil((b.p - a.p).GetLength())));
        for (int s = 0; s <= steps; ++s)
        {
            const float t = float(s) / float(steps), distance = float(a.distance + (b.distance - a.distance) * t);
            const GfVec2f p = a.p + (b.p - a.p) * t;
            const int x = int(std::floor(p[0])) - window.GetMinX(), y = int(std::floor(p[1])) - window.GetMinY();
            for (int v = std::max(0, y - radius); v <= std::min(height - 1, y + radius); ++v)
                for (int u = std::max(0, x - radius); u <= std::min(width - 1, x + radius); ++u)
                    if ((u - x) * (u - x) + (v - y) * (v - y) <= radius * radius)
                    {
                        std::atomic<float>& there = nearest[size_t(v) * size_t(width) + size_t(u)];
                        float before = there.load(std::memory_order_relaxed);
                        while (distance < before &&
                               !there.compare_exchange_weak(before, distance, std::memory_order_relaxed))
                        {
                        }
                    }
        }
    }
};

// The curves of one instance, and how they are drawn in this picture.
struct Job
{
    const StrandsInstance* instance = nullptr;
    const Strands* strands = nullptr;
    const StrandLook* look = nullptr;
    GfMatrix4d toWorld{1.0};
    double scale = 1.0;  // of lengths in the world against those of the curves
    int style = 0;
    double pen = 0.0;  // pixels: the width of the style
    bool isChosen = false, hasCoat = false;
    int primId = -1, instanceId = 0;
    uint32_t key = 0;
    std::vector<uint32_t> drawn;  // the strands that are looked at, in their order
    std::vector<char> isBehind;   // for each of those, whether it starts where the surface faces away from the camera

    GfVec3d point(size_t i) const { return toWorld.Transform(GfVec3d(strands->points()[i])); }
};

class Drawer
{
public:
    Drawer(const Scene& scene, const Frame& frame, double scale) : _scene(scene), _hairs(scene, frame, scale) {}

    Coat& coat() { return _coat; }

    // Whether a strand is drawn: if its `number`, from 0 to 1, is below the part of the strands like it that are
    // wanted where it starts. `isBehind` is whether the surface faces away from the camera there.
    bool isWanted(const Job& job, size_t strand, double number, bool* isBehind) const
    {
        *isBehind = false;
        const size_t first = job.strands->firsts()[strand], end = job.strands->firsts()[strand + 1];
        const GfVec3d root = job.point(first);
        // A strand may come into the picture from a root beside it: then it is as far away as where it does.
        HairCamera::Seen seen = _hairs.camera().at(root);
        for (size_t i = first + 1; i < end && !seen.isInside; ++i)
            seen = _hairs.camera().at(job.point(i));
        if (!seen.isInside)
            return false;
        // As many as there would be if all were wanted, which is few of a dense groom: the others need no rays.
        const double area = double((*job.strands->areas())[strand]) * job.scale * job.scale;
        const double most = _hairs.most(area, seen.distance, job.look->spacing);
        if (number >= most * HairDrawer::mostPart(job.look->shadow))
            return false;
        // Which way the surface faces there: a ray back along the start of the strand meets it. Nothing else says
        // what a strand grows on.
        GfVec3d way(0.0);
        for (size_t i = first + 1; i < end && way.GetLengthSq() <= 0.0; ++i)
            way = job.point(i) - root;
        GfVec3d normal = way.GetLengthSq() > 0.0 ? way.GetNormalized() : _hairs.camera().toEye(root);
        Faces faces{{-1, -1}, {-1, -1}};
        if (way.GetLengthSq() > 0.0)
        {
            const Seen skin = _scene.firstSeen(root + way * 0.5, root - way * 0.5);
            if (skin.instance >= 0)
            {
                const Instance& instance = _scene.instances()[size_t(skin.instance)];
                normal = instance.transform.GetInverse().GetTranspose()
                             .TransformDir(instance.mesh->triangleNormals()[size_t(skin.triangle)]).GetNormalized();
                if (GfDot(normal, way) < 0.0)
                    normal = -normal;
                faces = {{skin.instance, skin.instance}, {skin.triangle, -1}};
            }
        }
        double facing = 0.0;
        const double part = _hairs.part(root, normal, faces, job.look->shadow, HairDrawer::kRest, &facing);
        *isBehind = facing < 0.0;
        return number < part * most;
    }

    // Puts all strands of a job into the coat. False when `cancelled` stopped it.
    bool cover(const Job& job, const std::function<bool()>& cancelled)
    {
        const int radius = std::max(1, int(std::lround(kCoatRadius * _hairs.scale())));
        const std::vector<size_t>& firsts = job.strands->firsts();
        std::atomic<bool> stopped{false};
        WorkParallelForN(
            firsts.size() - 1,
            [&](size_t begin, size_t end) {
                if (stopped || cancelled())
                {
                    stopped = true;
                    return;
                }
                for (size_t s = begin; s < end; ++s)
                {
                    HairCamera::Seen before = _hairs.camera().at(job.point(firsts[s]));
                    for (size_t i = firsts[s] + 1; i < firsts[s + 1]; ++i)
                    {
                        const HairCamera::Seen here = _hairs.camera().at(job.point(i));
                        if (before.isInside && here.isInside)
                            _coat.add(before, here, radius);
                        before = here;
                    }
                }
            },
            kBlock);
        return !stopped;
    }

    // What is seen of one strand, each run a stroke.
    void draw(const Job& job, size_t strand, bool isBehind, HairStrokes* found) const
    {
        const Strands& strands = *job.strands;
        thread_local Hair hair;
        hair.points.clear();
        hair.hasWidths = !strands.widths().empty();
        double length = 0.0;
        for (size_t i = strands.firsts()[strand]; i < strands.firsts()[strand + 1]; ++i)
        {
            const GfVec3d own(strands.points()[i]);
            HairPoint point{job.toWorld.Transform(own), own * job.scale, 0.0};
            if (hair.hasWidths)
                point.width = double(strands.widths()[i]) * job.scale;
            if (!hair.points.empty())
                length += (point.world - hair.points.back().world).GetLength();
            hair.points.push_back(point);
        }
        hair.isClosed = strands.isClosed();
        hair.pen = job.pen;
        hair.style = job.style;
        hair.primId = job.primId;
        hair.instanceId = job.instanceId;
        hair.elementId = strands.curveOf(strand);
        hair.color = job.instance->lineColorAt(strand, 0.5);
        hair.key = uint32_t(strand) ^ job.key;
        // The coat hides the far end of a strand that starts on the far side. Under the tips of the others it goes on
        // to where it starts, and a strand of the near side is not asked at all: fur that stands up is many strands
        // deep at its rim, and the coat would leave the ends of them only.
        hair.reaches = nullptr;
        if (isBehind && job.hasCoat && _coat.isThere())
            hair.reaches = [this, deep = double(job.look->coat) * length](const GfVec3d& world) {
                return _isInCoat(world, deep);
            };
        _hairs.draw(hair, found);
    }

private:
    // Whether a place is less than `deep` behind the nearest strand there. Beside the picture nothing is.
    bool _isInCoat(const GfVec3d& world, double deep) const
    {
        const HairCamera::Seen seen = _hairs.camera().at(world);
        return !seen.isInside || seen.distance <= double(_coat.at(seen.p)) + deep;
    }

    const Scene& _scene;
    HairDrawer _hairs;
    Coat _coat;
};

}  // namespace

bool addStrands(const Scene& scene, const Frame& frame, const std::function<bool()>& cancelled, StyleTable* styles,
                Strokes* strokes, StrandStats* stats)
{
    *stats = {};
    if (scene.strands().empty())
        return true;
    std::vector<Job> jobs;
    for (const StrandsInstance& instance : scene.strands())
    {
        const StrandPlacement& placement = *instance.placement;
        const StrandLook& look = placement.look;
        // Long hair is found in another way: see hairFlow.h.
        if (look.draw == StrandLook::Draw::kNone || look.draw == StrandLook::Draw::kFlow)
            continue;
        const size_t count = instance.strands->count();
        const size_t binding = size_t(placement.instanceStyles[size_t(instance.index)]);
        const int style = styles->add(placement.styles[binding]) + StyleTable::index(kLineAuthored, false);
        if (!styles->draws(style))
            continue;
        Job job;
        job.instance = &instance;
        job.strands = instance.strands;
        job.look = &look;
        job.toWorld = placement.instances[size_t(instance.index)];
        job.scale = std::cbrt(std::abs(job.toWorld.GetDeterminant3()));
        job.style = style;
        job.pen = double(styles->styles()[size_t(style)].width);
        job.isChosen = look.draw == StrandLook::Draw::kChosen || (look.draw == StrandLook::Draw::kAuto && count > kMostWires);
        job.hasCoat = job.isChosen && look.coat > 0.0f && frame.settings.hideOccluded;
        job.primId = placement.primId;
        job.instanceId = instance.index;
        job.key = scramble(hairKeyOf(*instance.id) + uint32_t(instance.index));
        jobs.push_back(std::move(job));
        ++stats->prims;
        stats->strands += count;
    }
    if (jobs.empty())
        return true;

    Drawer drawer(scene, frame, styles->scale());
    std::atomic<bool> stopped{false};
    for (Job& job : jobs)
    {
        const size_t count = job.strands->count();
        std::vector<char> isDrawn(count, 1);
        if (job.isChosen)
            WorkParallelForN(count, [&](size_t begin, size_t end) {
                if (stopped || cancelled())
                {
                    stopped = true;
                    return;
                }
                for (size_t s = begin; s < end; ++s)
                {
                    bool isBehind = false;
                    if (drawer.isWanted(job, s, unitOf(uint32_t(s), job.key, 77u), &isBehind))
                        isDrawn[s] = isBehind ? 2 : 1;
                    else
                        isDrawn[s] = 0;
                }
            });
        if (stopped)
            return false;
        for (size_t s = 0; s < count; ++s)
            if (isDrawn[s])
            {
                job.drawn.push_back(uint32_t(s));
                job.isBehind.push_back(isDrawn[s] == 2);
            }
        stats->drawn += job.drawn.size();
        if (job.hasCoat)
        {
            if (!drawer.coat().isThere())
                drawer.coat().reset(frame.window);
            if (!drawer.cover(job, cancelled))
                return false;
        }
    }

    for (const Job& job : jobs)
        if (!drawHairs(job.drawn.size(),
                       [&](size_t i, HairStrokes* found) { drawer.draw(job, job.drawn[i], job.isBehind[i] != 0, found); },
                       cancelled, strokes, &stats->strokes))
            return false;
    return !cancelled();
}

}  // namespace usdcc_npr
