#include "core/visibility.h"

#include "core/cutOut.h"
#include "core/outline.h"
#include "core/shadows.h"

#include <pxr/base/gf/math.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/work/loops.h>
#include <pxr/base/work/threadLimits.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <thread>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Pixels between two visibility tests along a line, and how often the place where it changes is
// then halved: to 1/16 of a pixel.
constexpr double kSampleSpacing = 3.0;
constexpr int kBisections = 6;
constexpr int kMaxSamples = 4096;
// Edges or crossings to one task, and triangles.
constexpr size_t kEdgesPerTask = 1024;
constexpr size_t kTrianglesPerTask = 8192;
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
// How many times the rounding of an object a line of it has to be above a mirror. Those that lie on it, such as where
// a post stands on a polished floor, are there already.
constexpr double kOnMirror = 4.0;

GfVec4d homogeneous(const GfVec3d& p) { return GfVec4d(p[0], p[1], p[2], 1.0); }

GfVec3d project(const GfVec4d& p) { return GfVec3d(p[0], p[1], p[2]) / p[3]; }

struct View
{
    GfMatrix4d worldToClip, clipToWorld;
    GfVec4d eye;  // a point, or for parallel rays the direction to the camera with w 0
    GfRect2i window;
    double creaseAngle, cosCrease;
    double pixel1;  // the size of a pixel at a distance of 1
    // Set if this is what the camera sees in it. The view is the one of the mirrored camera then.
    const Mirror* mirror;
    GfVec2d low, high;  // of the part of the picture where lines are followed

