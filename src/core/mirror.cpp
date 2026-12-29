#include "core/mirror.h"

#include "core/scene.h"
#include "core/surface.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <numeric>

using namespace pxr;

namespace usdcc_npr {

namespace {

// How many times the rounding of two things may be between them, if they still are in one plane.
constexpr double kInPlane = 4.0;
// And how many times the rounding of a mirror things are above it. More than twice the one above, so no ray that ends
// there meets the mirror itself.
constexpr double kAbove = 32.0;
// The cosine of the angle between normals that are far from the same. The points decide the rest.
constexpr double kSimilar = 0.99;
// The most planes to look at. With more there is no mirror worth looking at among the rest.
constexpr size_t kMostPlanes = 256;
// What a plane has of the area of all that mirrors of a mesh, at least.
constexpr double kLeastArea = 0.01;
// Pixels around a mirror to the place where lines are cut off, which must not show.
constexpr double kAround = 2.0;
// How far from what is in a plane something else may be to come next, as a multiple of the size of that.
constexpr double kClose = 4.0;
// The sine of the angle to the plane below which parallel rays see nothing of a mirror.
constexpr double kEdgeOn = 1e-6;

// Something flat to put into planes.
struct Piece
{
    GfVec3d normal;
    double area, rounding;
    std::vector<GfVec3d> corners;
};

struct Plane
{
    GfVec3d normal{0.0};
    double offset = 0.0;

    double distance(const GfVec3d& p) const { return std::abs(GfDot(normal, p) - offset); }
};

GfVec3d middleOf(const std::vector<GfVec3d>& points)
{
    return std::accumulate(points.begin(), points.end(), GfVec3d(0.0)) / double(points.size());
}

template <class Points>
const GfVec3d& furthestFrom(const Points& points, const std::function<double(const GfVec3d&)>& distance)
{
    return *std::max_element(points.begin(), points.end(),
                             [&](const GfVec3d& a, const GfVec3d& b) { return distance(a) < distance(b); });
}

// Halfway between the points on both sides of it.
double offsetOf(const GfVec3d& normal, const std::vector<GfVec3d>& points)
{
    double low = HUGE_VAL, high = -HUGE_VAL;
    for (const GfVec3d& p : points)
    {
        low = std::min(low, GfDot(normal, p));
        high = std::max(high, GfDot(normal, p));
    }
    return 0.5 * (low + high);
}

// A plane through points that are as far apart as possible, which rounding tilts least.
Plane planeThrough(const std::vector<GfVec3d>& points, const GfVec3d& normal)
{
    const GfVec3d middle = middleOf(points);
    const GfVec3d a = furthestFrom(points, [&](const GfVec3d& p) { return (p - middle).GetLengthSq(); });
    const GfVec3d b = furthestFrom(points, [&](const GfVec3d& p) { return (p - a).GetLengthSq(); });
    const GfVec3d c = furthestFrom(points, [&](const GfVec3d& p) { return GfCross(p - a, b - a).GetLengthSq(); });
    Plane plane;
    plane.normal = GfCross(b - a, c - a);
    if (plane.normal.Normalize() == 0.0 || std::abs(GfDot(plane.normal, normal)) < kSimilar)
        plane.normal = normal;
    else if (GfDot(plane.normal, normal) < 0.0)
        plane.normal = -plane.normal;
    plane.offset = offsetOf(plane.normal, points);
    return plane;
}

// What is known of a plane by the points that are in it: the further away from them, the less. Something long and thin
// says little of what is beside it, and a lot of what is beyond its ends.
struct Known
{
    Plane plane;
    GfVec3d middle, axes[2];
    double reach[2] = {0.0, 0.0};
    double rounding;

