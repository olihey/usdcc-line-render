#include "core/visibility.h"

#include "core/outline.h"
#include "core/shadows.h"

#include <pxr/base/gf/math.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <array>
#include <chrono>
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
// Edges or crossings to one task.
constexpr size_t kEdgesPerTask = 1024;
// Tasks between two looks at `cancelled`: as many as take about this long, since every round waits for its
// threads to start and for its last task to end. Never fewer than the first round has, nor more than four
// times the round before or the most.
constexpr double kRoundSeconds = 0.004;
constexpr size_t kFirstRound = 64;
constexpr size_t kMostTasksPerRound = 8192;
// How far outside the window lines are followed, as a part of its size: what is cut off there must
// not show.
constexpr double kGuard = 1.1;
// Pixels below which a visible piece of a partly hidden line is dropped: its round ends would make
// a dot of it. Rounding leaves such pieces where a line ends at a face.
constexpr double kShortest = 1.0 / 16.0;
// The sine of the angle to a triangle below which it may count as seen edge-on.
constexpr double kNearlyEdgeOn = 0.01;
// The most triangles of a curved surface that may face the wrong way together.
constexpr size_t kMostTilted = 64;
// The most triangles around a point where that is looked at.
constexpr size_t kMostAround = 64;
// The most triangles between where two surfaces meet and an outline next to it.
constexpr int kMostBetween = 4;
// How many times the curve tolerance the triangles of a curved surface may reach over its outline.
constexpr double kFold = 4.0;

GfVec4d homogeneous(const GfVec3d& p) { return GfVec4d(p[0], p[1], p[2], 1.0); }

GfVec3d project(const GfVec4d& p) { return GfVec3d(p[0], p[1], p[2]) / p[3]; }

struct View
{
    GfMatrix4d worldToClip, clipToWorld;
    GfVec4d eye;  // a point, or for parallel rays the direction to the camera with w 0
    GfRect2i window;
    double creaseAngle, cosCrease;
    double pixel1;  // the size of a pixel at a distance of 1

