#include "core/visibility.h"

#include "core/shadows.h"

#include <pxr/base/gf/math.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

using namespace pxr;

namespace ulr {

namespace {

// Pixels between two visibility tests along a line, and how often the place where it changes is
// then halved: to 1/16 of a pixel.
constexpr double kSampleSpacing = 3.0;
constexpr int kBisections = 6;
constexpr int kMaxSamples = 4096;
// Edges to one task, and tasks between two looks at `cancelled`.
constexpr size_t kEdgesPerTask = 1024;
constexpr size_t kTasksPerRound = 64;
// How far outside the window lines are followed, as a part of its size: what is cut off there must
// not show.
constexpr double kGuard = 1.1;
// Pixels below which a visible piece of a partly hidden line is dropped: its round ends would make
// a dot of it. Rounding leaves such pieces where a line ends at a face.
constexpr double kShortest = 1.0 / 16.0;
// The sine of the angle to a triangle below which it may count as seen edge-on.
constexpr double kNearlyEdgeOn = 0.01;

GfVec4d homogeneous(const GfVec3d& p) { return GfVec4d(p[0], p[1], p[2], 1.0); }

GfVec3d project(const GfVec4d& p) { return GfVec3d(p[0], p[1], p[2]) / p[3]; }

struct View
{
    GfMatrix4d worldToClip, clipToWorld;
    GfVec4d eye;  // a point, or for parallel rays the direction to the camera with w 0
    GfRect2i window;
    double cosCrease;

    explicit View(const Frame& frame)
        : worldToClip(frame.view * frame.projection), clipToWorld(worldToClip.GetInverse()), window(frame.window),
          cosCrease(std::cos(GfDegreesToRadians(double(frame.settings.creaseAngle))))
    {
        const GfMatrix4d viewToWorld = frame.view.GetInverse();
        const bool parallel = frame.projection[3][3] != 0.0;
        const GfVec4d row = viewToWorld.GetRow(parallel ? 2 : 3);
        eye = GfVec4d(row[0], row[1], row[2], parallel ? 0.0 : 1.0);
    }

    GfVec2d pixel(const GfVec3d& ndc) const
    {
        return GfVec2d(window.GetMinX() + (ndc[0] * 0.5 + 0.5) * window.GetWidth(),
                       window.GetMinY() + (ndc[1] * 0.5 + 0.5) * window.GetHeight());
    }
};

// Cuts a line to where the camera sees: from *t0 to *t1 of the way from `a` to `b`.
bool clip(const GfVec4d& a, const GfVec4d& b, double* t0, double* t1)
{
    const auto distances = [](const GfVec4d& p, double out[6]) {
        out[0] = p[3] + p[2];
        out[1] = p[3] - p[2];
        out[2] = kGuard * p[3] + p[0];
        out[3] = kGuard * p[3] - p[0];
        out[4] = kGuard * p[3] + p[1];
        out[5] = kGuard * p[3] - p[1];
    };
    double da[6], db[6];
    distances(a, da);
    distances(b, db);
    *t0 = 0.0;
    *t1 = 1.0;
    for (int i = 0; i < 6; ++i)
    {
        if (da[i] < 0.0 && db[i] < 0.0)
            return false;
        if (da[i] < 0.0)
            *t0 = std::max(*t0, da[i] / (da[i] - db[i]));
        else if (db[i] < 0.0)
            *t1 = std::min(*t1, da[i] / (da[i] - db[i]));
    }
    return *t0 < *t1;
}

// 1 when the camera is on the side of a triangle its normal points to, -1 on the other, and 0 when
// it sees the triangle edge-on, or so nearly that rounding would decide. `eye` is in the mesh's own
// space.
int facing(const Instance& instance, int triangle, const GfVec4d& eye, const View& view)
{
    const Mesh& mesh = *instance.mesh;
    const GfVec3i& v = mesh.triangles()[size_t(triangle)];
    const auto toward = [](const GfVec4d& to, const GfVec3d& p) {
        return GfVec3d(to[0] - to[3] * p[0], to[1] - to[3] * p[1], to[2] - to[3] * p[2]).GetNormalized();
    };
    const double sine =
        GfDot(mesh.triangleNormals()[size_t(triangle)], toward(eye, GfVec3d(mesh.points()[size_t(v[0])])));
    if (std::abs(sine) < kNearlyEdgeOn)
    {
        // How wide the triangle looks: its height, turned away.
        const auto point = [&](int i) { return instance.transform.Transform(GfVec3d(mesh.points()[size_t(v[i])])); };
        const GfVec3d a = point(0), b = point(1), c = point(2);
        const double longest = std::max({(b - a).GetLength(), (c - b).GetLength(), (a - c).GetLength()});
        const double width = std::abs(GfDot(GfCross(b - a, c - a), toward(view.eye, a))) / longest;
        if (width <= kRoundingSafety * instance.rounding)
            return 0;
    }
    return sine > 0.0 ? 1 : -1;
}

// Whether an edge is a line in this view. *front is the triangle it is named after.
bool isLine(const Instance& instance, const Edge& edge, const GfVec4d& eye, const View& view, int* front)
{
    if (edge.kinds & kEdgeSuppressed)
        return false;
    *front = edge.tri[0];
    bool contour = false;
    if (edge.tri[1] >= 0)
    {
        // One seen edge-on has a contour on both sides, one behind the other in the picture. Taking
        // only one means guessing which is in front, and the other one is hidden.
        const int first = facing(instance, edge.tri[0], eye, view);
        const int second = facing(instance, edge.tri[1], eye, view) * (edge.flipped ? -1 : 1);
        contour = first != second;
        if (first <= 0 && second >= 0)
            *front = edge.tri[1];
    }
    if (edge.kinds & kEdgeForced)
        return true;
    if (contour)
        return true;
    if (edge.kinds & (kEdgeConditional | kEdgeInterior))
        return false;
    if (edge.kinds & (kEdgeBorder | kEdgeNonManifold | kEdgePart | kEdgeSharp))
        return true;
    return (edge.kinds & kEdgeAngled) && edge.cosAngle < view.cosCrease;
}

// One edge of one instance, cut to the view.
struct Projected
{
    GfVec4d clipA, clipB;
    double wA, wB;