    Known(const std::vector<GfVec3d>& points, const GfVec3d& normal, double roundingOfPoints)
        : plane(planeThrough(points, normal)), middle(middleOf(points)), rounding(roundingOfPoints)
    {
        const GfVec3d a = furthestFrom(points, [&](const GfVec3d& p) { return (p - middle).GetLengthSq(); });
        const GfVec3d b = furthestFrom(points, [&](const GfVec3d& p) { return (p - a).GetLengthSq(); });
        axes[0] = (b - a).GetNormalized();
        axes[1] = GfCross(plane.normal, axes[0]);
        for (const GfVec3d& p : points)
            for (int i = 0; i < 2; ++i)
                reach[i] = std::max(reach[i], std::abs(GfDot(p - middle, axes[i])));
    }

    // How far beyond the points another one is, as a multiple of their reach.
    double beyond(const GfVec3d& p) const
    {
        const GfVec3d way = p - middle;
        return std::abs(GfDot(way, axes[0])) / std::max(reach[0], 1e-300) +
               std::abs(GfDot(way, axes[1])) / std::max(reach[1], 1e-300);
    }
    bool holds(const GfVec3d& p, double roundingOfPoint) const
    {
        return plane.distance(p) <= kInPlane * (rounding + roundingOfPoint) * (1.0 + beyond(p));
    }
};

struct PlaneGroup
{
    Plane plane;
    double area = 0.0, rounding = 0.0;
    std::vector<size_t> pieces;
};

// `anySide`: whether pieces that face opposite ways go together. `steps`: see findFlats.
std::vector<PlaneGroup> groupPieces(const std::vector<Piece>& pieces, bool anySide, size_t* steps = nullptr)
{
    std::vector<size_t> left;
    for (size_t i = 0; i < pieces.size(); ++i)
        if (!pieces[i].corners.empty())
            left.push_back(i);
    std::stable_sort(left.begin(), left.end(), [&](size_t a, size_t b) { return pieces[a].area > pieces[b].area; });

    std::vector<PlaneGroup> result;
    std::vector<double> beyond;  // of each that is left, how far it is from what is known, or below 0 if not in the plane
    for (size_t count = 0; count < kMostPlanes && !left.empty(); ++count)
    {
        // The largest one, then what is close to it, then what is close to all of these. A plane is known well
        // enough then to tell whether something far away is in it.
        const size_t first = left.front();
        left.erase(left.begin());
        PlaneGroup group;
        group.pieces = {first};
        group.rounding = pieces[first].rounding;
        std::vector<GfVec3d> corners = pieces[first].corners;
        while (!left.empty())
        {
            const Known known(corners, pieces[first].normal, group.rounding);
            beyond.assign(left.size(), -1.0);
            if (steps)
                *steps += left.size();
            WorkParallelForN(
                left.size(),
                [&](size_t begin, size_t end) {
                    for (size_t i = begin; i < end; ++i)
                    {
                        const Piece& piece = pieces[left[i]];
                        const double cosine = GfDot(piece.normal, known.plane.normal);
                        if ((anySide ? std::abs(cosine) : cosine) < kSimilar ||
                            !std::all_of(piece.corners.begin(), piece.corners.end(),
                                         [&](const GfVec3d& p) { return known.holds(p, piece.rounding); }))
                            continue;
                        for (const GfVec3d& p : piece.corners)
                            beyond[i] = std::max(beyond[i], known.beyond(p));
                    }
                },
                4096);
            double nearest = HUGE_VAL;
            for (const double distance : beyond)
                if (distance >= 0.0)
                    nearest = std::min(nearest, distance);
            if (nearest == HUGE_VAL)
                break;
            const double most = std::max(kClose, 2.0 * nearest);
            size_t kept = 0;
            for (size_t i = 0; i < left.size(); ++i)
            {
                if (beyond[i] < 0.0 || beyond[i] > most)
                {
                    left[kept++] = left[i];
                    continue;
                }
                const Piece& piece = pieces[left[i]];
                group.pieces.push_back(left[i]);
                group.rounding = std::max(group.rounding, piece.rounding);
                corners.insert(corners.end(), piece.corners.begin(), piece.corners.end());
            }
            left.resize(kept);
        }

        const auto fits = [&](size_t i) {
            return std::all_of(pieces[i].corners.begin(), pieces[i].corners.end(), [&](const GfVec3d& p) {
                return group.plane.distance(p) <= kInPlane * (pieces[i].rounding + group.rounding);
            });
        };
        group.plane = planeThrough(corners, pieces[first].normal);
        // One that is not quite in the plane may have tilted it.
        if (!fits(first))
            group.plane = planeThrough(pieces[first].corners, pieces[first].normal);
        const auto end = std::stable_partition(group.pieces.begin(), group.pieces.end(), fits);
        if (end != group.pieces.end())
        {
            // The first one is done in any case, also if it is not as flat as it should be.
            std::copy_if(end, group.pieces.end(), std::back_inserter(left), [&](size_t i) { return i != first; });
            if (steps)
                *steps += left.size();
            std::stable_sort(left.begin(), left.end(), [&](size_t a, size_t b) {
                return pieces[a].area != pieces[b].area ? pieces[a].area > pieces[b].area : a < b;
            });
            group.pieces.erase(end, group.pieces.end());
        }
        for (const size_t i : group.pieces)
            group.area += pieces[i].area;
        if (!group.pieces.empty())
            result.push_back(std::move(group));
    }
    std::stable_sort(result.begin(), result.end(),
                     [](const PlaneGroup& a, const PlaneGroup& b) { return a.area > b.area; });
    return result;
}

void findAxes(const GfVec3d& normal, GfVec3d axes[2])
{
    int least = 0;
    for (int i = 1; i < 3; ++i)
        if (std::abs(normal[i]) < std::abs(normal[least]))
            least = i;
    axes[0] = GfCross(normal, GfVec3d::Axis(size_t(least))).GetNormalized();
    axes[1] = GfCross(normal, axes[0]);
}

double turn(const GfVec2d& a, const GfVec2d& b, const GfVec2d& c)
{
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
}

// The corners of the smallest convex shape around points in a plane.
std::vector<GfVec3f> hullOf(const std::vector<GfVec3d>& points, const GfVec3d& normal)
{
    GfVec3d axes[2];
    findAxes(normal, axes);
    std::vector<std::pair<GfVec2d, size_t>> flat;
    for (size_t i = 0; i < points.size(); ++i)
        flat.push_back({GfVec2d(GfDot(axes[0], points[i]), GfDot(axes[1], points[i])), i});
    const auto isLess = [](const std::pair<GfVec2d, size_t>& a, const std::pair<GfVec2d, size_t>& b) {
        return a.first[0] != b.first[0] ? a.first[0] < b.first[0] : a.first[1] < b.first[1];
    };
    std::sort(flat.begin(), flat.end(), isLess);
    std::vector<size_t> hull;
    const auto walk = [&](size_t from, size_t to, int step) {
        const size_t start = hull.size();
        for (size_t i = from;; i = size_t(ptrdiff_t(i) + step))
        {
            while (hull.size() >= start + 2 &&
                   turn(flat[hull[hull.size() - 2]].first, flat[hull.back()].first, flat[i].first) <= 0.0)
                hull.pop_back();
            hull.push_back(i);
            if (i == to)
                break;
        }
        hull.pop_back();  // the other side starts there
    };
    if (flat.size() < 3)
        return {};
    walk(0, flat.size() - 1, 1);
    walk(flat.size() - 1, 0, -1);
    std::vector<GfVec3f> corners;
    for (const size_t i : hull)
        corners.push_back(GfVec3f(points[flat[i].second]));
    return corners;
}

// The parts of a mesh of triangles that lie in one plane each.
std::vector<Flat> flatsOf(const Mesh& mesh, const std::function<bool(int)>& isWanted, size_t* steps)
{
    const std::vector<GfVec3i>& triangles = mesh.triangles();
    const double rounding = roundingOf(mesh, GfMatrix4d(1.0));
    std::vector<double> areas(triangles.size(), 0.0);
    std::vector<size_t> order;
    double total = 0.0;
    const auto point = [&](size_t t, int i) { return GfVec3d(mesh.points()[size_t(triangles[t][i])]); };
    for (size_t t = 0; t < triangles.size(); ++t)
    {
        if (!isWanted(mesh.triangleFaces()[t]))
            continue;
        areas[t] = 0.5 * GfCross(point(t, 1) - point(t, 0), point(t, 2) - point(t, 0)).GetLength();
        total += areas[t];
        order.push_back(t);
    }
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return areas[a] > areas[b]; });
    std::vector<GfVec3i> neighbors(triangles.size(), GfVec3i(-1));
    const auto connect = [&](int from, int to) {
        GfVec3i& of = neighbors[size_t(from)];
        for (int i = 0; i < 3; ++i)
            if (of[i] < 0)
            {
                of[i] = to;
                return;
            }
    };
    for (const Edge& edge : mesh.edges())
        if (edge.tri[0] >= 0 && edge.tri[1] >= 0)
        {
            connect(edge.tri[0], edge.tri[1]);
            connect(edge.tri[1], edge.tri[0]);
        }

