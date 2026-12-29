#include "core/intersection.h"

#include "core/scene.h"

#include <pxr/base/gf/range3d.h>
#include <pxr/base/tf/hash.h>
#include <pxr/base/work/loops.h>
#include <pxr/base/work/sort.h>

#include <algorithm>
#include <cmath>
#include <tuple>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Triangles of two nodes that one task compares, and tasks between two looks at `cancelled`.
constexpr size_t kTrianglesPerTask = 4096;
constexpr size_t kTasksPerRound = 256;
constexpr size_t kTrianglesPerBox = 4096;
// How many times the rounding two ends of pieces may be apart and still be one point.
constexpr double kSameEnd = 4.0;
// The angle, in radians, between two triangles at one edge that count as lying on each other. The
// rounding of their points comes on top.
constexpr double kSameAngle = 1e-6;
// How far the axes of a placement may be from the same length and from square to each other, and it still counts as
// one that keeps the shape of things.
constexpr double kUneven = 1e-6;
// The steps of a placement as seen from another mesh, in one step of the rounding.
constexpr double kStepsPerRounding = 16.0;

// A triangle in the space where two meshes are compared.
struct Triangle
{
    GfVec3d p[3];
    GfVec3d normal;
    GfVec3d low, high;
    GfVec3i v;  // points of the mesh
    int index;
};

struct Piece
{
    GfVec3d p[2];
    int triangle[2];
    int edge[2];
};

Box boxOf(const GfVec3f& a, const GfVec3f& b, const GfVec3f& c)
{
    Box box{a, a};
    box.add({b, b});
    box.add({c, c});
    for (int i = 0; i < 3; ++i)
        // What is not a number touches nothing, but must not confuse the tree.
        if (!std::isfinite(box.low[i]) || !std::isfinite(box.high[i]))
            return {GfVec3f(0.0f), GfVec3f(0.0f)};
    return box;
}

// The box around a box that was moved.
GfRange3d moved(const Box& box, const GfMatrix4d& by)
{
    const GfVec3d low(box.low), high(box.high);
    const GfVec3d middle = by.TransformAffine(0.5 * (low + high)), half = 0.5 * (high - low);
    GfVec3d reach(0.0);
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k)
            reach[k] += std::abs(by[i][k]) * half[i];
    return GfRange3d(middle - reach, middle + reach);
}

bool apart(const GfVec3d& lowA, const GfVec3d& highA, const GfVec3d& lowB, const GfVec3d& highB, double margin)
{
    for (int i = 0; i < 3; ++i)
        if (!(lowA[i] <= highB[i] + margin && lowB[i] <= highA[i] + margin))
            return true;
    return false;
}

// By how much a placement makes things larger, if it only moves, turns, mirrors and scales them the same way
// along all axes. 0 for any other.
double evenScaleOf(const GfMatrix4d& placement)
{
    double lengths[3], sum = 0.0;
    for (int i = 0; i < 3; ++i)
    {
        lengths[i] = GfVec3d(placement[i][0], placement[i][1], placement[i][2]).GetLengthSq();
        sum += lengths[i];
    }
    const double square = sum / 3.0;
    if (!(square > 0.0) || !std::isfinite(square))
        return 0.0;
    for (int i = 0; i < 3; ++i)
    {
        const int next = (i + 1) % 3;
        const double across = placement[i][0] * placement[next][0] + placement[i][1] * placement[next][1] +
                              placement[i][2] * placement[next][2];
        if (!(std::abs(lengths[i] - square) <= kUneven * square) || !(std::abs(across) <= kUneven * square))
            return 0.0;
    }
    return std::sqrt(square);
}