    explicit View(const Frame& frame)
        : worldToClip(frame.view * frame.projection), clipToWorld(worldToClip.GetInverse()), window(frame.window),
          creaseAngle(GfDegreesToRadians(double(frame.settings.creaseAngle))), cosCrease(std::cos(creaseAngle)),
          pixel1(pixelSize(frame))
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
    GfVec2d toNdc(const GfVec2d& pixels) const
    {
        return GfVec2d(2.0 * pixels[0] / window.GetWidth(), 2.0 * pixels[1] / window.GetHeight());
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

// Whether a triangle of a curved surface, seen from `side` as facing() has it, faces the other way than
// the surface does at all its corners.
bool isTilted(const Instance& instance, int triangle, int side, const GfVec4d& eye)
{
    const Mesh& mesh = *instance.mesh;
    const GfVec3i& v = mesh.triangles()[size_t(triangle)];
    for (int i = 0; i < 3; ++i)
    {
        const GfVec3d p(mesh.points()[size_t(v[i])]), normal(mesh.normals()[size_t(v[i])]);
        const GfVec3d toward(eye[0] - eye[3] * p[0], eye[1] - eye[3] * p[1], eye[2] - eye[3] * p[2]);
        if (GfDot(normal, toward) * side >= 0.0)
            return false;
    }
    return true;
}

// Whether a triangle is one of a few that face the other way than all around them, and than the surface
// they stand for. Triangles of a surface seen nearly edge-on do that where large ones meet small ones.
// Those with a corner at any other outline stay: they may be the very rim of the surface.
bool isFalseIsland(const Instance& instance, int triangle, const GfVec4d& eye, const View& view)
{
    const Mesh& mesh = *instance.mesh;
    const int side = facing(instance, triangle, eye, view);
    if (side == 0 || !isTilted(instance, triangle, side, eye))
        return false;
    std::array<int, kMostTilted> island;
    size_t count = 0;
    island[count++] = triangle;
    for (size_t i = 0; i < count; ++i)
        for (int k = 0; k < 3; ++k)
        {
            // Around each corner, from edge to edge.
            const int corner = mesh.triangles()[size_t(island[i])][k];
            int at = island[i], from = -1;
            for (size_t step = 0; at != island[i] || from < 0; ++step)
            {
                int across = -1;
                for (int j = 0; j < 3; ++j)
                {
                    const int index = mesh.edgesOf(at)[j];
                    if (index < 0)
                        return false;
                    const Edge& edge = mesh.edges()[size_t(index)];
                    if (index != from && (edge.a == corner || edge.b == corner))
                        across = index;
                }
                const Edge& edge = mesh.edges()[size_t(across)];
                if (step == kMostAround || edge.tri[1] < 0 || edge.flipped)
                    return false;
                at = edge.tri[edge.tri[0] == at ? 1 : 0];
                from = across;
                const int other = facing(instance, at, eye, view);
                if (other == -side || std::find(island.begin(), island.begin() + count, at) != island.begin() + count)
                    continue;
                if (other == 0 || count == island.size() || !isTilted(instance, at, side, eye))
                    return false;
                island[count++] = at;
            }
        }
    return true;
}

// Whether the corners of a triangle say how the curved surface it stands for goes on between them.
bool isCurved(const Mesh& mesh, int triangle)
{
    if (mesh.normals().empty())
        return false;
    const GfVec3i& v = mesh.triangles()[size_t(triangle)];
    return std::none_of(v.data(), v.data() + 3, [&](int i) { return mesh.normals()[size_t(i)] == GfVec3f(0.0f); });
}

// Whether a curved surface faces the other way at a point than the triangle there. Then its outline and that
// of the triangles are on different sides of the point.
bool isOtherSide(const Instance& instance, int triangle, const GfVec3d& point, const GfVec4d& eye, const View& view)
{
    const Mesh& mesh = *instance.mesh;
    const GfVec3i& v = mesh.triangles()[size_t(triangle)];
    const GfVec3d p = instance.transform.GetInverse().Transform(point);
    const GfVec3d& across = mesh.triangleNormals()[size_t(triangle)];
    GfVec3d normal(0.0);
    for (int i = 0; i < 3; ++i)
    {
        const GfVec3d a(mesh.points()[size_t(v[(i + 1) % 3])]), b(mesh.points()[size_t(v[(i + 2) % 3])]);
        normal += GfVec3d(mesh.normals()[size_t(v[i])]) * std::max(GfDot(GfCross(a - p, b - p), across), 0.0);
    }
    const GfVec3d toward(eye[0] - eye[3] * p[0], eye[1] - eye[3] * p[1], eye[2] - eye[3] * p[2]);
    return GfDot(normal, toward) * facing(instance, triangle, eye, view) < 0.0;
}

// Whether an edge is only there because a curved surface is made of triangles.
bool isSmooth(const Mesh& mesh, const Edge& edge)
{
    return mesh.surface() && edge.tri[1] >= 0 &&
           !(edge.kinds & (kEdgeBorder | kEdgeNonManifold | kEdgeSharp | kEdgeAngled));
}

// Where a curved surface ends on screen within a few triangles from one of them, on the way to the camera
// or, if not `inFront`, away from it: adds those edges to *found.
void findOutline(const Instance& instance, int triangle, bool inFront, const GfVec4d& eye, const View& view,
                 std::vector<int>* found)
{
    const Mesh& mesh = *instance.mesh;
    const auto middleOf = [&](int t) {
        const GfVec3i& v = mesh.triangles()[size_t(t)];
        return GfVec3d(mesh.points()[size_t(v[0])] + mesh.points()[size_t(v[1])] + mesh.points()[size_t(v[2])]) / 3.0;
    };
    const int side = facing(instance, triangle, eye, view);
    for (int step = 0, next = triangle; step < kMostBetween && next >= 0 && found->empty(); ++step)
    {
        const int at = next;
        const GfVec3d middle = middleOf(at);
        const GfVec3d toward(eye[0] - eye[3] * middle[0], eye[1] - eye[3] * middle[1], eye[2] - eye[3] * middle[2]);
        double most = 0.0;
        next = -1;
        for (int i = 0; i < 3; ++i)
        {
            const int index = mesh.edgesOf(at)[i];
            if (index < 0 || !isSmooth(mesh, mesh.edges()[size_t(index)]))
                continue;
            const Edge& edge = mesh.edges()[size_t(index)];
            const int other = edge.tri[edge.tri[0] == at ? 1 : 0];
            // Across the edge, as the other triangle folds back at an outline.
            const GfVec3d a(mesh.points()[size_t(edge.a)]);
            const GfVec3d along = GfVec3d(mesh.points()[size_t(edge.b)]) - a;
            const GfVec3d across = a - middle - along * (GfDot(a - middle, along) / GfDot(along, along));
            const double closer = GfDot(across.GetNormalized(), toward) * (inFront ? 1.0 : -1.0);
            if (closer <= 0.0)
                continue;
            if (facing(instance, other, eye, view) * (edge.flipped ? -1 : 1) != side)
                found->push_back(index);
            else if (closer > most)
            {
                most = closer;
                next = other;
            }
        }
    }
}

// Whether an edge is a line in this view, and of which type. *front is the triangle it is named
// after.
bool isLine(const Instance& instance, const Edge& edge, const GfVec4d& eye, const View& view, int* front,
            LineType* type)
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
        if (contour && !instance.mesh->normals().empty() && !edge.flipped)
            contour = !isFalseIsland(instance, edge.tri[0], eye, view) &&
                      !isFalseIsland(instance, edge.tri[1], eye, view);
    }
    *type = kLineOutline;
    if (contour)
        return true;
    *type = kLineAuthored;
    if (edge.kinds & kEdgeForced)
        return true;
    if (edge.kinds & (kEdgeConditional | kEdgeInterior))
        return false;
    *type = kLineBorder;
    if (edge.kinds & kEdgeBorder)
        return true;
    *type = kLineCrease;
    if (edge.kinds & (kEdgeNonManifold | kEdgePart | kEdgeSharp))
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

// Which way on screen a curved surface ends at an outline or, just as well, the opposite one: the
// direction of its normal, a pixel long. `ndc` is a point of the edge.
GfVec2d acrossOutline(const Instance& instance, const Edge& edge, const View& view, const GfVec3d& ndc)
{
    const std::vector<GfVec3d>& normals = instance.mesh->triangleNormals();
    const GfVec3d normal = normals[size_t(edge.tri[0])] + normals[size_t(edge.tri[1])] * (edge.flipped ? -1.0 : 1.0);
    // As the plane through the edge, whose trace on screen it is.
    const GfVec3d point = instance.transform.GetInverse().Transform(project(homogeneous(ndc) * view.clipToWorld));
    const GfVec4d plane(normal[0], normal[1], normal[2], -GfDot(normal, point));
    const GfVec4d onScreen = (view.clipToWorld * instance.transform.GetInverse()) * plane;
    const GfVec2d pixels(onScreen[0] / view.window.GetWidth(), onScreen[1] / view.window.GetHeight());
    return pixels.GetNormalized();
}

// What one task finds.
struct Found
{
    std::vector<Segment> segments;
    std::vector<OutlinePiece> outlines;  // some of the segments
    std::vector<Cover> covers;           // of any outlines
};

// Whether two triangles meet at an edge as parts of one curved surface, or of a flat one.
bool isWithinSurface(const Edge& edge, const View& view)
{
    return edge.tri[1] >= 0 && !(edge.kinds & (kEdgeBorder | kEdgeNonManifold | kEdgeSharp)) &&
           !((edge.kinds & kEdgeAngled) && edge.cosAngle < view.cosCrease);
}

// How much a triangle turns away from the camera, as 1 over the radius: the curvature of its surface along
// `toward`, positive where that bulges. Every edge that a triangle shares with a neighbour bends the surface
// across the edge, by the angle between the two, and the triangle has half of each bend.
double curvatureOf(const Instance& instance, int triangle, const GfVec3d& toward, const View& view)
{
    const Mesh& mesh = *instance.mesh;
    const auto cornersOf = [&](int t, GfVec3d p[3]) {
        const GfVec3i& v = mesh.triangles()[size_t(t)];
        for (int i = 0; i < 3; ++i)
            p[i] = instance.transform.Transform(GfVec3d(mesh.points()[size_t(v[i])]));
        return GfCross(p[1] - p[0], p[2] - p[0]);
    };
    GfVec3d p[3], other[3];
    GfVec3d normal = cornersOf(triangle, p);
    const double area = normal.Normalize();
    const GfVec3d along = (toward - normal * GfDot(normal, toward)).GetNormalized();
    const GfVec3i& v = mesh.triangles()[size_t(triangle)];
    double sum = 0.0;
    for (int side = 0; side < 3; ++side)
    {
        const int found = mesh.findEdge(v[side], v[(side + 1) % 3]);
        if (found < 0)
            continue;
        const Edge& edge = mesh.edges()[size_t(found)];
        if (!isWithinSurface(edge, view))
            continue;
        const int neighbour = edge.tri[edge.tri[0] == triangle ? 1 : 0];
        const GfVec3d next = cornersOf(neighbour, other).GetNormalized() * (edge.flipped ? -1.0 : 1.0);
        GfVec3d outwards = GfCross(p[(side + 1) % 3] - p[side], normal);
        const double length = outwards.Normalize();
        const double part = GfDot(outwards, along);
        sum += std::atan2(GfDot(next, outwards), GfDot(next, normal)) * length * part * part;
    }
    return area > 0.0 ? sum / area : 0.0;
}

// The edge of a triangle of a mesh with normals that goes most in a direction.
const Edge* edgeAlong(const Instance& instance, int triangle, const GfVec3d& direction)
{
    const Mesh& mesh = *instance.mesh;
    const Edge* result = nullptr;
    double most = -1.0;
    for (int i = 0; i < 3; ++i)
    {
        const int found = mesh.edgesOf(triangle)[i];
        if (found < 0)
            continue;
        const Edge& edge = mesh.edges()[size_t(found)];
        const GfVec3d along(mesh.points()[size_t(edge.b)] - mesh.points()[size_t(edge.a)]);
        const double cosine = std::abs(GfDot(instance.transform.TransformDir(along).GetNormalized(), direction));
        if (cosine > most)
        {
            most = cosine;
            result = &edge;
        }
    }
    return result;
}

// See Turn. The edge is a line of this type.
Turn turnAt(const Instance& instance, const Edge& edge, LineType type, const View& view)
{
    Turn turn;
    if (type == kLineCrease && !(edge.kinds & kEdgeNonManifold))
    {
        const double angle = std::acos(std::clamp(double(edge.cosAngle), -1.0, 1.0));
        const double range = 0.5 * M_PI - view.creaseAngle;
        turn.sharpness = range > 0.0 ? float(std::clamp((angle - view.creaseAngle) / range, 0.0, 1.0)) : 1.0f;
    }
    if (type != kLineOutline || !isWithinSurface(edge, view))
        return turn;
    const Mesh& mesh = *instance.mesh;
    const GfVec3d middle = instance.transform.Transform(
        GfVec3d(mesh.points()[size_t(edge.a)] + mesh.points()[size_t(edge.b)]) * 0.5);
    const GfVec3d toward(view.eye[0] - view.eye[3] * middle[0], view.eye[1] - view.eye[3] * middle[1],
                         view.eye[2] - view.eye[3] * middle[2]);
    // The one side bulges where the other one is hollow, and only the bulging one has an outline to see.
    const double curvature = 0.5 * std::abs(curvatureOf(instance, edge.tri[0], toward, view) +
                                            curvatureOf(instance, edge.tri[1], toward, view) * (edge.flipped ? -1 : 1));
    const double distance = (homogeneous(middle) * view.worldToClip)[3];
    const double least = curvature * view.pixel1 * std::max(distance, 0.0);
    turn.radius = float(std::clamp(1.0 / std::max(least, 1e-9), 1e-3, 1e9));
    return turn;
}

// What all lines of a frame have in common.
struct Context
{
    const Scene& scene;
    const View& view;
    const Settings& settings;
    const StyleTable& styles;
    const std::vector<int>& styleBases;
    const Shadows* shadows;
    const std::vector<GfVec4d>& eyes;  // in each instance's own space
    const std::vector<GfMatrix4d>& toPlace;  // from the world to a StrokePoint's place, for each instance
};

// A straight line, before anything hides it.
struct Line
{
    GfVec3d a, b;  // in the world
    int point[2];  // of the group
    int group;
    Faces faces;
    int visibleStyle, hiddenStyle;  // -1 where there is no such line
    // What it is named after.
    int instance, triangle;
    // The edge of a curved surface whose outline this is, or null.
    const Edge* outline = nullptr;
    // The edge and its type if the style needs to know its Turn, or null.
    const Edge* shape = nullptr;
    LineType type = kLineOutline;
};

// Finds the visible and the hidden parts of a line.
void addLine(const Context& context, const Line& source, Found* out)
{
    const View& view = context.view;
    const Settings& settings = context.settings;
    const Instance& instance = context.scene.instances()[size_t(source.instance)];
    const bool drawsVisible = source.visibleStyle >= 0 && context.styles.draws(source.visibleStyle);
    const bool drawsHidden = source.hiddenStyle >= 0 && context.styles.draws(source.hiddenStyle);
    if (!drawsVisible && !drawsHidden)
        return;

    const GfVec3d &worldA = source.a, &worldB = source.b;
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

    // `aside` is a way on screen, in the units of ndc.
    const auto visibleAt = [&](double s, const GfVec2d& aside) {
        const double t = t0 + (t1 - t0) * line.toSpace(s);
        const GfVec3d ndc = line.ndc(s) + GfVec3d(aside[0], aside[1], 0.0);
        const GfVec3d point = aside == GfVec2d(0.0) ? worldA * (1.0 - t) + worldB * t
                                                    : project(homogeneous(ndc) * view.clipToWorld);
        // Towards the camera, and no further than the near plane.
        const GfVec3d end = project(GfVec4d(ndc[0], ndc[1], -1.0, 1.0) * view.clipToWorld);
        return !context.scene.occluded(point, end, source.faces);
    };
    const auto visible = [&](double s) { return visibleAt(s, GfVec2d(0.0)); };
    // Hidden pieces of a curved outline may turn out to be visible.
    const bool repair = settings.hideOccluded && drawsVisible && source.outline;
    const GfVec2d aside =
        repair ? view.toNdc(acrossOutline(instance, *source.outline, view, line.ndc(0.5)) * kFold * settings.curveTolerance)
               : GfVec2d(0.0);
    // See StrokePoint.
    const auto placeAt = [&](double s) {
        const double t = line.toSpace(s), full = t0 + (t1 - t0) * t;
        const GfVec3d place =
            context.toPlace[size_t(source.instance)].Transform(worldA * (1.0 - full) + worldB * full);
        const double w = line.wA * (1.0 - t) + line.wB * t;
        return GfVec4d(place[0], place[1], place[2], 1.0) / w;
    };
    const size_t first = out->segments.size();
    // Most lines are hidden, so only one that may leave a mark is measured.
    Turn turn;
    bool isMeasured = !source.shape;
    // From one part of the way on screen to another. `folded` is whether only the very
    // rim of something hides it.
    const auto emit = [&](double from, double to, bool isVisible, bool folded) {
        if (!repair && !(isVisible ? drawsVisible : drawsHidden))
            return;
        const GfVec3d a = line.ndc(from), b = line.ndc(to);
        Segment segment;
        segment.p[0] = GfVec2f(view.pixel(a));
        segment.p[1] = GfVec2f(view.pixel(b));
        segment.depth[0] = float(a[2] * 0.5 + 0.5);
        segment.depth[1] = float(b[2] * 0.5 + 0.5);
        segment.point[0] = from == 0.0 && t0 == 0.0 ? source.point[0] : -1;
        segment.point[1] = to == 1.0 && t1 == 1.0 ? source.point[1] : -1;
        segment.isCut[0] = from == 0.0 && t0 > 0.0;
        segment.isCut[1] = to == 1.0 && t1 < 1.0;
        segment.place[0] = placeAt(from);
        segment.place[1] = placeAt(to);
        if (!isMeasured && (isVisible || folded || drawsHidden))
        {
            turn = turnAt(instance, *source.shape, source.type, view);
            isMeasured = true;
        }
        segment.turn = turn;
        segment.group = source.group;
        segment.style = isVisible ? source.visibleStyle : source.hiddenStyle;
        segment.primId = instance.mesh->primId;
        segment.instanceId = instance.index;
        segment.elementId = source.triangle >= 0 ? instance.mesh->triangleFaces()[size_t(source.triangle)] : -1;
        if (repair)
        {
            const int edge = int(source.outline - instance.mesh->edges().data());
            out->outlines.push_back({out->segments.size(), edge, source.visibleStyle, isVisible, folded,
                                     out->segments.size() > first});
        }
        out->segments.push_back(segment);
    };
    if (!settings.hideOccluded)
    {
        emit(0.0, 1.0, true, false);
        return;
    }

    if (const Shadows* const shadows = context.shadows)
    {
        thread_local std::vector<std::pair<double, double>> parts, beyond;
        shadows->visible(worldA * (1.0 - t0) + worldB * t0, worldA * (1.0 - t1) + worldB * t1, source.faces, &parts);
        // The parts that would be visible a little to one side or the other.
        beyond.clear();
        if (repair && !(parts.size() == 1 && parts[0].first <= 0.0 && parts[0].second >= 1.0))
            for (const double side : {1.0, -1.0})
            {
                thread_local std::vector<std::pair<double, double>> more;
                const auto moved = [&](double s) {
                    const GfVec3d ndc = line.ndc(s) + GfVec3d(side * aside[0], side * aside[1], 0.0);
                    return project(homogeneous(ndc) * view.clipToWorld);
                };
                shadows->visible(moved(0.0), moved(1.0), source.faces, &more);
                beyond.insert(beyond.end(), more.begin(), more.end());
            }
        const auto emitPart = [&](double from, double to, bool isVisible) {
            const double s0 = line.toScreen(from), s1 = line.toScreen(to);
            const bool isLong = (from == 0.0 && to == 1.0) ||
                                (view.pixel(line.ndc(s1)) - view.pixel(line.ndc(s0))).GetLength() >= kShortest;
            // A curved outline must not lose a part, or it can't be followed from edge to edge.
            if (!isLong && !repair)
                return;
            const double middle = 0.5 * (from + to);
            const bool folded = std::any_of(beyond.begin(), beyond.end(), [&](const std::pair<double, double>& part) {
                return part.first <= middle && middle <= part.second;
            });
            emit(s0, s1, isVisible && isLong, folded || !isLong);
        };
        double end = 0.0;  // of the visible part before
        for (const auto& [from, to] : parts)
        {
            if (from > end)
                emitPart(end, from, false);
            emitPart(from, to, true);
            end = to;
        }
        if (end < 1.0)
            emitPart(end, 1.0, false);
        return;
    }

    // In the middle of equal pieces, never at an end: the faces around a corner meet there, and
    // rounding decides which of them a ray hits.
    const double length = (view.pixel(line.ndc(1.0)) - view.pixel(line.ndc(0.0))).GetLength();
    const int samples = std::clamp(int(std::ceil(length / kSampleSpacing)), 1, kMaxSamples);
    const auto at = [&](int i) { return (i + 0.5) / samples; };
    const auto isFolded = [&](double s) { return repair && (visibleAt(s, aside) || visibleAt(s, -aside)); };
    bool wasVisible = visible(at(0));
    bool folded = !wasVisible && isFolded(at(0));
    double start = 0.0;
    for (int i = 1; i < samples; ++i)
    {
        const bool isVisible = visible(at(i));
        if (isVisible == wasVisible)
        {
            folded = folded && !isVisible && isFolded(at(i));
            continue;
        }
        double low = at(i - 1), high = at(i);
        for (int k = 0; k < kBisections; ++k)
        {
            const double middle = 0.5 * (low + high);
            (visible(middle) == wasVisible ? low : high) = middle;
        }
        const double change = 0.5 * (low + high);
        emit(start, change, wasVisible, folded);
        start = change;
        wasVisible = isVisible;
        folded = !isVisible && isFolded(at(i));
    }
    emit(start, 1.0, wasVisible, folded);
}

bool followsShape(const Context& context, int style)
{
    return context.styles.draws(style) && context.styles.styles()[size_t(style)].shapeWeight != 0.0f;
}

void addEdge(const Context& context, int instanceIndex, const Edge& edge, Found* out)
{
    const Instance& instance = context.scene.instances()[size_t(instanceIndex)];
    const Mesh& mesh = *instance.mesh;
    Line line;
    LineType type;
    if (!isLine(instance, edge, context.eyes[size_t(instanceIndex)], context.view, &line.triangle, &type))
        return;
    line.a = instance.transform.Transform(GfVec3d(mesh.points()[size_t(edge.a)]));
    line.b = instance.transform.Transform(GfVec3d(mesh.points()[size_t(edge.b)]));
    line.point[0] = edge.a;
    line.point[1] = edge.b;
    line.group = line.instance = instanceIndex;
    line.faces = {{instanceIndex, instanceIndex}, {edge.tri[0], edge.tri[1]}};
    line.visibleStyle = context.styleBases[size_t(instanceIndex)] + StyleTable::index(type, false);
    line.hiddenStyle = context.styleBases[size_t(instanceIndex)] + StyleTable::index(type, true);
    if (type == kLineOutline && isSmooth(mesh, edge))
        line.outline = &edge;
    if (followsShape(context, line.visibleStyle) || followsShape(context, line.hiddenStyle))
    {
        line.shape = &edge;
        line.type = type;
    }
    addLine(context, line, out);
}

void addCrossing(const Context& context, const Meeting& meeting, int group, const Crossing& crossing, Found* out)
{
    const std::vector<Instance>& instances = context.scene.instances();
    // An edge that is a line in its own right is drawn as such, or not if someone suppressed it.
    for (int i = 0; i < 2; ++i)
    {
        if (crossing.edge[i] < 0)
            continue;
        const Instance& instance = instances[size_t(meeting.instance[i])];
        const Edge& edge = instance.mesh->edges()[size_t(crossing.edge[i])];
        int front;
        LineType type;
        if ((edge.kinds & kEdgeSuppressed) ||
            isLine(instance, edge, context.eyes[size_t(meeting.instance[i])], context.view, &front, &type))
            return;
    }

    // It belongs to both objects: the wider of their lines is drawn, and none if one wants none.
    const StyleTable& styles = context.styles;
    const auto styleOf = [&](int i, bool hidden) {
        return context.styleBases[size_t(meeting.instance[i])] + StyleTable::index(kLineIntersection, hidden);
    };
    const auto widthOf = [&](int style) {
        return style >= 0 && styles.draws(style) ? styles.styles()[size_t(style)].width : 0.0f;
    };
    const auto wider = [&](bool hidden) { return widthOf(styleOf(1, hidden)) > widthOf(styleOf(0, hidden)) ? 1 : 0; };
    const int owner = wider(false);
    const bool isWanted = styles.draws(styleOf(0, false)) && styles.draws(styleOf(1, false));

    Line line;
    const bool isOwn = meeting.instance[0] == meeting.instance[1];
    const auto point = [&](int i) {
        const GfVec3d& p = meeting.crossings->points[size_t(crossing.point[i])];
        return isOwn ? instances[size_t(meeting.instance[0])].transform.Transform(p) : p;
    };
    line.a = point(0);
    line.b = point(1);
    line.group = group;
    for (int i = 0; i < 2; ++i)
    {
        line.point[i] = crossing.point[i];
        line.faces.instance[i] = meeting.instance[i];
        line.faces.triangle[i] = crossing.triangle[i];
    }
    line.visibleStyle = isWanted ? styleOf(owner, false) : -1;
    line.hiddenStyle = styleOf(wider(true), true);
    line.instance = meeting.instance[owner];
    line.triangle = crossing.triangle[owner];
    // It may be next to the outline of a curved one, and then the triangles are too coarse to tell which of
    // the two there is to see.
    const int meetingStyle = line.visibleStyle;
    const GfVec3d middle = (line.a + line.b) * 0.5;
    for (int i = 0; i < 2; ++i)
    {
        const size_t index = size_t(meeting.instance[i]);
        const int outline = context.styleBases[index] + StyleTable::index(kLineOutline, false);
        if (!styles.draws(outline) || widthOf(outline) < widthOf(meetingStyle) ||
            !isCurved(*instances[index].mesh, crossing.triangle[i]))
            continue;
        const bool isOther =
            isOtherSide(instances[index], crossing.triangle[i], middle, context.eyes[index], context.view);
        thread_local std::vector<int> edges;
        edges.clear();
        findOutline(instances[index], crossing.triangle[i], isOther, context.eyes[index], context.view, &edges);
        if (!edges.empty())
        {
            // The outline is behind this line, under the other surface.
            const GfVec4d a = homogeneous(line.a) * context.view.worldToClip;
            const GfVec4d b = homogeneous(line.b) * context.view.worldToClip;
            if (!isWanted || a[3] <= 0.0 || b[3] <= 0.0)
                continue;
            const GfVec2d from(context.view.pixel(project(a))), to(context.view.pixel(project(b)));
            for (const int edge : edges)
                out->covers.push_back({int(index), edge, {from, to}, meetingStyle});
            continue;
        }
        if (!isOther)
            continue;
        // The outline is in front, and hides this line.
        line.visibleStyle = outline;
        line.instance = int(index);
        line.triangle = crossing.triangle[i];
        line.shape = followsShape(context, outline) ? edgeAlong(instances[index], line.triangle, line.b - line.a)
                                                    : nullptr;
    }
    addLine(context, line, out);
}

}  // namespace