    // Pieces of triangles next to each other.
    std::vector<Piece> pieces;
    std::vector<char> taken(triangles.size(), 0);
    for (const size_t first : order)
    {
        if (taken[first])
            continue;
        Piece piece = {mesh.triangleNormals()[first], areas[first], rounding,
                       {point(first, 0), point(first, 1), point(first, 2)}};
        const Known seed(piece.corners, piece.normal, rounding);
        piece.area = 0.0;
        std::vector<int> corners;
        std::vector<size_t> open = {first};
        taken[first] = 1;
        while (!open.empty())
        {
            const size_t t = open.back();
            open.pop_back();
            piece.area += areas[t];
            corners.insert(corners.end(), triangles[t].data(), triangles[t].data() + 3);
            for (int i = 0; i < 3; ++i)
            {
                const int next = neighbors[t][i];
                if (next < 0 || taken[size_t(next)] || areas[size_t(next)] == 0.0 ||
                    GfDot(mesh.triangleNormals()[size_t(next)], piece.normal) < kSimilar ||
                    !seed.holds(point(size_t(next), 0), rounding) || !seed.holds(point(size_t(next), 1), rounding) ||
                    !seed.holds(point(size_t(next), 2), rounding))
                    continue;
                taken[size_t(next)] = 1;
                open.push_back(size_t(next));
            }
        }
        std::sort(corners.begin(), corners.end());
        corners.erase(std::unique(corners.begin(), corners.end()), corners.end());
        piece.corners.clear();
        for (const int corner : corners)
            piece.corners.push_back(GfVec3d(mesh.points()[size_t(corner)]));
        pieces.push_back(std::move(piece));
    }