// Where the second of two instances is as seen from the mesh of the first, and how far rounding can have moved the
// points of the two there. Both in steps, so that pairs that lie the same way come to the same. False if the first
// is placed in a way that keeps no distances: then there is no rounding that goes for all directions.
bool placeFromFirst(const Instance& first, const Instance& second, GfMatrix4d* placement, double* rounding)
{
    const double scale = evenScaleOf(first.transform);
    const double exactRounding = (first.rounding + second.rounding) / scale;
    if (scale == 0.0 || !(exactRounding > 0.0) || !std::isfinite(exactRounding))
        return false;
    const GfMatrix4d exact = second.transform * first.transform.GetInverse();
    // Up to the next power of two: where a pair is in the scene changes the rounding, but seldom the step.
    const double step = std::exp2(std::ceil(std::log2(exactRounding)));
    const double fine = step / kStepsPerRounding;
    // What turns and scales moves a point by as much as it is far out.
    const GfVec3d& extent = second.mesh->extent();
    const double farOut = std::max({extent[0], extent[1], extent[2]});
    const double reach = farOut > 0.0 ? std::exp2(std::ceil(std::log2(farOut))) : 1.0;
    placement->SetIdentity();
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 3; ++column)
        {
            const double unit = row < 3 ? fine / reach : fine;
            // Never a zero with a sign, which is the same number but not the same key.
            const double value = std::round(exact[row][column] / unit) * unit + 0.0;
            if (!std::isfinite(value))
                return false;
            (*placement)[row][column] = value;
        }
    // The steps move a point by half of one along each axis for where it is, and by three halves for the turn.
    *rounding = step + 2.0 * std::sqrt(3.0) * fine;
    return true;
}

// Compares two meshes, or one with itself.
class Comparison
{
public:
    Comparison(const Mesh* const mesh[2], const std::shared_ptr<const BoxTree> tree[2],
               const GfMatrix4d transform[2], double rounding, bool isOwn)
        : _mesh{mesh[0], mesh[1]}, _tree{tree[0], tree[1]}, _transform{transform[0], transform[1]}, _own(isOwn),
          _touching(kRoundingSafety * rounding)
    {
        // Boxes are compared in the space of the first mesh, where its own are tight.
        double determinant = 0.0;
        const GfMatrix4d inverse = _transform[0].GetInverse(&determinant);
        const bool flat = !(std::abs(determinant) > 0.0);
        _isPlace[0] = !flat;
        _isPlace[1] = !flat && _own;
        _boxTransform[0] = flat ? _transform[0] : GfMatrix4d(1.0);
        _boxTransform[1] = flat ? _transform[1] : _transform[1] * inverse;
        double scale = 0.0;
        for (int i = 0; i < 3; ++i)
            for (int k = 0; k < 3; ++k)
                scale += flat ? 0.0 : inverse[i][k] * inverse[i][k];
        _boxMargin = _touching * (flat ? 1.0 : std::sqrt(scale));
    }

    struct Task
    {
        BoxTree::Node a, b;
    };

    // What there is to compare, in parts of a size.
    void split(std::vector<Task>* tasks) const { _visit(_tree[0]->root(), _tree[1]->root(), tasks, nullptr); }
    void run(const Task& task, std::vector<Piece>* pieces) const
    {
        Scratch scratch;
        scratch.pieces = pieces;
        Comparison worker = *this;
        worker._scratch = &scratch;
        worker._visit(task.a, task.b, nullptr, &worker);
    }

    // The pieces of all tasks, joined at their ends.
    std::shared_ptr<const Crossings> finish(std::vector<Piece> pieces) const;

private:
    void _visit(const BoxTree::Node& a, const BoxTree::Node& b, std::vector<Task>* tasks, Comparison* self) const
    {
        const bool same = _own && a.index == b.index;
        if (!same)
        {
            const GfRange3d boxA = _place(0, a), boxB = _place(1, b);
            if (apart(boxA.GetMin(), boxA.GetMax(), boxB.GetMin(), boxB.GetMax(), _boxMargin))
                return;
        }
        if (tasks && a.size() + b.size() <= kTrianglesPerTask)
        {
            tasks->push_back({a, b});
            return;
        }
        if (a.isLeaf() && b.isLeaf())
        {
            if (tasks)
                tasks->push_back({a, b});
            else
                self->_compareLeaves(a, b);
            return;
        }
        if (same)
        {
            const BoxTree::Node first = _tree[0]->first(a), second = _tree[0]->second(a);
            _visit(first, first, tasks, self);
            _visit(second, second, tasks, self);
            _visit(first, second, tasks, self);
        }
        else if (!a.isLeaf() && (b.isLeaf() || a.size() >= b.size()))
        {
            _visit(_tree[0]->first(a), b, tasks, self);
            _visit(_tree[0]->second(a), b, tasks, self);
        }
        else
        {
            _visit(a, _tree[1]->first(b), tasks, self);
            _visit(a, _tree[1]->second(b), tasks, self);
        }
    }

