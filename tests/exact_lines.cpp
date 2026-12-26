#include "exact_lines.h"

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/base/work/loops.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/xformCache.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <utility>

PXR_NAMESPACE_USING_DIRECTIVE

namespace exact {

namespace {

// The product of two 64-bit integers, which is too long for one. Not every compiler has __int128.
struct Wide
{
    int64_t high;
    uint64_t low;
    bool operator<(const Wide& o) const { return high != o.high ? high < o.high : low < o.low; }
};

Wide multiply(int64_t a, int64_t b)
{
    // By halves of 32 bits: the upper ones have the sign.
    constexpr uint64_t kHalf = 0xffffffffu;
    const int64_t upperA = a >> 32, upperB = b >> 32;
    const uint64_t lowerA = uint64_t(a) & kHalf, lowerB = uint64_t(b) & kHalf;
    const uint64_t low = lowerA * lowerB;
    const int64_t first = upperA * int64_t(lowerB) + int64_t(low >> 32);
    const int64_t second = int64_t(lowerA) * upperB + int64_t(uint64_t(first) & kHalf);
    return {upperA * upperB + (first >> 32) + (second >> 32), (uint64_t(second) << 32) | (low & kHalf)};
}

// With coordinates below this, every product here fits its type: the parts of a normal are below
// 2^40, a side below 2^61, and the product of two differences of sides below 2^124.
constexpr int64_t kLargest = int64_t(1) << 18;
// How far off the grid a point may be, in steps of it: rounding, not another place.
constexpr double kSnap = 0.1;

struct Point
{
    int64_t x = 0, y = 0, z = 0;
    bool operator<(const Point& o) const { return x != o.x ? x < o.x : y != o.y ? y < o.y : z < o.z; }
    bool operator==(const Point& o) const { return x == o.x && y == o.y && z == o.z; }
};

Point operator-(const Point& a, const Point& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Point operator+(const Point& a, const Point& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Point cross(const Point& a, const Point& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
int64_t dot(const Point& a, const Point& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
int sign(int64_t v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

struct Eye
{
    bool parallel = false;
    Point p;  // where it is, or the direction to it
    // From a point towards it.
    Point from(const Point& a) const { return parallel ? p : p - a; }
};

struct Face
{
    std::vector<Point> points;
    Point normal;
};

struct Triangle
{
    // Half-spaces, positive inside: a point is hidden where it is strictly inside of the first,
    // which is behind the triangle, and not outside of the others, which go through the eye.
    Point normal[4], origin[4];
};

struct Candidate
{
    Point a, b;
};

// A part of the way along a line; the denominator is positive.
struct Part
{
    int64_t num, den;
    bool operator<(const Part& o) const { return multiply(num, o.den) < multiply(o.num, den); }
    double value() const { return double(num) / double(den); }
};

bool snap(const GfVec3d& p, const GfVec3d& center, double grid, Point* out)
{
    int64_t* const c[3] = {&out->x, &out->y, &out->z};
    for (int i = 0; i < 3; ++i)
    {
        const double v = (p[i] - center[i]) / grid;
        const double rounded = std::round(v);
        if (std::abs(v - rounded) > kSnap || std::abs(rounded) >= double(kLargest))
            return false;
        *c[i] = int64_t(rounded);
    }
    return true;
}

// The lines of one mesh: by the same rules as the renderer's, told apart exactly.
void addLines(const std::vector<Face>& faces, const Eye& eye, double cosCrease, std::vector<Candidate>* out)
{
    struct Side
    {
        const Face* face;
        bool forward;
    };
    std::map<std::pair<Point, Point>, std::vector<Side>> edges;
    for (const Face& face : faces)
        for (size_t i = 0; i < face.points.size(); ++i)
        {
            const Point& a = face.points[i];
            const Point& b = face.points[(i + 1) % face.points.size()];
            if (!(a == b))
                edges[a < b ? std::make_pair(a, b) : std::make_pair(b, a)].push_back({&face, a < b});
        }
    for (const auto& [ends, sides] : edges)
    {
        bool line = sides.size() != 2;
        if (!line)
        {
            const Point& n0 = sides[0].face->normal;
            const Point& n1 = sides[1].face->normal;
            const int turn = sides[0].forward == sides[1].forward ? -1 : 1;
            const Point toEye = eye.from(ends.first);
            // Edge-on is neither front nor back, or the answer would change with the winding. Such
            // a face has a contour on both sides, and they lie on each other in the picture.
            const int front0 = sign(dot(n0, toEye));
            const int front1 = sign(dot(n1, toEye)) * turn;
            const GfVec3d d0(double(n0.x), double(n0.y), double(n0.z)), d1(double(n1.x), double(n1.y), double(n1.z));
            line = front0 != front1 || turn * GfDot(d0.GetNormalized(), d1.GetNormalized()) < cosCrease;
        }
        if (line)
            out->push_back({ends.first, ends.second});
    }
}

bool addTriangle(const Point& a, const Point& b, const Point& c, const Eye& eye, std::vector<Triangle>* out)
{
    const Point normal = cross(b - a, c - a);
    const int side = sign(dot(normal, eye.from(a)));
    if (side == 0)
        return false;
    Triangle t;
    // The eye is on the positive side of a plane turned towards it; hidden is the other one.
    t.normal[0] = side > 0 ? Point{-normal.x, -normal.y, -normal.z} : normal;
    t.origin[0] = a;
    const Point* const v[3] = {&a, &b, &c};
    for (int i = 0; i < 3; ++i)
    {
        const Point& p = *v[i];
        const Point& q = *v[(i + 1) % 3];
        const Point& opposite = *v[(i + 2) % 3];
        Point n = cross(q - p, eye.from(p));
        if (dot(n, opposite - p) < 0)
            n = {-n.x, -n.y, -n.z};
        t.normal[i + 1] = n;
        t.origin[i + 1] = p;
    }
    out->push_back(t);
    return true;
}

// The part of a line that a triangle hides.
bool hides(const Triangle& t, const Candidate& line, Part* from, Part* to)
{
    *from = {0, 1};
    *to = {1, 1};
    for (int i = 0; i < 4; ++i)
    {
        const int64_t a = dot(t.normal[i], line.a - t.origin[i]);
        const int64_t b = dot(t.normal[i], line.b - t.origin[i]);
        if (a == 0 && b == 0)
        {
            if (i == 0)
                return false;  // in the triangle's plane
            continue;
        }
        if (a <= 0 && b <= 0)
            return false;
        if (a < 0)
        {
            const Part p{-a, b - a};
            if (*from < p)
                *from = p;
        }
        else if (b < 0)
        {
            const Part p{a, a - b};
            if (p < *to)
                *to = p;
        }
    }
    return *from < *to;
}

}  // namespace

Result visibleLines(const UsdStageRefPtr& stage, const UsdGeomCamera& camera, double creaseAngle)
{
    Result result;
    const double grid = VtDictionaryGet<double>(stage->GetRootLayer()->GetCustomLayerData(), "corpus:grid",
                                                VtDefault = 0.0);
    if (grid <= 0.0)
    {
        result.error = "the scene has no corpus:grid";
        return result;
    }

    // World points of every face, about a place on the grid near the scene.
    struct Source
    {
        SdfPath path;
        VtVec3fArray points;
        VtIntArray counts, indices;
        GfMatrix4d transform;
    };
    std::vector<Source> sources;
    GfRange3d range;
    UsdGeomXformCache transforms;
    for (const UsdPrim& prim : UsdPrimRange(stage->GetPseudoRoot(), UsdTraverseInstanceProxies()))
    {
        const UsdGeomMesh mesh(prim);
        if (!mesh)
            continue;
        Source source;
        source.path = prim.GetPath();
        mesh.GetPointsAttr().Get(&source.points);
        mesh.GetFaceVertexCountsAttr().Get(&source.counts);
        mesh.GetFaceVertexIndicesAttr().Get(&source.indices);
        source.transform = transforms.GetLocalToWorldTransform(prim);
        for (const GfVec3f& p : source.points)
            range.UnionWith(source.transform.Transform(GfVec3d(p)));
        sources.push_back(std::move(source));
    }
    if (range.IsEmpty())
    {
        result.error = "the scene has no meshes";
        return result;
    }
    GfVec3d center = range.GetMidpoint();
    for (int i = 0; i < 3; ++i)
        center[i] = std::round(center[i]);

    Eye eye;
    GfVec3i towards;
    const UsdAttribute direction = camera.GetPrim().GetAttribute(TfToken("corpus:towards"));
    const GfMatrix4d cameraToWorld = transforms.GetLocalToWorldTransform(camera.GetPrim());
    if (direction && direction.Get(&towards))
    {
        // The camera's own matrix can only come near a direction such as (1, 1, 1).
        eye.parallel = true;
        eye.p = {towards[0], towards[1], towards[2]};
        const GfVec3d z = cameraToWorld.TransformDir(GfVec3d(0, 0, 1)).GetNormalized();
        if ((z - GfVec3d(towards).GetNormalized()).GetLength() > 1e-9)
            result.error = "the camera does not look along corpus:towards";
    }
    else if (!snap(cameraToWorld.ExtractTranslation(), center, grid, &eye.p))
        result.error = "the camera is not on the grid, or too far away";
    if (!result.error.empty())
        return result;

    std::vector<Candidate> lines;
    std::vector<Triangle> triangles;
    const double cosCrease = std::cos(creaseAngle * M_PI / 180.0);
    for (const Source& source : sources)
    {
        std::vector<Point> points(source.points.size());
        for (size_t i = 0; i < points.size(); ++i)
            if (!snap(source.transform.Transform(GfVec3d(source.points.cdata()[i])), center, grid, &points[i]))
            {
                result.error = TfStringPrintf("point %zu of %s is not on the grid", i, source.path.GetText());
                return result;
            }
        std::vector<Face> faces;
        size_t next = 0;
        for (const int count : source.counts)
        {
            Face face;
            for (int i = 0; i < count; ++i)
                face.points.push_back(points[size_t(source.indices.cdata()[next++])]);
            for (size_t i = 1; i + 1 < face.points.size(); ++i)
                face.normal = face.normal + cross(face.points[i] - face.points[0], face.points[i + 1] - face.points[0]);
            for (size_t i = 0; i < face.points.size(); ++i)
            {
                const Point& a = face.points[i];
                const Point& b = face.points[(i + 1) % face.points.size()];
                const Point& c = face.points[(i + 2) % face.points.size()];
                // Flat, and turning one way all around.
                if (dot(face.normal, a - face.points[0]) != 0 ||
                    cross(b - a, c - b).x * (face.normal.x > 0 ? 1 : face.normal.x < 0 ? -1 : 0) < 0 ||
                    cross(b - a, c - b).y * (face.normal.y > 0 ? 1 : face.normal.y < 0 ? -1 : 0) < 0 ||
                    cross(b - a, c - b).z * (face.normal.z > 0 ? 1 : face.normal.z < 0 ? -1 : 0) < 0)
                {
                    result.error = "a face of " + source.path.GetString() + " is not flat and convex";
                    return result;
                }
            }
            for (size_t i = 1; i + 1 < face.points.size(); ++i)
                addTriangle(face.points[0], face.points[i], face.points[i + 1], eye, &triangles);
            faces.push_back(std::move(face));
        }
        addLines(faces, eye, cosCrease, &lines);
    }
    result.triangles = triangles.size();

    std::vector<std::vector<Line>> visible(lines.size());
    const auto place = [&](const Candidate& line, double t) {
        const GfVec3d a(double(line.a.x), double(line.a.y), double(line.a.z));
        const GfVec3d b(double(line.b.x), double(line.b.y), double(line.b.z));
        return center + (a + (b - a) * t) * grid;
    };
    WorkParallelForN(lines.size(), [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i)
        {
            std::vector<std::pair<Part, Part>> hidden;
            Part from, to;
            for (const Triangle& triangle : triangles)
                if (hides(triangle, lines[i], &from, &to))
                    hidden.push_back({from, to});
            std::sort(hidden.begin(), hidden.end(),
                      [](const auto& x, const auto& y) { return x.first < y.first; });
            // Two parts that share only an end leave nothing between them.
            Part reached{0, 1};
            for (const auto& part : hidden)
            {
                if (reached < part.first)
                    visible[i].push_back({place(lines[i], reached.value()), place(lines[i], part.first.value())});
                if (reached < part.second)
                    reached = part.second;
            }
            if (reached < Part{1, 1})
                visible[i].push_back({place(lines[i], reached.value()), place(lines[i], 1.0)});
        }
    });
    for (size_t i = 0; i < lines.size(); ++i)
    {
        result.all.push_back({place(lines[i], 0.0), place(lines[i], 1.0)});
        result.visible.insert(result.visible.end(), visible[i].begin(), visible[i].end());
    }
    return result;
}

}  // namespace exact