    std::vector<Flat> flats;
    for (const PlaneGroup& group : groupPieces(pieces, false, steps))
    {
        if (group.area < kLeastArea * total)
            break;
        std::vector<GfVec3d> corners;
        for (const size_t i : group.pieces)
            corners.insert(corners.end(), pieces[i].corners.begin(), pieces[i].corners.end());
        Flat flat = {group.plane.normal, group.area, hullOf(corners, group.plane.normal)};
        if (flat.corners.size() >= 3)
            flats.push_back(std::move(flat));
    }
    return flats;
}

// Keeps the part of a convex shape where a value that goes evenly along its sides is above 0.
template <class Value>
void cutShape(std::vector<GfVec4d>* shape, const Value& value)
{
    std::vector<GfVec4d> kept;
    for (size_t i = 0; i < shape->size(); ++i)
    {
        const GfVec4d &a = (*shape)[i], &b = (*shape)[(i + 1) % shape->size()];
        const double atA = value(a), atB = value(b);
        if (atA > 0.0)
            kept.push_back(a);
        if ((atA > 0.0) != (atB > 0.0))
            kept.push_back(a + (b - a) * (atA / (atA - atB)));
    }
    *shape = std::move(kept);
}

}  // namespace

std::vector<Flat> findFlats(const Mesh& mesh, const std::function<bool(int face)>& isWanted, size_t* steps)
{
    if (!mesh.surface())
        return flatsOf(mesh, isWanted, steps);
    Mesh faces;
    faces.build(mesh.surface()->flatFaces());
    return flatsOf(faces, isWanted, steps);
}