    // The box of a node where the two meshes are compared.
    GfRange3d _place(int side, const BoxTree::Node& node) const
    {
        const Box& box = _tree[side]->box(node);
        return _isPlace[side] ? GfRange3d(GfVec3d(box.low), GfVec3d(box.high)) : moved(box, _boxTransform[side]);
    }

    GfVec3d _point(int side, int point) const
    {
        return _transform[side].TransformAffine(GfVec3d(_mesh[side]->points()[size_t(point)]));
    }

    void _load(int side, const BoxTree::Node& leaf)
    {
        if (_scratch->loaded[side] == leaf.index)
            return;
        _scratch->loaded[side] = leaf.index;
        for (size_t i = 0; i < leaf.size(); ++i)
        {
            Triangle& t = _scratch->triangles[side][i];
            t.index = int(_tree[side]->order()[leaf.begin + i]);
            t.v = _mesh[side]->triangles()[size_t(t.index)];
            t.low = t.high = t.p[0] = _point(side, t.v[0]);
            for (int k = 1; k < 3; ++k)
            {
                t.p[k] = _point(side, t.v[k]);
                for (int axis = 0; axis < 3; ++axis)
                {
                    t.low[axis] = std::min(t.low[axis], t.p[k][axis]);
                    t.high[axis] = std::max(t.high[axis], t.p[k][axis]);
                }
            }
            t.normal = GfCross(t.p[1] - t.p[0], t.p[2] - t.p[0]).GetNormalized();
        }
    }

    void _compareLeaves(const BoxTree::Node& a, const BoxTree::Node& b)
    {
        _load(0, a);
        _load(1, b);
        const bool same = _own && a.index == b.index;
        for (size_t i = 0; i < a.size(); ++i)
            for (size_t j = same ? i + 1 : 0; j < b.size(); ++j)
                _compare(_scratch->triangles[0][i], _scratch->triangles[1][j]);
    }

    // On which side of each other's planes the corners are: 0 is in it, as far as rounding can tell.
    // Every triangle at a point comes to the same answer for it, so a line never ends between two.
    // False when one is all on one side.
    bool _sides(const Triangle& of, const Triangle& plane, double distances[3], int sides[3]) const
    {
        for (int i = 0; i < 3; ++i)
        {
            distances[i] = GfDot(plane.normal, of.p[i] - plane.p[0]);
            sides[i] = distances[i] > _touching ? 1 : distances[i] < -_touching ? -1 : 0;
            if (_own && (of.v[i] == plane.v[0] || of.v[i] == plane.v[1] || of.v[i] == plane.v[2]))
                sides[i] = 0;
        }
        return !(sides[0] == sides[1] && sides[1] == sides[2] && sides[0] != 0);
    }

    void _compare(const Triangle& a, const Triangle& b)
    {
        if (apart(a.low, a.high, b.low, b.high, _touching))
            return;
        if (_own)
        {
            int shared = 0;
            for (int i = 0; i < 3; ++i)
                shared += a.v[i] == b.v[0] || a.v[i] == b.v[1] || a.v[i] == b.v[2];
            if (shared >= 2)
                return;  // neighbours
        }
        double distancesA[3], distancesB[3];
        int sidesA[3], sidesB[3];
        if (!_sides(a, b, distancesA, sidesA) || !_sides(b, a, distancesB, sidesB))
            return;
        const auto crosses = [](const int sides[3]) {
            return std::min({sides[0], sides[1], sides[2]}) < 0 && std::max({sides[0], sides[1], sides[2]}) > 0;
        };
        const bool crossesA = crosses(sidesA), crossesB = crosses(sidesB);
        if (crossesA && crossesB)
        {
            _scratch->count = 0;
            _addEnds(a, distancesA, sidesA, b);
            _addEnds(b, distancesB, sidesB, a);
            _addPiece(a, b);
            return;
        }
        if (!crossesA)
            _followEdge(0, a, sidesA, b);
        if (!crossesB)
            _followEdge(1, b, sidesB, a);
    }