    // From a part of the way on screen to a part of the way in space.
    double toSpace(double s) const
    {
        const double a = s * wA, b = (1.0 - s) * wB;
        return a + b > 0.0 ? a / (a + b) : s;
    }
    // The other way.
    double toScreen(double t) const
    {
        const double a = t * wB, b = (1.0 - t) * wA;
        return a + b > 0.0 ? a / (a + b) : t;
    }
    GfVec3d ndc(double s) const
    {
        const double t = toSpace(s);
        return project(clipA * (1.0 - t) + clipB * t);
    }
};

void addEdge(const Scene& scene, const View& view, const Settings& settings, const Shadows* shadows,
             int instanceIndex, const GfVec4d& eye, const Edge& edge, std::vector<Segment>* out)
{
    const Instance& instance = scene.instances()[size_t(instanceIndex)];
    const Mesh& mesh = *instance.mesh;
    int front = -1;
    if (!isLine(instance, edge, eye, view, &front))
        return;

    const GfVec3d worldA = instance.transform.Transform(GfVec3d(mesh.points()[size_t(edge.a)]));
    const GfVec3d worldB = instance.transform.Transform(GfVec3d(mesh.points()[size_t(edge.b)]));
    const GfVec4d fullA = homogeneous(worldA) * view.worldToClip;
    const GfVec4d fullB = homogeneous(worldB) * view.worldToClip;
    double t0, t1;
    if (!clip(fullA, fullB, &t0, &t1))
        return;
    Projected line;
    line.clipA = fullA * (1.0 - t0) + fullB * t0;
    line.clipB = fullA * (1.0 - t1) + fullB * t1;
    line.wA = line.clipA[3];
    line.wB = line.clipB[3];
    if (line.wA <= 0.0 || line.wB <= 0.0)
        return;

    const auto visible = [&](double s) {
        const double t = t0 + (t1 - t0) * line.toSpace(s);
        const GfVec3d point = worldA * (1.0 - t) + worldB * t;
        // Towards the camera, and no further than the near plane.
        const GfVec3d ndc = line.ndc(s);
        const GfVec3d end = project(GfVec4d(ndc[0], ndc[1], -1.0, 1.0) * view.clipToWorld);
        return !scene.occluded(point, end, instanceIndex, edge.tri);
    };
    const auto emit = [&](double from, double to) {
        const GfVec3d a = line.ndc(from), b = line.ndc(to);
        Segment segment;
        segment.p[0] = GfVec2f(view.pixel(a));
        segment.p[1] = GfVec2f(view.pixel(b));
        segment.depth[0] = float(a[2] * 0.5 + 0.5);
        segment.depth[1] = float(b[2] * 0.5 + 0.5);
        segment.primId = mesh.primId;
        segment.instanceId = instance.index;
        segment.elementId = front >= 0 ? mesh.triangleFaces()[size_t(front)] : -1;
        out->push_back(segment);
    };
    if (!settings.hideOccluded)
    {
        emit(0.0, 1.0);
        return;
    }

    if (shadows)
    {
        thread_local std::vector<std::pair<double, double>> parts;
        shadows->visible(worldA * (1.0 - t0) + worldB * t0, worldA * (1.0 - t1) + worldB * t1, instanceIndex, edge.tri,
                         &parts);
        for (const auto& [from, to] : parts)
        {
            const double s0 = line.toScreen(from), s1 = line.toScreen(to);
            if ((from == 0.0 && to == 1.0) ||
                (view.pixel(line.ndc(s1)) - view.pixel(line.ndc(s0))).GetLength() >= kShortest)
                emit(s0, s1);
        }
        return;
    }

    // In the middle of equal pieces, never at an end: the faces around a corner meet there, and
    // rounding decides which of them a ray hits.
    const double length = (view.pixel(line.ndc(1.0)) - view.pixel(line.ndc(0.0))).GetLength();
    const int samples = std::clamp(int(std::ceil(length / kSampleSpacing)), 1, kMaxSamples);
    const auto at = [&](int i) { return (i + 0.5) / samples; };
    bool wasVisible = visible(at(0));
    double start = 0.0;
    for (int i = 1; i < samples; ++i)
    {
        const bool isVisible = visible(at(i));
        if (isVisible == wasVisible)
            continue;
        double low = at(i - 1), high = at(i);
        for (int k = 0; k < kBisections; ++k)
        {
            const double middle = 0.5 * (low + high);
            (visible(middle) == wasVisible ? low : high) = middle;
        }
        const double change = 0.5 * (low + high);
        if (wasVisible)
            emit(start, change);
        start = change;
        wasVisible = isVisible;
    }
    if (wasVisible)
        emit(start, 1.0);
}

}  // namespace

bool findSegments(const Scene& scene, const Frame& frame, const std::function<bool()>& cancelled,
                  std::vector<Segment>* segments)
{
    segments->clear();
    const View view(frame);
    std::unique_ptr<Shadows> shadows;
    if (frame.settings.hideOccluded && frame.settings.visibility == Visibility::kClip)
        shadows = std::make_unique<Shadows>(scene, frame, kGuard);

    struct Task
    {
        int instance;
        size_t begin, end;
    };
    std::vector<Task> tasks;
    const std::vector<Instance>& instances = scene.instances();
    std::vector<GfVec4d> eyes(instances.size());  // in each instance's own space
    for (size_t i = 0; i < instances.size(); ++i)
    {
        eyes[i] = view.eye * instances[i].transform.GetInverse();
        const size_t count = instances[i].mesh->edges().size();
        for (size_t begin = 0; begin < count; begin += kEdgesPerTask)
            tasks.push_back({int(i), begin, std::min(begin + kEdgesPerTask, count)});
    }

    std::vector<std::vector<Segment>> found(kTasksPerRound);
    for (size_t round = 0; round < tasks.size(); round += kTasksPerRound)
    {
        if (cancelled())
            return false;
        const size_t count = std::min(kTasksPerRound, tasks.size() - round);
        WorkParallelForN(
            count,
            [&](size_t begin, size_t end) {
                for (size_t i = begin; i < end; ++i)
                {
                    const Task& task = tasks[round + i];
                    const std::vector<Edge>& edges = instances[size_t(task.instance)].mesh->edges();
                    found[i].clear();
                    for (size_t e = task.begin; e < task.end; ++e)
                        addEdge(scene, view, frame.settings, shadows.get(), task.instance, eyes[size_t(task.instance)], edges[e],
                                &found[i]);
                }
            },
            1);
        // In the tasks' order, whichever finished first.
        for (size_t i = 0; i < count; ++i)
            segments->insert(segments->end(), found[i].begin(), found[i].end());
    }
    return !cancelled();
}

}  // namespace ulr