MirrorPart placeFlat(const Flat& flat, int instance, const GfMatrix4d& transform, double rounding, bool isDoubleSided)
{
    // A normal is a plane, so it goes the other way.
    GfVec3d normal = transform.GetInverse().GetTranspose().TransformDir(flat.normal);
    const double length = normal.Normalize();
    MirrorPart part = {instance, normal, flat.area * std::abs(transform.GetDeterminant3()) * length, rounding,
                       isDoubleSided, {}};
    for (const GfVec3f& corner : flat.corners)
        part.corners.push_back(transform.Transform(GfVec3d(corner)));
    return part;
}

std::vector<MirrorPlane> findPlanes(const std::vector<MirrorPart>& parts)
{
    std::vector<Piece> pieces;
    for (const MirrorPart& part : parts)
        pieces.push_back({part.normal, part.area, part.rounding,
                          // One that is placed without a size has no plane.
                          part.area > 0.0 ? part.corners : std::vector<GfVec3d>()});
    std::vector<MirrorPlane> planes;
    for (PlaneGroup& group : groupPieces(pieces, true))
        planes.push_back(
            {group.plane.normal, group.plane.offset, group.area, group.rounding, std::move(group.pieces)});
    return planes;
}

bool Mirror::look(const MirrorPlane& plane, const std::vector<MirrorPart>& parts, const Frame& frame, double guard)
{
    const GfMatrix4d viewToWorld = frame.view.GetInverse(), worldToClip = frame.view * frame.projection;
    const bool parallel = frame.projection[3][3] != 0.0;
    const GfVec3d eye = viewToWorld.GetRow3(parallel ? 2 : 3);
    _normal = plane.normal;
    _offset = plane.offset;
    _rounding = plane.rounding;
    _margin = kAbove * plane.rounding;
    double toEye = parallel ? GfDot(_normal, eye) : height(eye);
    if (toEye < 0.0)
    {
        _normal = -_normal;
        _offset = -_offset;
        toEye = -toEye;
    }
    if (toEye <= (parallel ? kEdgeOn : 4.0 * _margin))
        return false;

    _instances.clear();
    _low = GfVec2d(HUGE_VAL);
    _high = GfVec2d(-HUGE_VAL);
    _nearest = HUGE_VAL;
    for (const size_t i : plane.parts)
    {
        const MirrorPart& part = parts[i];
        if (!part.isDoubleSided && GfDot(part.normal, _normal) < 0.0)
            continue;
        std::vector<GfVec4d> shape;
        for (const GfVec3d& p : part.corners)
            shape.push_back(GfVec4d(p[0], p[1], p[2], 1.0) * worldToClip);
        cutShape(&shape, [](const GfVec4d& p) { return p[3] + p[2]; });
        cutShape(&shape, [](const GfVec4d& p) { return p[3] - p[2]; });
        for (int axis = 0; axis < 2; ++axis)
        {
            cutShape(&shape, [&](const GfVec4d& p) { return guard * p[3] + p[axis]; });
            cutShape(&shape, [&](const GfVec4d& p) { return guard * p[3] - p[axis]; });
        }
        if (shape.empty())
            continue;
        _instances.push_back(part.instance);
        for (const GfVec4d& p : shape)
        {
            for (int axis = 0; axis < 2; ++axis)
            {
                _low[axis] = std::min(_low[axis], p[axis] / p[3]);
                _high[axis] = std::max(_high[axis], p[axis] / p[3]);
            }
            _nearest = std::min(_nearest, p[3]);
        }
    }
    if (_instances.empty())
        return false;
    std::sort(_instances.begin(), _instances.end());
    _instances.erase(std::unique(_instances.begin(), _instances.end()), _instances.end());
    const GfVec2d around(2.0 * kAround / frame.window.GetWidth(), 2.0 * kAround / frame.window.GetHeight());
    for (int axis = 0; axis < 2; ++axis)
    {
        _low[axis] = std::max(_low[axis] - around[axis], -guard);
        _high[axis] = std::min(_high[axis] + around[axis], guard);
    }

    GfMatrix4d mirrored(1.0);
    for (int row = 0; row < 3; ++row)
    {
        for (int column = 0; column < 3; ++column)
            mirrored[row][column] -= 2.0 * _normal[row] * _normal[column];
        mirrored[3][row] = 2.0 * _offset * _normal[row];
    }
    _view = mirrored * frame.view;
    _origin = parts[plane.parts.front()].corners.front();
    findAxes(_normal, _axes);
    return true;
}