    bool _contains(const Triangle& t, const GfVec3d& p) const
    {
        for (int i = 0; i < 3; ++i)
            if (GfDot(_inward(t, i), p - t.p[i]) < -_touching)
                return false;
        return true;
    }

    // In the triangle's plane, away from the side that starts at a corner.
    static GfVec3d _inward(const Triangle& t, int side)
    {
        return GfCross(t.normal, t.p[(side + 1) % 3] - t.p[side]).GetNormalized();
    }

    // Where the sides of a triangle go through another one.
    void _addEnds(const Triangle& of, const double distances[3], const int sides[3], const Triangle& through)
    {
        for (int i = 0; i < 3; ++i)
        {
            if (sides[i] == 0 && _contains(through, of.p[i]))
                _scratch->ends[_scratch->count++] = of.p[i];
            int from = i, to = (i + 1) % 3;
            if (sides[from] * sides[to] >= 0)
                continue;
            // The same way for both triangles at the side, so they get the very same point.
            if (of.v[from] > of.v[to])
                std::swap(from, to);
            const double t = distances[from] / (distances[from] - distances[to]);
            const GfVec3d p = of.p[from] + (of.p[to] - of.p[from]) * t;
            if (_contains(through, p))
                _scratch->ends[_scratch->count++] = p;
        }
    }

    void _addPiece(const Triangle& a, const Triangle& b)
    {
        if (_scratch->count < 2)
            return;
        const GfVec3d along = GfCross(a.normal, b.normal);
        const auto before = [&](const GfVec3d& x, const GfVec3d& y) { return GfDot(along, x) < GfDot(along, y); };
        const GfVec3d* const ends = _scratch->ends;
        const auto [first, last] = std::minmax_element(ends, ends + _scratch->count, before);
        if ((*last - *first).GetLength() > _touching)
            _scratch->pieces->push_back({{*first, *last}, {a.index, b.index}, {-1, -1}});
    }

    // The corner of a triangle that is not on an edge.
    GfVec3d _across(int side, const Edge& edge, int triangle) const
    {
        const GfVec3i& v = _mesh[side]->triangles()[size_t(triangle)];
        for (int i = 0; i < 3; ++i)
            if (v[i] != edge.a && v[i] != edge.b)
                return _point(side, v[i]);
        return _point(side, v[0]);
    }