bool findSegments(const Scene& scene, const Frame& frame, const StyleTable& styles,
                  const std::vector<int>& styleBases, const std::function<bool()>& cancelled,
                  std::vector<Segment>* segments)
{
    segments->clear();
    const View view(frame);
    std::unique_ptr<Shadows> shadows;
    if (frame.settings.hideOccluded && frame.settings.visibility == Visibility::kClip)
        shadows = std::make_unique<Shadows>(scene, frame, kGuard);

    struct Task
    {
        int group;  // an instance, or one of the meetings that come after them
        size_t begin, end;
    };
    std::vector<Task> tasks;
    const std::vector<Instance>& instances = scene.instances();
    const std::vector<Meeting>& meetings = scene.meetings();
    std::vector<GfVec4d> eyes(instances.size());
    std::vector<GfMatrix4d> toPlace(instances.size());
    const auto addTasks = [&](size_t group, size_t count) {
        for (size_t begin = 0; begin < count; begin += kEdgesPerTask)
            tasks.push_back({int(group), begin, std::min(begin + kEdgesPerTask, count)});
    };
    for (size_t i = 0; i < instances.size(); ++i)
    {
        const GfMatrix4d &toWorld = instances[i].transform, inverse = toWorld.GetInverse();
        eyes[i] = view.eye * inverse;
        const auto lengthOf = [&](int axis) { return toWorld.GetRow3(axis).GetLength(); };
        toPlace[i] = inverse * GfMatrix4d().SetScale(GfVec3d(lengthOf(0), lengthOf(1), lengthOf(2)));
        addTasks(i, instances[i].mesh->edges().size());
    }
    for (size_t i = 0; i < meetings.size(); ++i)
        addTasks(instances.size() + i, meetings[i].crossings->pieces.size());
    const Context context{scene, view, frame.settings, styles, styleBases, shadows.get(), eyes, toPlace};

    std::vector<OutlinePiece> outlines;
    std::vector<Cover> covers;
    std::vector<Found> found;
    size_t tasksPerRound = kFirstRound;
    for (size_t round = 0; round < tasks.size();)
    {
        if (cancelled())
            return false;
        const auto started = std::chrono::steady_clock::now();
        const size_t count = std::min(tasksPerRound, tasks.size() - round);
        if (found.size() < count)
            found.resize(count);
        WorkParallelForN(
            count,
            [&](size_t begin, size_t end) {
                for (size_t i = begin; i < end; ++i)
                {
                    const Task& task = tasks[round + i];
                    found[i].segments.clear();
                    found[i].outlines.clear();
                    found[i].covers.clear();
                    if (size_t(task.group) < instances.size())
                    {
                        const std::vector<Edge>& edges = instances[size_t(task.group)].mesh->edges();
                        for (size_t e = task.begin; e < task.end; ++e)
                            addEdge(context, task.group, edges[e], &found[i]);
                        continue;
                    }
                    const Meeting& meeting = meetings[size_t(task.group) - instances.size()];
                    for (size_t c = task.begin; c < task.end; ++c)
                        addCrossing(context, meeting, task.group, meeting.crossings->pieces[c], &found[i]);
                }
            },
            1);
        // In the tasks' order, whichever finished first.
        for (size_t i = 0; i < count; ++i)
        {
            for (OutlinePiece piece : found[i].outlines)
            {
                piece.segment += segments->size();
                outlines.push_back(piece);
            }
            covers.insert(covers.end(), found[i].covers.begin(), found[i].covers.end());
            segments->insert(segments->end(), found[i].segments.begin(), found[i].segments.end());
        }
        round += count;
        // What a round finds is the same however many tasks it has: only when `cancelled` is asked changes.
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        const double wanted = double(count) * kRoundSeconds / std::max(seconds, 1e-6);
        const size_t most = std::max(kFirstRound, std::min(4 * count, kMostTasksPerRound));
        tasksPerRound = size_t(std::clamp(wanted, double(kFirstRound), double(most)));
    }
    if (!outlines.empty())
    {
        closeGaps(outlines, segments);
        if (!covers.empty())
            coverOutlines(outlines, &covers, kFold * frame.settings.curveTolerance, segments);
        // What stays hidden was kept only for that.
        segments->erase(std::remove_if(segments->begin(), segments->end(),
                                       [&](const Segment& segment) { return segment.style < 0 || !styles.draws(segment.style); }),
                        segments->end());
    }
    return !cancelled();
}

}  // namespace ulr