Frame Mirror::reflect(const Frame& frame) const
{
    Frame reflected = frame;
    reflected.view = _view;
    return reflected;
}

GfVec2d Mirror::_flatten(const GfVec3d& p) const
{
    return GfVec2d(GfDot(p - _origin, _axes[0]), GfDot(p - _origin, _axes[1]));
}

bool Mirror::addTriangles(const std::vector<Instance>& instances,
                          const std::function<bool(const Instance&, int face)>& isWanted)
{
    _triangles.clear();
    _faces.clear();
    std::vector<Box> boxes;
    for (const int i : _instances)
    {
        const Instance& instance = instances[size_t(i)];
        const Mesh& mesh = *instance.mesh;
        const double most = kInPlane * (instance.rounding + _rounding);
        const GfMatrix4d toMesh = instance.transform.GetInverse();
        for (size_t t = 0; t < mesh.triangles().size(); ++t)
        {
            const GfVec3i& v = mesh.triangles()[t];
            std::array<GfVec3d, 3> p;
            bool isIn = true;
            for (int k = 0; k < 3 && isIn; ++k)
            {
                p[size_t(k)] = instance.transform.Transform(GfVec3d(mesh.points()[size_t(v[k])]));
                isIn = std::abs(height(p[size_t(k)])) <= most;
            }
            if (!isIn || !isWanted(instance, mesh.triangleFaces()[t]) ||
                (!mesh.placement.mirror.isDoubleSided &&
                 GfDot(toMesh.GetTranspose().TransformDir(mesh.triangleNormals()[t]), _normal) <= 0.0))
                continue;
            Triangle triangle;
            for (int k = 0; k < 3; ++k)
                triangle.corner[k] = _flatten(p[size_t(k)]);
            const double area = turn(triangle.corner[0], triangle.corner[1], triangle.corner[2]);
            if (area == 0.0)
                continue;
            if (area < 0.0)
                std::swap(triangle.corner[1], triangle.corner[2]);
            triangle.low = triangle.high = triangle.corner[0];
            for (const GfVec2d& c : triangle.corner)
                for (int axis = 0; axis < 2; ++axis)
                {
                    triangle.low[axis] = std::min(triangle.low[axis], c[axis]);
                    triangle.high[axis] = std::max(triangle.high[axis], c[axis]);
                }
            // Two that only touch by rounding leave no gap.
            Box box;
            for (int axis = 0; axis < 2; ++axis)
            {
                triangle.low[axis] -= _margin;
                triangle.high[axis] += _margin;
                box.low[axis] = std::nextafter(float(triangle.low[axis]), -INFINITY);
                box.high[axis] = std::nextafter(float(triangle.high[axis]), INFINITY);
            }
            box.low[2] = box.high[2] = 0.0f;
            boxes.push_back(box);
            _triangles.push_back(triangle);
            _faces.push_back({i, int(t)});
        }
    }
    _tree.build(boxes);
    return !_triangles.empty();
}