    // An edge that lies in another triangle is a line if its own two are on either side of that.
    void _followEdge(int side, const Triangle& of, const int sides[3], const Triangle& in)
    {
        for (int i = 0; i < 3; ++i)
        {
            const int j = (i + 1) % 3, k = (i + 2) % 3;
            if (sides[i] != 0 || sides[j] != 0 || sides[k] == 0)
                continue;
            const Mesh& mesh = *_mesh[side];
            const int found = mesh.findEdge(of.v[i], of.v[j]);
            if (found < 0)
                return;
            const Edge& edge = mesh.edges()[size_t(found)];
            // Once for the two triangles at it.
            if (edge.tri[1] < 0 || (edge.kinds & kEdgeNonManifold) || edge.tri[0] != of.index)
                return;
            const GfVec3d behind = _across(side, edge, edge.tri[1]);
            const double distance = GfDot(in.normal, behind - in.p[0]);
            if (std::abs(distance) <= _touching || (distance > 0.0) == (sides[k] > 0))
                return;

            // The part within the other triangle.
            const GfVec3d from = _point(side, edge.a), to = _point(side, edge.b);
            double t0 = 0.0, t1 = 1.0;
            for (int s = 0; s < 3; ++s)
            {
                const GfVec3d inward = _inward(in, s);
                const double d0 = GfDot(inward, from - in.p[s]) + _touching;
                const double d1 = GfDot(inward, to - in.p[s]) + _touching;
                if (d0 < 0.0 && d1 < 0.0)
                    return;
                // From a corner that they have in common straight out of the triangle: they only touch.
                const auto isOnSide = [&](int v) { return _own && (v == in.v[s] || v == in.v[(s + 1) % 3]); };
                if ((d1 < 0.0 && isOnSide(edge.a)) || (d0 < 0.0 && isOnSide(edge.b)))
                    return;
                if (d0 < 0.0)
                    t0 = std::max(t0, d0 / (d0 - d1));
                else if (d1 < 0.0)
                    t1 = std::min(t1, d0 / (d0 - d1));
            }
            const GfVec3d first = from + (to - from) * t0, last = from + (to - from) * t1;
            // Both ends may reach over the triangle's sides by the rounding.
            if (t0 >= t1 || (last - first).GetLength() <= 4.0 * _touching)
                return;
            Piece piece{{first, last}, {of.index, in.index}, {found, -1}};
            for (int s = 0; s < 3; ++s)
            {
                const GfVec3d inward = _inward(in, s);
                if (std::abs(GfDot(inward, first - in.p[s])) > 2.0 * _touching ||
                    std::abs(GfDot(inward, last - in.p[s])) > 2.0 * _touching)
                    continue;
                // Along an edge of the other mesh too: what counts is where its next triangle goes.
                const Mesh& other = *_mesh[1 - side];
                piece.edge[1] = other.findEdge(in.v[s], in.v[(s + 1) % 3]);
                if (piece.edge[1] < 0 || !_passes(side, edge, other.edges()[size_t(piece.edge[1])], first, last))
                    return;
            }
            if (side == 1)
            {
                std::swap(piece.triangle[0], piece.triangle[1]);
                std::swap(piece.edge[0], piece.edge[1]);
            }
            _scratch->pieces->push_back(piece);
            return;
        }
    }

    // Whether two surfaces with an edge at one place pass through each other there: going around it,
    // the triangles of one and of the other come in turn.
    bool _passes(int side, const Edge& edge, const Edge& other, const GfVec3d& from, const GfVec3d& to) const
    {
        if (other.tri[1] < 0 || (other.kinds & kEdgeNonManifold))
            return false;
        const GfVec3d axis = (to - from).GetNormalized();
        const GfVec3d corners[4] = {_across(side, edge, edge.tri[0]), _across(side, edge, edge.tri[1]),
                                    _across(1 - side, other, other.tri[0]), _across(1 - side, other, other.tri[1])};
        GfVec3d right, up;
        double angles[4], errors[4];
        for (int i = 0; i < 4; ++i)
        {
            GfVec3d out = corners[i] - from;
            out -= axis * GfDot(axis, out);
            if (i == 0)
            {
                right = out.GetNormalized();
                up = GfCross(axis, right);
            }
            const double angle = std::atan2(GfDot(up, out), GfDot(right, out));
            angles[i] = i == 0 ? 0.0 : angle < 0.0 ? angle + 2.0 * M_PI : angle;
            errors[i] = kSameAngle + _touching / std::max(out.GetLength(), _touching);
        }
        for (int mine = 0; mine < 2; ++mine)
            for (int theirs = 2; theirs < 4; ++theirs)
            {
                const double difference = std::abs(angles[mine] - angles[theirs]);
                if (std::min(difference, 2.0 * M_PI - difference) <= errors[mine] + errors[theirs])
                    return false;  // one lies on the other
            }
        return (angles[2] < angles[1]) != (angles[3] < angles[1]);
    }

    const Mesh* _mesh[2];
    std::shared_ptr<const BoxTree> _tree[2];
    GfMatrix4d _transform[2], _boxTransform[2];
    bool _own;
    bool _isPlace[2];  // whether the boxes of a mesh are there already
    double _touching, _boxMargin;

    // What run() works with.
    struct Scratch
    {
        size_t loaded[2] = {SIZE_MAX, SIZE_MAX};  // leaves
        Triangle triangles[2][BoxTree::kLeafSize];
        GfVec3d ends[12];
        int count = 0;
        std::vector<Piece>* pieces = nullptr;
    };
    Scratch* _scratch = nullptr;
};