    explicit View(const Frame& frame, const Mirror* seenIn = nullptr)
        : worldToClip(frame.view * frame.projection), clipToWorld(worldToClip.GetInverse()), window(frame.window),
          creaseAngle(GfDegreesToRadians(double(frame.settings.creaseAngle))), cosCrease(std::cos(creaseAngle)),
          pixel1(pixelSize(frame)), mirror(seenIn), low(seenIn ? seenIn->low() : GfVec2d(-kGuard)),
          high(seenIn ? seenIn->high() : GfVec2d(kGuard))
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
bool clip(const View& view, const GfVec4d& a, const GfVec4d& b, double* t0, double* t1)
{
    const auto distances = [&](const GfVec4d& p, double out[6]) {
        out[0] = p[3] + p[2];
        // The way by a mirror may be longer than to the far plane, which often is just behind the scene.
        out[1] = view.mirror ? 1.0 : p[3] - p[2];
        out[2] = p[0] - view.low[0] * p[3];
        out[3] = view.high[0] * p[3] - p[0];
        out[4] = p[1] - view.low[1] * p[3];
        out[5] = view.high[1] * p[3] - p[1];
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

// An instance as the camera sees it.
struct Shown
{
    const Instance* instance;
    GfMatrix4d toMesh;          // from the world to the mesh's own space
    GfMatrix4d toPlace;         // from the world to a StrokePoint's place
    GfVec4d eye;                // of the view, in the mesh's own space
    std::vector<int8_t> sides;  // facing(), for each triangle
    bool isOutside = false;     // no line of it is in the mirror whose view this is
};

// 1 when the camera is on the side of a triangle its normal points to, -1 on the other, and 0 when
// it sees the triangle edge-on, or so nearly that rounding would decide.
int facing(const Shown& shown, int triangle, const View& view)
{
    const Instance& instance = *shown.instance;
    const Mesh& mesh = *instance.mesh;
    const GfVec3i& v = mesh.triangles()[size_t(triangle)];
    const auto toward = [](const GfVec4d& to, const GfVec3d& p) {
        return GfVec3d(to[0] - to[3] * p[0], to[1] - to[3] * p[1], to[2] - to[3] * p[2]);
    };
    const GfVec3d way = toward(shown.eye, GfVec3d(mesh.points()[size_t(v[0])]));
    const double across = GfDot(mesh.triangleNormals()[size_t(triangle)], way);
    if (across * across <= kNearlyEdgeOn * kNearlyEdgeOn * way.GetLengthSq())
    {
        // How wide the triangle looks: its height, turned away.
        const auto point = [&](int i) { return instance.transform.Transform(GfVec3d(mesh.points()[size_t(v[i])])); };
        const GfVec3d a = point(0), b = point(1), c = point(2);
        const double longest = std::max({(b - a).GetLength(), (c - b).GetLength(), (a - c).GetLength()});
        const double width =
            std::abs(GfDot(GfCross(b - a, c - a), toward(view.eye, a).GetNormalized())) / longest;
        if (width <= kRoundingSafety * instance.rounding)
            return 0;
    }
    return across > 0.0 ? 1 : -1;
}

// Whether a triangle of a curved surface, seen from `side` as facing() has it, faces the other way than
// the surface does at all its corners.
bool isTilted(const Shown& shown, int triangle, int side)
{
    const Mesh& mesh = *shown.instance->mesh;
    const GfVec4d& eye = shown.eye;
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
bool isFalseIsland(const Shown& shown, int triangle)
{
    const Mesh& mesh = *shown.instance->mesh;
    const int side = shown.sides[size_t(triangle)];
    if (side == 0 || !isTilted(shown, triangle, side))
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
                const int other = shown.sides[size_t(at)];
                if (other == -side || std::find(island.begin(), island.begin() + count, at) != island.begin() + count)
                    continue;
                if (other == 0 || count == island.size() || !isTilted(shown, at, side))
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
bool isOtherSide(const Shown& shown, int triangle, const GfVec3d& point)
{
    const Mesh& mesh = *shown.instance->mesh;
    const GfVec4d& eye = shown.eye;
    const GfVec3i& v = mesh.triangles()[size_t(triangle)];
    const GfVec3d p = shown.toMesh.Transform(point);
    const GfVec3d& across = mesh.triangleNormals()[size_t(triangle)];
    GfVec3d normal(0.0);
    for (int i = 0; i < 3; ++i)
    {
        const GfVec3d a(mesh.points()[size_t(v[(i + 1) % 3])]), b(mesh.points()[size_t(v[(i + 2) % 3])]);
        normal += GfVec3d(mesh.normals()[size_t(v[i])]) * std::max(GfDot(GfCross(a - p, b - p), across), 0.0);
    }
    const GfVec3d toward(eye[0] - eye[3] * p[0], eye[1] - eye[3] * p[1], eye[2] - eye[3] * p[2]);
    return GfDot(normal, toward) * shown.sides[size_t(triangle)] < 0.0;
}

// Whether an edge is only there because a curved surface is made of triangles.
bool isSmooth(const Mesh& mesh, const Edge& edge)
{
    return mesh.surface() && edge.tri[1] >= 0 &&
           !(edge.kinds & (kEdgeBorder | kEdgeNonManifold | kEdgeSharp | kEdgeAngled));
}

// Where a curved surface ends on screen within a few triangles from one of them, on the way to the camera
// or, if not `inFront`, away from it: adds those edges to *found.
void findOutline(const Shown& shown, int triangle, bool inFront, std::vector<int>* found)
{
    const Mesh& mesh = *shown.instance->mesh;
    const GfVec4d& eye = shown.eye;
    const auto middleOf = [&](int t) {
        const GfVec3i& v = mesh.triangles()[size_t(t)];
        return GfVec3d(mesh.points()[size_t(v[0])] + mesh.points()[size_t(v[1])] + mesh.points()[size_t(v[2])]) / 3.0;
    };
    const int side = shown.sides[size_t(triangle)];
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
            if (shown.sides[size_t(other)] * (edge.flipped ? -1 : 1) != side)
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
bool isLine(const Shown& shown, const Edge& edge, const View& view, int* front, LineType* type)
{
    if (edge.kinds & kEdgeSuppressed)
        return false;
    *front = edge.tri[0];
    bool contour = false;
    if (edge.tri[1] >= 0)
    {
        // One seen edge-on has a contour on both sides, one behind the other in the picture. Taking
        // only one means guessing which is in front, and the other one is hidden.
        const int first = shown.sides[size_t(edge.tri[0])];
        const int second = shown.sides[size_t(edge.tri[1])] * (edge.flipped ? -1 : 1);
        contour = first != second;
        if (first <= 0 && second >= 0)
            *front = edge.tri[1];
        if (contour && !shown.instance->mesh->normals().empty() && !edge.flipped)
            contour = !isFalseIsland(shown, edge.tri[0]) && !isFalseIsland(shown, edge.tri[1]);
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
GfVec2d acrossOutline(const Shown& shown, const Edge& edge, const View& view, const GfVec3d& ndc)
{
    const std::vector<GfVec3d>& normals = shown.instance->mesh->triangleNormals();
    const GfVec3d normal = normals[size_t(edge.tri[0])] + normals[size_t(edge.tri[1])] * (edge.flipped ? -1.0 : 1.0);
    // As the plane through the edge, whose trace on screen it is.
    const GfVec3d point = shown.toMesh.Transform(project(homogeneous(ndc) * view.clipToWorld));
    const GfVec4d plane(normal[0], normal[1], normal[2], -GfDot(normal, point));
    const GfVec4d onScreen = (view.clipToWorld * shown.toMesh) * plane;
    const GfVec2d pixels(onScreen[0] / view.window.GetWidth(), onScreen[1] / view.window.GetHeight());
    return pixels.GetNormalized();
}

// What one task finds.
struct Found
{
    std::vector<Segment> segments;
    std::vector<OutlinePiece> outlines;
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
    const std::vector<Shown>& shown;  // the scene's instances
    // What the camera itself sees, as mirrors are seen by it.
    const View& direct;
    const Shadows* directShadows;

    // The style of an instance's lines, or -1 for one that never is in this view.
    int styleOf(int instance, LineType type, bool isHidden) const
    {
        const int style = styleBases[size_t(instance)] + StyleTable::index(type, isHidden);
        return !view.mirror ? style : isHidden ? -1 : StyleTable::reflectionOf(style);
    }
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
    // The parts of it, in space, where its surface is there: a texture may have cut out the rest. Null for all of it.
    const std::vector<std::pair<double, double>>* there = nullptr;
    // The edge and its type if the style needs to know its Turn, or null.
    const Edge* shape = nullptr;
    LineType type = kLineOutline;
};

// What a place is seen as: hidden, with nothing before it, or behind clear surfaces that let so much of it through,
// from 1 to kThroughLevels.
constexpr int kLevelHidden = -1;

int levelOf(const Sight& sight)
{
    if (sight.isHidden)
        return kLevelHidden;
    if (sight.panes == 0)
        return 0;
    // Too little to be seen is none.
    const int level = int(std::lround(sight.through * kThroughLevels));
    return level < 1 ? kLevelHidden : std::min(level, kThroughLevels);
}

// Of two that are not hidden, the one that is seen through less.
const Sight& clearer(const Sight& a, const Sight& b)
{
    if ((a.panes == 0) != (b.panes == 0))
        return a.panes == 0 ? a : b;
    return a.through != b.through ? (a.through > b.through ? a : b) : a.panes <= b.panes ? a : b;
}

// The style of a part of a line that nothing hides, at a level above kLevelHidden. One that is not drawn behind
// clear surfaces is hidden there.
int styleAt(const Context& context, const Line& line, int level)
{
    if (level == 0)
        return line.visibleStyle;
    const int style = line.visibleStyle < 0 ? -1 : StyleTable::throughOf(line.visibleStyle, level);
    return style >= 0 && context.styles.draws(style) ? style : line.hiddenStyle;
}

// A line cut to what the camera sees of it. Parts of its way go from 0 to 1 on screen.
class Traced
{
public:
    Traced(const Context& context, const Line& source)
        : _context(context), _source(source), _shown(context.shown[size_t(source.instance)]),
          _isMeasured(!source.shape),
          // In a mirror, what is clear hides nothing, and that is all.
          _hasCover(context.settings.hideOccluded && !context.view.mirror && context.scene.hasClear())
    {
        const View& view = context.view;
        const GfVec4d fullA = homogeneous(source.a) * view.worldToClip;
        const GfVec4d fullB = homogeneous(source.b) * view.worldToClip;
        if (!clip(view, fullA, fullB, &_t0, &_t1) || !_clipToMirror())
            return;
        _line.clipA = fullA * (1.0 - _t0) + fullB * _t0;
        _line.clipB = fullA * (1.0 - _t1) + fullB * _t1;
        _line.wA = _line.clipA[3];
        _line.wB = _line.clipB[3];
        _isSeen = _line.wA > 0.0 && _line.wB > 0.0;
        if (!view.mirror || !_isSeen)
            return;
        _trace = _traceOf(_pointAt(0.0), _pointAt(1.0));
    }

    // Nothing else may be asked if it is outside of what the camera sees.
    bool isSeen() const { return _isSeen; }
    const Projected& line() const { return _line; }
    // From a part of the whole line in space to a part of the way on screen, no less than 0 and no more than 1.
    double toScreen(double full) const
    {
        return full <= _t0 ? 0.0 : full >= _t1 ? 1.0 : _line.toScreen((full - _t0) / (_t1 - _t0));
    }

    double lengthOf(double from, double to) const
    {
        const View& view = _context.view;
        return (view.pixel(_line.ndc(to)) - view.pixel(_line.ndc(from))).GetLength();
    }
    // The visible parts are looked for in the middle of so many equal pieces, never at an end: the faces
    // around a corner meet there, and rounding decides which of them a ray hits.
    int samples() const { return std::clamp(int(std::ceil(lengthOf(0.0, 1.0) / kSampleSpacing)), 1, kMaxSamples); }

    bool isVisible(double s) const { return _isVisible(s, GfVec2d(0.0)); }

    // Whether clear surfaces may be before it.
    bool hasCover() const { return _hasCover; }

    // What a place is seen as, by a ray.
    int levelAt(double s) const
    {
        if (!_hasCover)
            return isVisible(s) ? 0 : kLevelHidden;
        const Sight on = _sightAt(s, GfVec2d(0.0));
        if (on.isHidden || on.panes == 0 || !_isOwnRim())
            return levelOf(on);
        const GfVec2d aside = _aside();
        const Sight sides[2] = {_sightAt(s, aside), _sightAt(s, -aside)};
        if (sides[0].isHidden || sides[1].isHidden)
            return levelOf(sides[0].isHidden ? sides[1].isHidden ? on : sides[1] : sides[0]);
        return levelOf(clearer(sides[0], sides[1]));
    }

    // The same for the middle of a part, by whatever the frame finds visible parts with.
    int levelIn(double from, double to) const
    {
        if (!_context.shadows || !_hasCover)
            return levelAt(0.5 * (from + to));
        thread_local std::vector<SightPart> covers;
        findCovers(&covers);
        const double middle = 0.5 * (_line.toSpace(from) + _line.toSpace(to));
        for (const SightPart& cover : covers)
            if (middle <= cover.to)
                return levelOf(cover.sight);
        return 0;
    }

    // The clear surfaces before the parts of the way, in space: see Shadows::covers().
    void findCovers(std::vector<SightPart>* parts) const
    {
        const Shadows& shadows = *_context.shadows;
        if (!_isOwnRim())
        {
            shadows.covers(_pointAt(0.0), _pointAt(1.0), _source.faces, parts);
            return;
        }
        const GfVec2d aside = _aside();
        thread_local std::vector<SightPart> sides[2];
        for (int i = 0; i < 2; ++i)
        {
            const GfVec2d moved = aside * (i == 0 ? 1.0 : -1.0);
            shadows.covers(_moved(0.0, moved), _moved(1.0, moved), _source.faces, &sides[i]);
        }
        parts->clear();
        for (size_t i = 0, k = 0; i < sides[0].size() && k < sides[1].size();)
        {
            const SightPart &a = sides[0][i], &b = sides[1][k];
            const double from = parts->empty() ? 0.0 : parts->back().to, to = std::min(a.to, b.to);
            const Sight& sight = clearer(a.sight, b.sight);
            if (!parts->empty() && levelOf(parts->back().sight) == levelOf(sight))
                parts->back().to = to;
            else
                parts->push_back({from, to, sight});
            i += a.to <= to ? 1 : 0;
            k += b.to <= to ? 1 : 0;
        }
    }

    // The parts that no triangle hides, in space.
    void findVisible(std::vector<std::pair<double, double>>* parts) const
    {
        _findVisible(_pointAt(0.0), _pointAt(1.0), parts);
    }

    // In a mirror: the parts whose image is on it and in the picture, in space.
    void findReflected(std::vector<std::pair<double, double>>* parts) const
    {
        _findReflected(_pointAt(0.0), _pointAt(1.0), false, parts);
    }

    // Whether a hidden part of an outline would be visible a little to one side or the other.
    bool isFolded(double from, double to) const
    {
        const GfVec2d across = acrossOutline(_shown, *_source.outline, _context.view, _line.ndc(0.5));
        const GfVec2d aside = _context.view.toNdc(across * kFold * _context.settings.curveTolerance);
        if (_context.shadows)
        {
            const double middle = 0.5 * (_line.toSpace(from) + _line.toSpace(to));
            thread_local std::vector<std::pair<double, double>> parts;
            for (const double side : {1.0, -1.0})
            {
                const GfVec2d moved = aside * side;
                _findVisible(_moved(0.0, moved), _moved(1.0, moved), &parts);
                if (std::any_of(parts.begin(), parts.end(), [&](const std::pair<double, double>& part) {
                        return part.first <= middle && middle <= part.second;
                    }))
                    return true;
            }
            return false;
        }
        const int count = samples();
        for (int i = std::max(int(from * count - 0.5), 0); i < count; ++i)
        {
            const double s = (i + 0.5) / count;
            if (s > to)
                break;
            if (s >= from && !_isVisible(s, aside) && !_isVisible(s, -aside))
                return false;
        }
        return true;
    }

    Segment segment(double from, double to, int style)
    {
        const View& view = _context.view;
        const Instance& instance = *_shown.instance;
        const GfVec3d a = _line.ndc(from), b = _line.ndc(to);
        Segment segment;
        segment.p[0] = GfVec2f(view.pixel(a));
        segment.p[1] = GfVec2f(view.pixel(b));
        segment.depth[0] = float(a[2] * 0.5 + 0.5);
        segment.depth[1] = float(b[2] * 0.5 + 0.5);
        segment.point[0] = pointAt(0, from);
        segment.point[1] = pointAt(1, to);
        segment.isCut[0] = from == 0.0 && _t0 > 0.0;
        segment.isCut[1] = to == 1.0 && _t1 < 1.0;
        segment.place[0] = _placeAt(from);
        segment.place[1] = _placeAt(to);
        if (!_isMeasured)
        {
            _turn = turnAt(instance, *_source.shape, _source.type, view);
            _isMeasured = true;
        }
        segment.turn = _turn;
        for (int i = 0; i < 2; ++i)
            if (const int triangle = _source.faces.triangle[i]; triangle >= 0)
            {
                const Shown& shown = _context.shown[size_t(_source.faces.instance[i])];
                const GfVec3d& normal = shown.instance->mesh->triangleNormals()[size_t(triangle)];
                segment.normal[i] = GfVec3f(shown.toMesh.GetTranspose().TransformDir(normal).GetNormalized());
            }
        segment.group = _source.group;
        segment.style = style;
        segment.primId = instance.mesh->placement.primId;
        segment.instanceId = instance.index;
        segment.elementId = _source.triangle >= 0 ? instance.mesh->triangleFaces()[size_t(_source.triangle)] : -1;
        if (const Mirror* const mirror = view.mirror)
        {
            // It is where the mirror is, for all that looks for something there.
            segment.depth[0] = float(_trace.ndc(from)[2] * 0.5 + 0.5);
            segment.depth[1] = float(_trace.ndc(to)[2] * 0.5 + 0.5);
            const Mirror::Face& face = mirror->face(
                std::max(mirror->find(mirror->trace(_pointAt(0.5 * (from + to)), view.eye, mirror->margin())), 0));
            const Instance& seen = _context.scene.instances()[size_t(face.instance)];
            segment.mirror = GfVec3i(seen.mesh->placement.primId, seen.index,
                                     seen.mesh->triangleFaces()[size_t(face.triangle)]);
        }
        return segment;
    }

    // The point of the group at an end of a part, or -1 if it ends somewhere along the line.
    int pointAt(int end, double s) const
    {
        const bool isEnd = end == 0 ? s == 0.0 && _t0 == 0.0 : s == 1.0 && _t1 == 1.0;
        return isEnd ? _source.point[end] : -1;
    }

private:
    // Whether the line is the outline of a curved surface that is clear. Its own triangles lie before it here and
    // there, as they do with any curved surface, but they hide nothing: so it is looked at a little to both sides,
    // and on one of them they are not.
    bool _isOwnRim() const { return _source.outline && _shown.instance->clear; }
    GfVec2d _aside() const
    {
        const GfVec2d across = acrossOutline(_shown, *_source.outline, _context.view, _line.ndc(0.5));
        return _context.view.toNdc(across * kFold * _context.settings.curveTolerance);
    }
    // What a point is seen through, or one that is `aside` of it on screen.
    Sight _sightAt(double s, const GfVec2d& aside) const
    {
        const GfVec3d ndc = _line.ndc(s) + GfVec3d(aside[0], aside[1], 0.0);
        const GfVec3d point = aside == GfVec2d(0.0) ? _pointAt(s) : _moved(s, aside);
        const GfVec3d end = project(GfVec4d(ndc[0], ndc[1], -1.0, 1.0) * _context.view.clipToWorld);
        return _context.scene.sight(point, end, _source.faces);
    }

    // Cuts off what is behind the mirror or on it.
    bool _clipToMirror()
    {
        const Mirror* const mirror = _context.view.mirror;
        if (!mirror)
            return true;
        const double least = 2.0 * mirror->margin() + kOnMirror * _shown.instance->rounding;
        const double a = mirror->height(_source.a) - least, b = mirror->height(_source.b) - least;
        if (a <= 0.0 && b <= 0.0)
            return false;
        if (a < 0.0)
            _t0 = std::max(_t0, a / (a - b));
        else if (b < 0.0)
            _t1 = std::min(_t1, a / (a - b));
        return _t0 < _t1;
    }

    // The image of a line between two points, which is on the mirror, as the camera sees it. It is where the line is
    // in this view.
    Projected _traceOf(const GfVec3d& a, const GfVec3d& b) const
    {
        const View& view = _context.view;
        Projected trace;
        trace.clipA = homogeneous(view.mirror->trace(a, view.eye, view.mirror->margin())) * _context.direct.worldToClip;
        trace.clipB = homogeneous(view.mirror->trace(b, view.eye, view.mirror->margin())) * _context.direct.worldToClip;
        trace.wA = trace.clipA[3];
        trace.wB = trace.clipB[3];
        return trace;
    }

    // Those of the mirror, for the way from it to the camera.
    Faces _mirrorFaces(int triangle) const
    {
        const Mirror::Face& face = _context.view.mirror->face(triangle);
        return {{face.instance, face.instance}, {face.triangle, face.triangle}};
    }

    // The parts of the way between two points in this view that nothing hides.
    void _findVisible(const GfVec3d& a, const GfVec3d& b, std::vector<std::pair<double, double>>* parts) const
    {
        if (!_context.view.mirror)
        {
            _context.shadows->visible(a, b, _source.faces, parts);
            return;
        }
        thread_local std::vector<std::pair<double, double>> reflected;
        _findReflected(a, b, true, &reflected);
        parts->clear();
        if (reflected.empty())
            return;
        _context.shadows->visible(a, b, _source.faces, parts);
        intersect(reflected, parts);
    }

    // The parts whose image is on the mirror and in the picture, and if `isSeen` those where nothing hides it from
    // the camera.
    void _findReflected(const GfVec3d& a, const GfVec3d& b, bool isSeen,
                        std::vector<std::pair<double, double>>* parts) const
    {
        const View& view = _context.view;
        const Mirror& mirror = *view.mirror;
        const GfVec3d from = mirror.trace(a, view.eye, mirror.margin()), to = mirror.trace(b, view.eye, mirror.margin());
        const Projected trace = _traceOf(a, b);
        mirror.cover(from, to, parts);
        double t0, t1;
        if (parts->empty() || !clip(_context.direct, trace.clipA, trace.clipB, &t0, &t1))
        {
            parts->clear();
            return;
        }
        thread_local std::vector<std::pair<double, double>> seen;
        seen.assign(1, {0.0, 1.0});
        if (isSeen)
            _context.directShadows->visible(from * (1.0 - t0) + to * t0, from * (1.0 - t1) + to * t1, _mirrorFaces(0),
                                            &seen);
        for (auto& part : seen)
            part = {part.first == 0.0 ? t0 : t0 + (t1 - t0) * part.first,
                    part.second == 1.0 ? t1 : t0 + (t1 - t0) * part.second};
        intersect(seen, parts);
        // From the way of the image to that of the line. On screen they are the same.
        const auto toLine = [&](double t) { return t == 0.0 || t == 1.0 ? t : _line.toSpace(trace.toScreen(t)); };
        for (auto& part : *parts)
            part = {toLine(part.first), toLine(part.second)};
    }

    // Whether a point is to be seen in the mirror.
    bool _isReflected(const GfVec3d& point) const
    {
        const View& view = _context.view;
        const Mirror& mirror = *view.mirror;
        if (mirror.height(point) <= mirror.margin())
            return false;
        const GfVec3d image = mirror.trace(point, view.eye, mirror.margin());
        const int triangle = mirror.find(image);
        if (triangle < 0)
            return false;
        const GfVec4d clipped = homogeneous(image) * _context.direct.worldToClip;
        if (!(clipped[3] > 0.0) || std::abs(clipped[2]) > clipped[3])
            return false;
        // To the mirror first. A ray is made of floats, and must not reach the mirror itself.
        const double reach = std::abs(point[0]) + std::abs(point[1]) + std::abs(point[2]) + std::abs(image[0]) +
                             std::abs(image[1]) + std::abs(image[2]);
        const GfVec3d before = mirror.trace(point, view.eye, mirror.margin() + 4.0 * 0x1p-24 * reach);
        if (_context.scene.occluded(point, before, _source.faces))
            return false;
        const GfVec3d end =
            project(GfVec4d(clipped[0] / clipped[3], clipped[1] / clipped[3], -1.0, 1.0) * _context.direct.clipToWorld);
        return !_context.scene.occluded(image, end, _mirrorFaces(triangle));
    }

    GfVec3d _pointAt(double s) const
    {
        const double t = s == 0.0 ? _t0 : s == 1.0 ? _t1 : _t0 + (_t1 - _t0) * _line.toSpace(s);
        return _source.a * (1.0 - t) + _source.b * t;
    }
    GfVec3d _moved(double s, const GfVec2d& aside) const
    {
        const GfVec3d ndc = _line.ndc(s) + GfVec3d(aside[0], aside[1], 0.0);
        return project(homogeneous(ndc) * _context.view.clipToWorld);
    }
    // `aside` is a way on screen, in the units of ndc.
    bool _isVisible(double s, const GfVec2d& aside) const
    {
        const GfVec3d ndc = _line.ndc(s) + GfVec3d(aside[0], aside[1], 0.0);
        const GfVec3d point = aside == GfVec2d(0.0) ? _pointAt(s) : _moved(s, aside);
        if (_context.view.mirror)
            return _isReflected(point);
        // Towards the camera, and no further than the near plane.
        const GfVec3d end = project(GfVec4d(ndc[0], ndc[1], -1.0, 1.0) * _context.view.clipToWorld);
        return !_context.scene.occluded(point, end, _source.faces);
    }
    // See StrokePoint.
    GfVec4d _placeAt(double s) const
    {
        const double t = _line.toSpace(s), full = _t0 + (_t1 - _t0) * t;
        const GfVec3d place = _shown.toPlace.Transform(_source.a * (1.0 - full) + _source.b * full);
        const double w = _line.wA * (1.0 - t) + _line.wB * t;
        return GfVec4d(place[0], place[1], place[2], 1.0) / w;
    }

    const Context& _context;
    const Line& _source;
    const Shown& _shown;
    Projected _line;
    Projected _trace;  // in a mirror: see _traceOf()
    double _t0 = 0.0, _t1 = 1.0;
    bool _isSeen = false;
    Turn _turn;
    bool _isMeasured;
    bool _hasCover;
};

// A part of the way on screen, visible or hidden, or known to be hidden by the very rim of something only.
struct Part
{
    double from, to;
    bool isVisible, isFolded;
    // Of a visible one: 0 with nothing before it, or what the clear surfaces before it let through. See levelOf().
    int level = 0;
};

// The style of a part of a line.
int styleOf(const Context& context, const Line& line, const Part& part)
{
    return part.isVisible ? styleAt(context, line, part.level) : line.hiddenStyle;
}

// The visible and the hidden parts of a line, in order, as if its surface was there everywhere. Of a curved outline all
// of them are needed, however short, or it can't be followed from edge to edge.
void findAllParts(const Context& context, const Traced& traced, bool needsAll, std::vector<Part>* parts)
{
    parts->clear();
    if (!context.settings.hideOccluded)
    {
        // A line in a mirror still ends with it.
        thread_local std::vector<std::pair<double, double>> visible;
        visible.assign(1, {0.0, 1.0});
        if (context.view.mirror)
            traced.findReflected(&visible);
        for (const auto& [from, to] : visible)
            parts->push_back({traced.line().toScreen(from), traced.line().toScreen(to), true, false, 0});
        return;
    }
    if (context.shadows)
    {
        thread_local std::vector<std::pair<double, double>> visible;
        traced.findVisible(&visible);
        const auto lengthOf = [&](double from, double to) {
            return traced.lengthOf(traced.line().toScreen(from), traced.line().toScreen(to));
        };
        const auto add = [&](double from, double to, bool isVisible, int level) {
            const bool isLong = (from == 0.0 && to == 1.0) || lengthOf(from, to) >= kShortest;
            if (!isLong && !needsAll)
                return;
            const Part part{traced.line().toScreen(from), traced.line().toScreen(to), isVisible && isLong, !isLong,
                            level};
            // Hidden by one thing and then by another is hidden all the same.
            if (!parts->empty() && !part.isVisible && !part.isFolded && !parts->back().isVisible &&
                !parts->back().isFolded && parts->back().to == part.from)
                parts->back().to = part.to;
            else
                parts->push_back(part);
        };
        thread_local std::vector<SightPart> covers;
        if (traced.hasCover() && !visible.empty())
            traced.findCovers(&covers);
        // A visible part, cut where it goes behind something clear or comes out again.
        const auto addVisible = [&](double from, double to) {
            if (!traced.hasCover())
            {
                add(from, to, true, 0);
                return;
            }
            struct Piece
            {
                double from, to;
                int level;
            };
            thread_local std::vector<Piece> pieces;
            pieces.clear();
            for (const SightPart& cover : covers)
            {
                const Piece piece{std::max(from, cover.from), std::min(to, cover.to), levelOf(cover.sight)};
                if (piece.from >= piece.to)
                    continue;
                if (pieces.empty())
                    pieces.push_back(piece);
                // What is too short to see is as the one before it, or as the next if it is the first.
                else if (pieces.back().level == piece.level || lengthOf(piece.from, piece.to) < kShortest)
                    pieces.back().to = piece.to;
                else if (pieces.size() == 1 && lengthOf(pieces[0].from, pieces[0].to) < kShortest)
                    pieces[0] = {pieces[0].from, piece.to, piece.level};
                else
                    pieces.push_back(piece);
            }
            for (const Piece& piece : pieces)
                add(piece.from, piece.to, piece.level != kLevelHidden, std::max(piece.level, 0));
        };
        double end = 0.0;  // of the visible part before
        for (const auto& [from, to] : visible)
        {
            if (from > end)
                add(end, from, false, 0);
            addVisible(from, to);
            end = to;
        }
        if (end < 1.0)
            add(end, 1.0, false, 0);
        return;
    }

    const int samples = traced.samples();
    const auto at = [&](int i) { return (i + 0.5) / samples; };
    const auto add = [&](double from, double to, int level) {
        parts->push_back({from, to, level != kLevelHidden, false, std::max(level, 0)});
    };
    int was = traced.levelAt(at(0));
    double start = 0.0;
    for (int i = 1; i < samples; ++i)
    {
        const int level = traced.levelAt(at(i));
        if (level == was)
            continue;
        double low = at(i - 1), high = at(i);
        for (int k = 0; k < kBisections; ++k)
        {
            const double middle = 0.5 * (low + high);
            (traced.levelAt(middle) == was ? low : high) = middle;
        }
        const double change = 0.5 * (low + high);
        add(start, change, was);
        start = change;
        was = level;
    }
    add(start, 1.0, was);
}

// The same, without those where its surface is cut out.
void findParts(const Context& context, const Line& line, const Traced& traced, bool needsAll, std::vector<Part>* parts)
{
    if (line.there && line.there->empty())
    {
        parts->clear();
        return;
    }
    findAllParts(context, traced, needsAll, parts);
    if (!line.there)
        return;
    thread_local std::vector<Part> all;
    all.swap(*parts);
    parts->clear();
    for (const Part& part : all)
        for (const auto& [first, last] : *line.there)
        {
            Part left = part;
            left.from = std::max(part.from, traced.toScreen(first));
            left.to = std::min(part.to, traced.toScreen(last));
            const bool isWhole = left.from == part.from && left.to == part.to;
            if (left.from < left.to && (isWhole || needsAll || traced.lengthOf(left.from, left.to) >= kShortest))
                parts->push_back(left);
        }
}

bool isDrawn(const Context& context, int style) { return style >= 0 && context.styles.draws(style); }

void addEdge(const Context& context, const Line& line, Found* out)
{
    // Also where it is behind something clear.
    const bool drawsVisible =
        isDrawn(context, line.visibleStyle) || (line.visibleStyle >= 0 && context.scene.hasClear() &&
                                                !context.view.mirror && context.styles.drawsThrough(line.visibleStyle));
    const bool drawsHidden = isDrawn(context, line.hiddenStyle);
    if (!drawsVisible && !drawsHidden)
        return;
    Traced traced(context, line);
    if (!traced.isSeen())
        return;
    // Hidden pieces of a curved outline may turn out to be visible. Few do, so they have no segment before that
    // unless hidden lines are drawn.
    const bool isOutline = context.settings.hideOccluded && drawsVisible && line.outline;
    thread_local std::vector<Part> parts;
    findParts(context, line, traced, isOutline, &parts);
    double end = -1.0;  // of the part before
    for (const Part& part : parts)
    {
        const bool continues = part.from == end;
        end = part.to;
        const int style = styleOf(context, line, part);
        const bool hasSegment = isDrawn(context, style);
        if (isOutline)
        {
            const Mesh& mesh = *context.shown[size_t(line.instance)].instance->mesh;
            out->outlines.push_back({out->segments.size(), hasSegment, line.group,
                                     int(line.outline - mesh.edges().data()),
                                     {traced.pointAt(0, part.from), traced.pointAt(1, part.to)},
                                     part.isVisible ? style : line.visibleStyle, part.isVisible,
                                     continues, part.from, part.to, part.isFolded});
        }
        if (hasSegment)
            out->segments.push_back(traced.segment(part.from, part.to, style));
    }
}

// Whether a line in this style, or what lies under it, has a width that follows its surface.
bool followsShape(const Context& context, int style)
{
    const auto follows = [&](int i) {
        return isDrawn(context, i) && context.styles.styles()[size_t(i)].shapeWeight != 0.0f;
    };
    return follows(style) || (StyleTable::isVisible(style) && follows(StyleTable::underOf(style)));
}

// Whether an edge is within a surface that goes on and does not turn away there: most are, and none is a line.
bool isInner(const Shown& shown, const Edge& edge)
{
    constexpr uint32_t kLines =
        kEdgeForced | kEdgeBorder | kEdgeNonManifold | kEdgePart | kEdgeSharp | kEdgeAngled;
    return !(edge.kinds & kLines) && edge.tri[1] >= 0 &&
           shown.sides[size_t(edge.tri[0])] == shown.sides[size_t(edge.tri[1])] * (edge.flipped ? -1 : 1);
}

// The line at an edge, if there is one in this view.
bool findLine(const Context& context, int instanceIndex, const Edge& edge, Line* line)
{
    const Shown& shown = context.shown[size_t(instanceIndex)];
    const Instance& instance = *shown.instance;
    const Mesh& mesh = *instance.mesh;
    LineType type;
    if (!isLine(shown, edge, context.view, &line->triangle, &type))
        return false;
    line->a = instance.transform.Transform(GfVec3d(mesh.points()[size_t(edge.a)]));
    line->b = instance.transform.Transform(GfVec3d(mesh.points()[size_t(edge.b)]));
    line->point[0] = edge.a;
    line->point[1] = edge.b;
    line->group = line->instance = instanceIndex;
    line->faces = {{instanceIndex, instanceIndex}, {edge.tri[0], edge.tri[1]}};
    line->visibleStyle = context.styleOf(instanceIndex, type, false);
    line->hiddenStyle = context.styleOf(instanceIndex, type, true);
    if (type == kLineOutline && isSmooth(mesh, edge))
        line->outline = &edge;
    if (followsShape(context, line->visibleStyle) || followsShape(context, line->hiddenStyle))
    {
        line->shape = &edge;
        line->type = type;
    }
    return true;
}

// A line where two surfaces meet. It belongs to both objects: the wider of their lines is drawn, and none if one
// wants none.
class MeetingLine
{
public:
    MeetingLine(const Context& context, const Meeting& meeting, int group)
        : _context(context), _meeting(meeting), _group(group)
    {
        const auto styleOf = [&](int i, bool hidden) {
            return context.styleOf(meeting.instance[i], kLineIntersection, hidden);
        };
        const auto wider = [&](bool hidden) {
            return _widthOf(styleOf(1, hidden)) > _widthOf(styleOf(0, hidden)) ? 1 : 0;
        };
        _owner = wider(false);
        const bool isWanted = context.styles.draws(styleOf(0, false)) && context.styles.draws(styleOf(1, false));
        _visibleStyle = isWanted ? styleOf(_owner, false) : -1;
        _hiddenStyle = styleOf(wider(true), true);
        for (int i = 0; i < 2; ++i)
        {
            _outlines[i] = context.styleOf(meeting.instance[i], kLineOutline, false);
            _hasOutline[i] =
                context.styles.draws(_outlines[i]) && _widthOf(_outlines[i]) >= _widthOf(_visibleStyle);
        }
    }

    void add(const Crossing& crossing, Found* out) const
    {
        const bool drawsHidden = isDrawn(_context, _hiddenStyle);
        const bool isNext = _isNextToOutline(crossing, 0) || _isNextToOutline(crossing, 1);
        if ((_visibleStyle < 0 && !drawsHidden && !isNext) || _isEdge(crossing))
            return;
        Line line = _lineOf(crossing);
        thread_local std::vector<Part> parts;
        {
            const Traced traced(_context, line);
            if (!traced.isSeen())
                return;
            thread_local std::vector<std::pair<double, double>> there;
            if (_context.scene.hasClear() &&
                !findCrossing(_context.scene.instances(), line.faces, line.a, line.b, &there))
                line.there = &there;
            findParts(_context, line, traced, false, &parts);
        }
        // Most are hidden.
        if (!drawsHidden && std::none_of(parts.begin(), parts.end(), [](const Part& part) { return part.isVisible; }))
            return;

        // It may be next to the outline of a curved one, and then the triangles are too coarse to tell which of
        // the two there is to see.
        for (int i = 0; i < 2; ++i)
        {
            thread_local std::vector<int> edges;
            if (!_isNextToOutline(crossing, i) || !_findOutline(crossing, i, line, &edges) || !edges.empty())
                continue;
            // The outline is in front, and hides this line.
            const Instance& instance = *_context.shown[size_t(_meeting.instance[i])].instance;
            line.visibleStyle = _outlines[i];
            line.instance = _meeting.instance[i];
            line.triangle = crossing.triangle[i];
            line.shape = followsShape(_context, _outlines[i]) ? edgeAlong(instance, line.triangle, line.b - line.a)
                                                              : nullptr;
        }
        Traced traced(_context, line);
        for (const Part& part : parts)
            if (const int style = styleOf(_context, line, part); isDrawn(_context, style))
                out->segments.push_back(traced.segment(part.from, part.to, style));
    }

    // The outlines that are behind this line, under the other surface. `isNear` is for each of the two, whether an
    // outline to see is within a few triangles of one, or null if there is none.
    void addCovers(const Crossing& crossing, const std::vector<char>* const isNear[2], std::vector<Cover>* covers) const
    {
        if (_visibleStyle < 0)
            return;
        for (int i = 0; i < 2; ++i)
        {
            thread_local std::vector<int> edges;
            if (!isNear[i] || !(*isNear[i])[size_t(crossing.triangle[i])] || !_isNextToOutline(crossing, i))
                continue;
            if (_isEdge(crossing))
                return;
            const Line line = _lineOf(crossing);
            thread_local std::vector<std::pair<double, double>> there;
            if (_context.scene.hasClear() &&
                !findCrossing(_context.scene.instances(), line.faces, line.a, line.b, &there) && there.empty())
                return;
            _findOutline(crossing, i, line, &edges);
            const GfVec4d a = homogeneous(line.a) * _context.view.worldToClip;
            const GfVec4d b = homogeneous(line.b) * _context.view.worldToClip;
            if (edges.empty() || a[3] <= 0.0 || b[3] <= 0.0)
                continue;
            const GfVec2d from(_context.view.pixel(project(a))), to(_context.view.pixel(project(b)));
            for (const int edge : edges)
                covers->push_back({_meeting.instance[i], edge, {from, to}, _visibleStyle});
        }
    }

private:
    float _widthOf(int style) const
    {
        return isDrawn(_context, style) ? _context.styles.styles()[size_t(style)].width : 0.0f;
    }

    // Whether it lies along an edge that is a line in its own right. That is drawn as such, or not if someone
    // suppressed it.
    bool _isEdge(const Crossing& crossing) const
    {
        for (int i = 0; i < 2; ++i)
        {
            if (crossing.edge[i] < 0)
                continue;
            const Shown& shown = _context.shown[size_t(_meeting.instance[i])];
            const Edge& edge = shown.instance->mesh->edges()[size_t(crossing.edge[i])];
            int front;
            LineType type;
            if ((edge.kinds & kEdgeSuppressed) || isLine(shown, edge, _context.view, &front, &type))
                return true;
        }
        return false;
    }

    // Whether an outline of one of the two may matter to the line.
    bool _isNextToOutline(const Crossing& crossing, int i) const
    {
        return _hasOutline[i] &&
               isCurved(*_context.shown[size_t(_meeting.instance[i])].instance->mesh, crossing.triangle[i]);
    }

    // Looks for that outline, and tells whether it is on the other side of the line than the triangles have it.
    bool _findOutline(const Crossing& crossing, int i, const Line& line, std::vector<int>* edges) const
    {
        const Shown& shown = _context.shown[size_t(_meeting.instance[i])];
        const bool isOther = isOtherSide(shown, crossing.triangle[i], (line.a + line.b) * 0.5);
        edges->clear();
        findOutline(shown, crossing.triangle[i], isOther, edges);
        return isOther;
    }

    Line _lineOf(const Crossing& crossing) const
    {
        Line line;
        const auto point = [&](int i) {
            const GfVec3d& p = _meeting.crossings->points[size_t(crossing.point[i])];
            return _meeting.isInMesh ? _context.shown[size_t(_meeting.instance[0])].instance->transform.Transform(p)
                                     : p;
        };
        line.a = point(0);
        line.b = point(1);
        line.group = _group;
        for (int i = 0; i < 2; ++i)
        {
            line.point[i] = crossing.point[i];
            line.faces.instance[i] = _meeting.instance[i];
            line.faces.triangle[i] = crossing.triangle[i];
        }
        line.visibleStyle = _visibleStyle;
        line.hiddenStyle = _hiddenStyle;
        line.instance = _meeting.instance[_owner];
        line.triangle = crossing.triangle[_owner];
        return line;
    }

    const Context& _context;
    const Meeting& _meeting;
    const int _group;
    int _owner;                       // of the two, the one the line is named after
    int _visibleStyle, _hiddenStyle;  // the visible one is -1 if a line is not wanted
    int _outlines[2];                 // the style of each one's outline
    bool _hasOutline[2];              // whether that is drawn, and no thinner than the line
};

// A line at the border of what a texture cuts out of an instance. Nothing if it lies along an edge that is a line in
// its own right, or that someone suppressed.
bool findCutLine(const Context& context, int instanceIndex, const CutLines::Piece& piece, int group, Line* line)
{
    const Shown& shown = context.shown[size_t(instanceIndex)];
    const Instance& instance = *shown.instance;
    if (piece.edge >= 0)
    {
        const Edge& edge = instance.mesh->edges()[size_t(piece.edge)];
        int front;
        LineType type;
        if ((edge.kinds & kEdgeSuppressed) || isLine(shown, edge, context.view, &front, &type))
            return false;
    }
    line->a = instance.transform.Transform(instance.cut->points[size_t(piece.point[0])]);
    line->b = instance.transform.Transform(instance.cut->points[size_t(piece.point[1])]);
    line->point[0] = piece.point[0];
    line->point[1] = piece.point[1];
    line->group = group;
    line->instance = instanceIndex;
    line->triangle = piece.triangle[0];
    line->faces = {{instanceIndex, instanceIndex}, {piece.triangle[0], piece.triangle[1]}};
    line->visibleStyle = context.styleOf(instanceIndex, kLineBorder, false);
    line->hiddenStyle = context.styleOf(instanceIndex, kLineBorder, true);
    return true;
}

// Marks the triangles from which findOutline() may get to an edge: the two at it, and those around them.
void markAround(const Mesh& mesh, int triangle, int steps, std::vector<char>* marks)
{
    char& mark = (*marks)[size_t(triangle)];
    if (mark >= steps)
        return;
    mark = char(steps);
    for (int i = 0; i < 3 && steps > 1; ++i)
        if (const int index = mesh.edgesOf(triangle)[i]; index >= 0 && isSmooth(mesh, mesh.edges()[size_t(index)]))
        {
            const Edge& edge = mesh.edges()[size_t(index)];
            markAround(mesh, edge.tri[edge.tri[0] == triangle ? 1 : 0], steps - 1, marks);
        }
}

// What the tasks for an instance or a meeting have found, in order.
struct Group
{
    std::vector<Segment> segments;
    std::vector<OutlinePiece> outlines;  // those with a segment
    // Of an instance with visible outlines: see markAround().
    std::vector<char> marks;
};

// Puts together what tasks have found for an instance.
void finishOutlines(const Context& context, const Found* found, size_t count, Group* group)
{
    // Next to a visible one there may be a gap to close, and drawn pieces of one edge may be one segment. Most
    // have neither.
    const auto isWork = [](const OutlinePiece& piece) {
        return piece.visible || (piece.hasSegment && piece.continues);
    };
    std::vector<OutlinePiece> all;
    std::vector<Segment> segments;
    const bool isAny = std::any_of(found, found + count, [&](const Found& of) {
        return std::any_of(of.outlines.begin(), of.outlines.end(), isWork);
    });
    for (size_t i = 0; i < count; ++i)
    {
        for (const OutlinePiece& piece : found[i].outlines)
            if (isAny)
            {
                all.push_back(piece);
                all.back().segment += segments.size();
            }
        segments.insert(segments.end(), found[i].segments.begin(), found[i].segments.end());
    }
    if (!isAny)
    {
        group->segments = std::move(segments);
        return;
    }
    const Mesh& mesh = *context.shown[size_t(all.front().group)].instance->mesh;
    const auto lineOf = [&](const OutlinePiece& piece) {
        Line line;
        findLine(context, piece.group, mesh.edges()[size_t(piece.edge)], &line);
        return line;
    };
    closeGaps(&all, [&](const OutlinePiece& piece) {
        const Line line = lineOf(piece);
        return Traced(context, line).isFolded(piece.from, piece.to);
    });
    // What has become visible may be behind something clear, as the pieces beside it.
    if (context.scene.hasClear() && !context.view.mirror)
        for (OutlinePiece& piece : all)
            if (piece.visible && piece.folded)
            {
                const Line line = lineOf(piece);
                const int level = Traced(context, line).levelIn(piece.from, piece.to);
                piece.visibleStyle = level == kLevelHidden ? line.hiddenStyle : styleAt(context, line, level);
            }
    // The ones that are visible now get a segment, in its place among the others. Those without one are done.
    size_t next = 0;
    bool isAfter = true;  // whether the piece before is still there
    for (OutlinePiece piece : all)
    {
        piece.continues = piece.continues && isAfter;
        isAfter = piece.visible || piece.hasSegment;
        if (!isAfter)
            continue;
        group->segments.insert(group->segments.end(), segments.begin() + ptrdiff_t(next),
                               segments.begin() + ptrdiff_t(piece.segment));
        next = piece.segment;
        if (piece.hasSegment)
        {
            group->segments.push_back(segments[next++]);
            if (piece.visible)
                group->segments.back().style = piece.visibleStyle;
        }
        else
        {
            const Line line = lineOf(piece);
            group->segments.push_back(Traced(context, line).segment(piece.from, piece.to, piece.visibleStyle));
        }
        piece.segment = group->segments.size() - 1;
        piece.hasSegment = true;
        group->outlines.push_back(piece);
        if (!piece.visible || mesh.normals().empty())
            continue;
        group->marks.resize(mesh.triangles().size());
        for (const int triangle : mesh.edges()[size_t(piece.edge)].tri)
            markAround(mesh, triangle, kMostBetween, &group->marks);
    }
    group->segments.insert(group->segments.end(), segments.begin() + ptrdiff_t(next), segments.end());
    mergePieces(group->outlines, &group->segments);
}

// Some edges of an instance.
struct EdgeRange
{
    int instance;
    size_t begin, end;
};

// The edges of each instance that are no lines, as they are outlines too short to draw: see
// Settings::outlineMinLength. In order.
std::vector<std::vector<int>> findShortOutlines(const Context& context, const std::vector<EdgeRange>& ranges)
{
    std::vector<std::vector<int>> result(context.shown.size());
    const double least = context.settings.outlineMinLength * context.styles.scale();
    if (!(least > 0.0))
        return result;
    struct Lines
    {
        std::vector<OutlineEdge> outlines;
        std::vector<int> others;  // the points of all other lines
    };
    std::vector<Lines> found(ranges.size());
    WorkParallelForN(
        ranges.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
            {
                const Shown& shown = context.shown[size_t(ranges[i].instance)];
                const Instance& instance = *shown.instance;
                for (size_t e = ranges[i].begin; e < ranges[i].end; ++e)
                {
                    const Edge& edge = instance.mesh->edges()[e];
                    Line line;
                    if (isInner(shown, edge) || !findLine(context, ranges[i].instance, edge, &line))
                        continue;
                    if (StyleTable::typeOf(line.visibleStyle) != kLineOutline)
                    {
                        if (isDrawn(context, line.visibleStyle) || isDrawn(context, line.hiddenStyle))
                            found[i].others.insert(found[i].others.end(), {edge.a, edge.b});
                        continue;
                    }
                    const Traced traced(context, line);
                    if (!traced.isSeen())
                        continue;
                    thread_local std::vector<std::pair<double, double>> there;
                    const bool isOpen = traced.pointAt(0, 0.0) < 0 || traced.pointAt(1, 1.0) < 0 ||
                                        (instance.cut && !findEdge(instance, line.point, line.faces.triangle, &there));
                    found[i].outlines.push_back({int(e), {edge.a, edge.b}, traced.lengthOf(0.0, 1.0), isOpen});
                }
            }
        },
        1);

    std::vector<Lines> all(context.shown.size());
    for (size_t i = 0; i < ranges.size(); ++i)
    {
        Lines& of = all[size_t(ranges[i].instance)];
        of.outlines.insert(of.outlines.end(), found[i].outlines.begin(), found[i].outlines.end());
        of.others.insert(of.others.end(), found[i].others.begin(), found[i].others.end());
    }
    WorkParallelForN(all.size(), [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i)
            if (!all[i].outlines.empty())
                result[i] = findSpecks(all[i].outlines, std::move(all[i].others), least);
    });
    return result;
}

// What covers visible outlines, in the order of the meetings.
void findCovers(const Context& context, const std::vector<Meeting>& meetings, const std::vector<Group>& groups,
                std::vector<Cover>* covers)
{
    std::vector<std::vector<Cover>> found(meetings.size());
    WorkParallelForN(meetings.size(), [&](size_t begin, size_t end) {
        for (size_t m = begin; m < end; ++m)
        {
            const std::vector<char>* isNear[2];
            for (int i = 0; i < 2; ++i)
            {
                const std::vector<char>& of = groups[size_t(meetings[m].instance[i])].marks;
                isNear[i] = of.empty() ? nullptr : &of;
            }
            if (!isNear[0] && !isNear[1])
                continue;
            const MeetingLine line(context, meetings[m], int(context.shown.size() + m));
            for (const Crossing& crossing : meetings[m].crossings->pieces)
                line.addCovers(crossing, isNear, &found[m]);
        }
    });
    for (const std::vector<Cover>& of : found)
        covers->insert(covers->end(), of.begin(), of.end());
}

// Whether an instance has no line in a mirror for sure: all of it is behind it, or beside its image.
bool isOutside(const Instance& instance, const View& view)
{
    if (!view.mirror)
        return false;
    const GfMatrix4d toClip = instance.transform * view.worldToClip;
    int outside = ~0;  // a bit for each plane that all corners are beyond
    for (size_t i = 0; i < 8; ++i)
    {
        const GfVec3d corner = instance.mesh->bounds().GetCorner(i);
        const GfVec4d p = homogeneous(corner) * toClip;
        int beyond = view.mirror->height(instance.transform.Transform(corner)) <= view.mirror->margin() ? 1 : 0;
        beyond |= p[2] < -p[3] ? 2 : 0;
        for (int axis = 0; axis < 2; ++axis)
            beyond |= (p[axis] < view.low[axis] * p[3] ? 4 << (2 * axis) : 0) |
                      (p[axis] > view.high[axis] * p[3] ? 8 << (2 * axis) : 0);
        outside &= beyond;
    }
    return outside != 0;
}

// What the camera sees, or what it sees in a mirror if the view is that of one.
bool findInView(const Scene& scene, const Settings& settings, const StyleTable& styles,
                const std::vector<int>& styleBases, const View& view, const Shadows* shadows, const View& direct,
                const Shadows* directShadows, const std::function<bool()>& cancelled, std::vector<Segment>* segments)
{
    struct Task
    {
        int group;  // an instance, one of the meetings that come after them, or the cut-outs of an instance after those
        size_t begin, end;
    };
    std::vector<Task> tasks, sideTasks;
    const std::vector<Instance>& instances = scene.instances();
    const std::vector<Meeting>& meetings = scene.meetings();
    std::vector<Shown> shown(instances.size());
    const auto addTasks = [](size_t group, size_t count, size_t most, std::vector<Task>* to) {
        for (size_t begin = 0; begin < count; begin += most)
            to->push_back({int(group), begin, std::min(begin + most, count)});
    };
    for (size_t i = 0; i < instances.size(); ++i)
    {
        const Mesh& mesh = *instances[i].mesh;
        const GfMatrix4d &toWorld = instances[i].transform, inverse = toWorld.GetInverse();
        const auto lengthOf = [&](int axis) { return toWorld.GetRow3(axis).GetLength(); };
        const GfVec3d scale(lengthOf(0), lengthOf(1), lengthOf(2));
        shown[i] = {&instances[i], inverse, inverse * GfMatrix4d().SetScale(scale), view.eye * inverse, {}};
        shown[i].sides.resize(mesh.triangles().size());
        shown[i].isOutside = isOutside(instances[i], view);
        if (shown[i].isOutside)
            continue;
        addTasks(i, mesh.triangles().size(), kTrianglesPerTask, &sideTasks);
        addTasks(i, mesh.edges().size(), kEdgesPerTask, &tasks);
    }
    for (size_t i = 0; i < meetings.size(); ++i)
        if (!shown[size_t(meetings[i].instance[0])].isOutside && !shown[size_t(meetings[i].instance[1])].isOutside)
            addTasks(instances.size() + i, meetings[i].crossings->pieces.size(), kEdgesPerTask, &tasks);
    const size_t firstCut = instances.size() + meetings.size();
    for (size_t i = 0; i < instances.size(); ++i)
        if (instances[i].cut && !shown[i].isOutside)
            addTasks(firstCut + i, instances[i].cut->pieces.size(), kEdgesPerTask, &tasks);
    if (cancelled())
        return false;
    // Each triangle is asked for by all of its edges, and more.
    WorkParallelForN(sideTasks.size(), [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i)
        {
            Shown& of = shown[size_t(sideTasks[i].group)];
            for (size_t t = sideTasks[i].begin; t < sideTasks[i].end; ++t)
                of.sides[t] = int8_t(facing(of, int(t), view));
        }
    });
    const Context context{scene, view, settings, styles, styleBases, shadows, shown, direct, directShadows};
    std::vector<EdgeRange> ranges;
    for (const Task& task : tasks)
        if (size_t(task.group) < instances.size())
            ranges.push_back({task.group, task.begin, task.end});
    const std::vector<std::vector<int>> shortOutlines = findShortOutlines(context, ranges);

    // Every thread takes the next task when it is done with one, as some take much longer than others. Only this
    // thread may ask whether to stop, and it does so before each of its own.
    std::vector<Found> found(tasks.size());
    std::atomic<size_t> next{0};
    std::atomic<bool> isStopped{false};
    const std::thread::id caller = std::this_thread::get_id();
    const auto work = [&](size_t, size_t) {
        for (size_t i = next++; i < tasks.size(); i = next++)
        {
            if (std::this_thread::get_id() == caller && cancelled())
                isStopped = true;
            if (isStopped)
                return;
            const Task& task = tasks[i];
            if (size_t(task.group) < instances.size())
            {
                const Shown& of = shown[size_t(task.group)];
                const std::vector<int>& leftOut = shortOutlines[size_t(task.group)];
                for (size_t e = task.begin; e < task.end; ++e)
                {
                    const Edge& edge = of.instance->mesh->edges()[e];
                    Line line;
                    if (isInner(of, edge) || std::binary_search(leftOut.begin(), leftOut.end(), int(e)) ||
                        !findLine(context, task.group, edge, &line))
                        continue;
                    thread_local std::vector<std::pair<double, double>> there;
                    // Who asked for a line there gets it.
                    if (of.instance->cut && !(edge.kinds & kEdgeForced) &&
                        !findEdge(*of.instance, line.point, line.faces.triangle, &there))
                        line.there = &there;
                    addEdge(context, line, &found[i]);
                }
                continue;
            }
            if (size_t(task.group) >= firstCut)
            {
                const int instance = int(size_t(task.group) - firstCut);
                const std::vector<CutLines::Piece>& pieces = instances[size_t(instance)].cut->pieces;
                for (size_t p = task.begin; p < task.end; ++p)
                    if (Line line; findCutLine(context, instance, pieces[p], task.group, &line))
                        addEdge(context, line, &found[i]);
                continue;
            }
            const Meeting& meeting = meetings[size_t(task.group) - instances.size()];
            const MeetingLine line(context, meeting, task.group);
            for (size_t c = task.begin; c < task.end; ++c)
                line.add(meeting.crossings->pieces[c], &found[i]);
        }
    };
    WorkParallelForN(WorkGetConcurrencyLimit(), work, 1);
    if (isStopped || cancelled())
        return false;

    std::vector<size_t> starts;  // the first task of each group, and the end
    for (size_t i = 0; i < tasks.size(); ++i)
        while (starts.size() <= size_t(tasks[i].group))
            starts.push_back(i);
    const size_t groupCount = firstCut + instances.size();
    starts.resize(groupCount + 1, tasks.size());
    std::vector<Group> groups(groupCount);
    WorkParallelForN(
        groups.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                finishOutlines(context, found.data() + starts[i], starts[i + 1] - starts[i], &groups[i]);
        },
        1);
    std::vector<Cover> covers;
    findCovers(context, meetings, groups, &covers);
    std::vector<OutlinePiece> outlines;
    for (const Group& group : groups)
    {
        for (OutlinePiece piece : group.outlines)
        {
            piece.segment += segments->size();
            outlines.push_back(piece);
        }
        segments->insert(segments->end(), group.segments.begin(), group.segments.end());
    }
    if (!covers.empty())
        coverOutlines(outlines, &covers, kFold * settings.curveTolerance, segments);
    if (!outlines.empty())
        segments->erase(std::remove_if(segments->begin(), segments->end(),
                                       [&](const Segment& segment) {
                                           return segment.style < 0 || !styles.draws(segment.style);
                                       }),
                        segments->end());
    return !cancelled();
}

}  // namespace

bool findSegments(const Scene& scene, const Frame& frame, const StyleTable& styles,
                  const std::vector<int>& styleBases, const std::function<bool()>& cancelled,
                  std::vector<Segment>* segments)
{
    segments->clear();
    const bool isClipped = frame.settings.hideOccluded && frame.settings.visibility == Visibility::kClip;
    const View direct(frame);
    std::unique_ptr<Shadows> directShadows;
    if (isClipped)
        directShadows = std::make_unique<Shadows>(scene, frame, kGuard);
    if (!findInView(scene, frame.settings, styles, styleBases, direct, directShadows.get(), direct,
                    directShadows.get(), cancelled, segments))
        return false;
    if (scene.mirrors().empty() || !styles.drawsReflections())
        return true;

    const int groups = int(2 * scene.instances().size() + scene.meetings().size());
    for (size_t i = 0; i < scene.mirrors().size(); ++i)
    {
        const Mirror& mirror = scene.mirrors()[i];
        const Frame reflected = mirror.reflect(frame);
        const View view(reflected, &mirror);
        std::unique_ptr<Shadows> shadows;
        if (isClipped)
            shadows = std::make_unique<Shadows>(scene, reflected, kGuard, &mirror);
        std::vector<Segment> found;
        if (!findInView(scene, frame.settings, styles, styleBases, view, shadows.get(), direct, directShadows.get(),
                        cancelled, &found))
            return false;
        // No line goes on into its own reflection, or into one in another mirror.
        for (Segment& segment : found)
            segment.group += int(i + 1) * groups;
        segments->insert(segments->end(), found.begin(), found.end());
    }
    return true;
}

}  // namespace usdcc_npr