GfVec3d Mirror::trace(const GfVec3d& p, const GfVec4d& eye, double wanted) const
{
    const GfVec3d to(eye[0], eye[1], eye[2]);
    const GfVec3d way = eye[3] == 0.0 ? to : to - p;
    return p + way * ((wanted - height(p)) / GfDot(_normal, way));
}

template <class Use>
bool Mirror::_visit(const GfVec2d& low, const GfVec2d& high, const Use& use) const
{
    if (_tree.empty())
        return false;
    // A tree of so many boxes is never as deep.
    std::array<BoxTree::Node, 64> open;
    size_t count = 0;
    open[count++] = _tree.root();
    while (count > 0)
    {
        const BoxTree::Node node = open[--count];
        const Box& box = _tree.box(node);
        if (double(box.low[0]) > high[0] || double(box.high[0]) < low[0] || double(box.low[1]) > high[1] ||
            double(box.high[1]) < low[1])
            continue;
        if (!node.isLeaf())
        {
            open[count++] = _tree.second(node);
            open[count++] = _tree.first(node);
            continue;
        }
        for (size_t i = node.begin; i < node.end; ++i)
            if (use(int(_tree.order()[i])))
                return true;
    }
    return false;
}

bool Mirror::_isWithin(const Triangle& triangle, const GfVec2d& p) const
{
    if (p[0] < triangle.low[0] || p[0] > triangle.high[0] || p[1] < triangle.low[1] || p[1] > triangle.high[1])
        return false;
    for (int i = 0; i < 3; ++i)
    {
        const GfVec2d &a = triangle.corner[i], &b = triangle.corner[(i + 1) % 3];
        if (turn(a, b, p) < -_margin * (b - a).GetLength())
            return false;
    }
    return true;
}

int Mirror::find(const GfVec3d& p) const
{
    const GfVec2d flat = _flatten(p);
    int found = -1;
    _visit(flat, flat, [&](int i) {
        if (!_isWithin(_triangles[size_t(i)], flat))
            return false;
        found = i;
        return true;
    });
    return found;
}

void Mirror::cover(const GfVec3d& a, const GfVec3d& b, std::vector<std::pair<double, double>>* parts) const
{
    parts->clear();
    const GfVec2d from = _flatten(a), to = _flatten(b);
    const GfVec2d low(std::min(from[0], to[0]), std::min(from[1], to[1]));
    const GfVec2d high(std::max(from[0], to[0]), std::max(from[1], to[1]));
    _visit(low, high, [&](int i) {
        const Triangle& triangle = _triangles[size_t(i)];
        double begin = 0.0, end = 1.0;
        // Keeps where a value that goes evenly from `atA` to `atB` is above 0.
        const auto cut = [&](double atA, double atB) {
            if (atA < 0.0 && atB < 0.0)
                end = -1.0;
            else if (atA < 0.0)
                begin = std::max(begin, atA / (atA - atB));
            else if (atB < 0.0)
                end = std::min(end, atA / (atA - atB));
        };
        for (int k = 0; k < 3; ++k)
        {
            const GfVec2d &p = triangle.corner[k], &q = triangle.corner[(k + 1) % 3];
            const double margin = _margin * (q - p).GetLength();
            cut(turn(p, q, from) + margin, turn(p, q, to) + margin);
        }
        for (int axis = 0; axis < 2; ++axis)
        {
            cut(from[axis] - triangle.low[axis], to[axis] - triangle.low[axis]);
            cut(triangle.high[axis] - from[axis], triangle.high[axis] - to[axis]);
        }
        if (begin < end)
            parts->push_back({begin, end});
        return false;
    });
    std::sort(parts->begin(), parts->end());
    size_t count = 0;
    for (const auto& part : *parts)
    {
        if (count > 0 && part.first <= (*parts)[count - 1].second)
            (*parts)[count - 1].second = std::max((*parts)[count - 1].second, part.second);
        else
            (*parts)[count++] = part;
    }
    parts->resize(count);
}

}  // namespace usdcc_npr