std::shared_ptr<const Crossings> Comparison::finish(std::vector<Piece> pieces) const
{
    if (pieces.empty())
        return nullptr;
    // By all there is, so that the order doesn't depend on the threads.
    const auto isBefore = [](const Piece& x, const Piece& y) {
        const auto numbers = [](const Piece& piece) {
            return std::tie(piece.triangle[0], piece.triangle[1], piece.edge[0], piece.edge[1]);
        };
        if (numbers(x) != numbers(y))
            return numbers(x) < numbers(y);
        return std::lexicographical_compare(x.p[0].data(), x.p[0].data() + 3, y.p[0].data(), y.p[0].data() + 3) ||
               (x.p[0] == y.p[0] &&
                std::lexicographical_compare(x.p[1].data(), x.p[1].data() + 3, y.p[1].data(), y.p[1].data() + 3));
    };
    WorkParallelSort(&pieces, isBefore);
    // Around their middle, where floats are fine enough.
    GfRange3d box;
    for (const Piece& piece : pieces)
        for (const GfVec3d& p : piece.p)
            box.UnionWith(p);
    std::vector<GfVec3f> ends;
    ends.reserve(2 * pieces.size());
    for (const Piece& piece : pieces)
        for (const GfVec3d& p : piece.p)
            ends.push_back(GfVec3f(p - box.GetMidpoint()));
    const std::vector<int> weld = weldPoints(ends.data(), ends.size(), kSameEnd * _touching);

    auto result = std::make_shared<Crossings>();
    std::vector<int> numbers(ends.size(), -1);
    for (size_t i = 0; i < ends.size(); ++i)
        if (weld[i] == int(i))
        {
            numbers[i] = int(result->points.size());
            result->points.push_back(pieces[i / 2].p[i % 2]);
        }
    for (size_t i = 0; i < pieces.size(); ++i)
    {
        Crossing crossing;
        for (size_t k = 0; k < 2; ++k)
        {
            crossing.point[k] = numbers[size_t(weld[2 * i + k])];
            crossing.triangle[k] = pieces[i].triangle[k];
            crossing.edge[k] = pieces[i].edge[k];
        }
        if (crossing.point[0] == crossing.point[1])
            continue;
        if (crossing.point[0] > crossing.point[1])
            std::swap(crossing.point[0], crossing.point[1]);
        result->pieces.push_back(crossing);
    }
    // One along edges was found from the side of each.
    std::stable_sort(result->pieces.begin(), result->pieces.end(), [](const Crossing& x, const Crossing& y) {
        return std::tie(x.point[0], x.point[1]) < std::tie(y.point[0], y.point[1]);
    });
    size_t count = 0;
    for (const Crossing& crossing : result->pieces)
    {
        Crossing* const last = count ? &result->pieces[count - 1] : nullptr;
        if (last && last->point[0] == crossing.point[0] && last->point[1] == crossing.point[1])
        {
            for (int k = 0; k < 2; ++k)
                last->edge[k] = std::max(last->edge[k], crossing.edge[k]);
            continue;
        }
        result->pieces[count++] = crossing;
    }
    result->pieces.resize(count);
    return count ? result : nullptr;
}

}  // namespace

bool Intersections::Key::operator==(const Key& other) const
{
    return version[0] == other.version[0] && version[1] == other.version[1] && transform[0] == other.transform[0] &&
           transform[1] == other.transform[1];
}

size_t Intersections::KeyHash::operator()(const Key& key) const
{
    return TfHash::Combine(key.version[0], key.version[1], key.transform[0], key.transform[1]);
}

bool Intersections::Placed::operator==(const Placed& other) const
{
    return version == other.version && wanted == other.wanted && transform == other.transform;
}

bool Intersections::update(const std::vector<Instance>& instances, const std::vector<char>& wanted,
                           const std::function<bool()>& cancelled)
{
    std::vector<Placed> placed;
    placed.reserve(instances.size());
    for (size_t i = 0; i < instances.size(); ++i)
        placed.push_back({instances[i].mesh->version(), instances[i].transform, wanted[i] != 0});
    if (placed == _placed)
        return true;
    _placed.clear();
    _meetings.clear();

    // A tree for each mesh.
    std::map<uint64_t, std::shared_ptr<const BoxTree>> trees;
    std::vector<std::pair<const Mesh*, std::shared_ptr<BoxTree>>> newTrees;
    for (size_t i = 0; i < instances.size(); ++i)
    {
        const Mesh& mesh = *instances[i].mesh;
        if (!wanted[i] || mesh.triangles().empty() || trees.count(mesh.version()))
            continue;
        const auto known = _trees.find(mesh.version());
        if (known != _trees.end())
        {
            trees.insert(*known);
            continue;
        }
        newTrees.push_back({&mesh, std::make_shared<BoxTree>()});
        trees[mesh.version()] = newTrees.back().second;
    }
    WorkParallelForN(
        newTrees.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
            {
                const Mesh& mesh = *newTrees[i].first;
                std::vector<Box> boxes(mesh.triangles().size());
                WorkParallelForN(
                    boxes.size(),
                    [&](size_t first, size_t last) {
                        for (size_t t = first; t < last; ++t)
                        {
                            const GfVec3i& v = mesh.triangles()[t];
                            const std::vector<GfVec3f>& points = mesh.points();
                            boxes[t] = boxOf(points[size_t(v[0])], points[size_t(v[1])], points[size_t(v[2])]);
                        }
                    },
                    kTrianglesPerBox);
                newTrees[i].second->build(boxes);
            }
        },
        1);
    _trees = std::move(trees);
    if (cancelled())
        return false;

    // Each surface with itself, and with those whose box touches its own.
    struct Job
    {
        Key key;
        int instance[2];
        double rounding;
    };
    std::vector<Meeting> meetings;
    std::vector<Key> keys;
    std::unordered_map<Key, size_t, KeyHash> jobOf;
    std::vector<Job> jobs;
    const auto add = [&](int a, int b) {
        const Instance &first = instances[size_t(a)], &second = instances[size_t(b)];
        const GfMatrix4d unmoved(1.0);
        // A surface with itself has no second one: two that are the same, at the same place, are not it.
        Key key{{first.mesh->version(), a == b ? 0 : second.mesh->version()}, {unmoved, unmoved}};
        double rounding = 2.0 * roundingOf(*first.mesh, unmoved);
        bool isInMesh = true;
        if (a != b && !placeFromFirst(first, second, &key.transform[1], &rounding))
        {
            key.transform[0] = first.transform;
            key.transform[1] = second.transform;
            rounding = first.rounding + second.rounding;
            isInMesh = false;
        }
        meetings.push_back({{a, b}, nullptr, isInMesh});
        keys.push_back(key);
        if (_known.count(key) || !jobOf.emplace(key, jobs.size()).second)
            return;
        jobs.push_back({key, {a, b}, rounding});
    };
    std::vector<int> items;
    std::vector<Box> boxes;
    for (size_t i = 0; i < instances.size(); ++i)
    {
        const auto tree = _trees.find(instances[i].mesh->version());
        if (!wanted[i] || tree == _trees.end())
            continue;
        const GfRange3d range = moved(tree->second->box(tree->second->root()), instances[i].transform);
        const GfVec3d margin(kRoundingSafety * instances[i].rounding);
        Box box{GfVec3f(range.GetMin() - margin), GfVec3f(range.GetMax() + margin)};
        bool finite = true;
        for (int axis = 0; axis < 3; ++axis)
        {
            box.low[axis] = std::nextafter(box.low[axis], -INFINITY);
            box.high[axis] = std::nextafter(box.high[axis], INFINITY);
            finite = finite && std::isfinite(box.low[axis]) && std::isfinite(box.high[axis]);
        }
        if (!finite)
            continue;
        items.push_back(int(i));
        boxes.push_back(box);
    }
    BoxTree scene;
    scene.build(boxes);
    std::vector<std::vector<int>> partners(items.size());
    WorkParallelForN(
        items.size(),
        [&](size_t begin, size_t end) {
            std::vector<BoxTree::Node> open;
            const auto touch = [](const Box& x, const Box& y) {
                return !apart(GfVec3d(x.low), GfVec3d(x.high), GfVec3d(y.low), GfVec3d(y.high), 0.0);
            };
            for (size_t i = begin; i < end; ++i)
            {
                open.assign(1, scene.root());
                while (!open.empty())
                {
                    const BoxTree::Node node = open.back();
                    open.pop_back();
                    if (!touch(scene.box(node), boxes[i]))
                        continue;
                    if (!node.isLeaf())
                    {
                        open.push_back(scene.first(node));
                        open.push_back(scene.second(node));
                        continue;
                    }
                    for (size_t k = node.begin; k < node.end; ++k)
                    {
                        const size_t j = scene.order()[k];
                        if (j > i && touch(boxes[j], boxes[i]))
                            partners[i].push_back(int(j));
                    }
                }
                std::sort(partners[i].begin(), partners[i].end());
            }
        },
        64);
    for (size_t i = 0; i < items.size(); ++i)
    {
        add(items[i], items[i]);
        for (const int j : partners[i])
            add(items[i], items[size_t(j)]);
    }

    // The new ones, in parts that threads can share.
    std::vector<std::unique_ptr<const Comparison>> comparisons(jobs.size());
    std::vector<std::vector<Comparison::Task>> parts(jobs.size());
    WorkParallelForN(
        jobs.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
            {
                const Mesh* const mesh[2] = {instances[size_t(jobs[i].instance[0])].mesh,
                                             instances[size_t(jobs[i].instance[1])].mesh};
                const std::shared_ptr<const BoxTree> tree[2] = {_trees.at(mesh[0]->version()),
                                                                _trees.at(mesh[1]->version())};
                comparisons[i] = std::make_unique<Comparison>(mesh, tree, jobs[i].key.transform, jobs[i].rounding,
                                                              jobs[i].instance[0] == jobs[i].instance[1]);
                comparisons[i]->split(&parts[i]);
            }
        },
        1);
    std::vector<std::pair<size_t, Comparison::Task>> tasks;  // with their jobs
    for (size_t i = 0; i < jobs.size(); ++i)
        for (const Comparison::Task& task : parts[i])
            tasks.push_back({i, task});
    std::vector<std::vector<Piece>> found(tasks.size());
    for (size_t round = 0; round < tasks.size(); round += kTasksPerRound)
    {
        if (cancelled())
            return false;
        WorkParallelForN(
            std::min(kTasksPerRound, tasks.size() - round),
            [&](size_t begin, size_t end) {
                for (size_t i = round + begin; i < round + end; ++i)
                    comparisons[tasks[i].first]->run(tasks[i].second, &found[i]);
            },
            1);
    }
    std::vector<std::vector<Piece>> ofJob(jobs.size());
    for (size_t i = 0; i < tasks.size(); ++i)
    {
        std::vector<Piece>& all = ofJob[tasks[i].first];
        all.insert(all.end(), found[i].begin(), found[i].end());
    }
    std::vector<std::shared_ptr<const Crossings>> finished(jobs.size());
    WorkParallelForN(
        jobs.size(),
        [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i)
                finished[i] = comparisons[i]->finish(std::move(ofJob[i]));
        },
        1);

    // What is still in use stays known, also that two don't cross.
    std::unordered_map<Key, std::shared_ptr<const Crossings>, KeyHash> known;
    known.reserve(keys.size());
    for (size_t i = 0; i < meetings.size(); ++i)
    {
        const auto before = _known.find(keys[i]);
        const std::shared_ptr<const Crossings> crossings =
            before != _known.end() ? before->second : finished[jobOf.at(keys[i])];
        known.emplace(keys[i], crossings);
        if (!crossings)
            continue;
        _meetings.push_back(meetings[i]);
        _meetings.back().crossings = crossings;
    }
    _known = std::move(known);
    _placed = std::move(placed);
    return true;
}

}  // namespace usdcc_npr
