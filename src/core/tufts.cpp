#include "core/tufts.h"

#include "core/hair.h"
#include "core/noise.h"

#include <pxr/base/gf/matrix3d.h>
#include <pxr/base/gf/vec2d.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <optional>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Triangles that one thread works on at a time. The same for every picture, so that the tufts come in the same order.
constexpr size_t kBlock = 512;
// Pixels, as lengths of a style are. A tuft is at least this long, or it would be a dot.
constexpr double kLeastLength = 9.0;
// A tuft is so many straight pieces, and bends this much towards the way of the fur from one to the next.
constexpr int kPieces = 8;
constexpr double kBend = 0.25;
// How much one differs from the next, in its way and, as a part, in its length. How thin it gets at its tip.
constexpr double kStray = 0.3, kUneven = 0.5, kTip = 0.2;
// Where the way of the fur goes nearly straight into the surface or out of it, this part of it or less lies along the
// surface, and it lies less flat.
constexpr double kAlong = 0.3;
// How far off the surface a tuft starts, as a part of its length, so that the surface does not hide it.
constexpr double kOff = 0.02;
// A grid that looks along a surface more than this has nearly no places on it.
constexpr double kLeastShare = 1e-3;
// The finest grid, for what is much too large or too close: its lines are 2 to the power of it to a unit.
constexpr int kFinest = 40;

// Which way a place on a triangle is seen: numbers that change evenly over it, by two of the axes.
struct Even
{
    double base = 0.0, u = 0.0, v = 0.0;

    double at(const GfVec2d& p) const { return base + u * p[0] + v * p[1]; }
    // The largest that it gets in a square around a place, `half` to each side.
    double most(const GfVec2d& p, double half) const { return at(p) + (std::abs(u) + std::abs(v)) * half; }
};

// An instance with fur.
struct Skin
{
    const Instance* instance = nullptr;
    int number = 0;  // among those of the scene
    const FurEdits* says = nullptr;
    int style = 0;
    double pen = 0.0;  // pixels: how wide a tuft is where it starts
    float spacing = 0.0f, shadow = 0.0f;
    double rest = 0.0;  // the part that is wanted in the light
    double scale = 1.0;  // of lengths in the world against those of the mesh
    GfMatrix4d normals{1.0}, fromWorld{1.0};
    uint32_t key = 0;  // its own, so that two of the same mesh do not look alike
    int coarsest = 0;  // the first grid, whose lines are about as far apart as the mesh is large
};

// Where a tuft is, and what is known of the fur there. In the world.
struct Place
{
    GfVec3d root, normal;
    GfVec3d combed;  // along the surface
    GfVec3d way;     // as it was said, and not into the surface
    double length = 0.0, lift = 0.0;
    double pixels = 1.0;  // how many a length of 1 is there
    int face = 0;
    uint32_t key = 0;
};

// Finds the places on one triangle of a skin.
class Finder
{
public:
    Finder(const HairDrawer& hairs, const Frame& frame, const Skin& skin, std::vector<Place>* places)
        : _hairs(hairs), _skin(skin), _toClip(frame.view * frame.projection), _view(frame.view), _places(*places)
    {
    }

    void find(size_t triangle)
    {
        const Instance& instance = *_skin.instance;
        const Mesh& mesh = *instance.mesh;
        _triangle = triangle;
        const GfVec3i& corners = mesh.triangles()[triangle];
        const std::vector<GfVec3f>& rest = mesh.restCorners();
        const std::vector<GfVec3f>& normals = mesh.cornerNormals();
        bool isSeen = false;
        for (int i = 0; i < 3; ++i)
        {
            const size_t corner = 3 * triangle + size_t(i);
            _world[i] = instance.point(corners[i]);
            _rest[i] = GfVec3d(rest.empty() ? mesh.points()[size_t(corners[i])] : rest[corner]);
            _normals[i] = _skin.normals.TransformDir(GfVec3d(normals[corner])).GetNormalized();
            // A bit more, as the camera sees no two corners from the same side.
            isSeen = isSeen || GfDot(_normals[i], _hairs.camera().toEye(_world[i])) > HairDrawer::kFarthest - 0.1;
        }
        if (!isSeen)
            return;
        const GfVec3d across = GfCross(_rest[1] - _rest[0], _rest[2] - _rest[0]);
        const double twice = across.GetLength();
        const double now = GfCross(_world[1] - _world[0], _world[2] - _world[0]).GetLength();
        if (!(twice > 0.0) || !(now > 0.0) || !std::isfinite(now / twice))
            return;
        // How many of a unit of the mesh at rest there are for one in the world.
        _stretch = now / twice;
        for (int i = 0; i < 3; ++i)
            _far[i] = -_view.Transform(_world[i])[2];
        _nearest = std::min({_far[0], _far[1], _far[2]});
        _most = _mostAt(_nearest);
        for (int axis = 0; axis < 3; ++axis)
            if (const double share = std::abs(across[axis]) / twice; share > kLeastShare)
                _findAlong(axis, across[axis] > 0.0, share);
    }

private:
    // The places of the lines along an axis.
    void _findAlong(int axis, bool isUp, double share)
    {
        _axis = axis;
        _isUp = isUp;
        _share = share;
        for (int i = 0; i < 3; ++i)
            _flat[i] = GfVec2d(_rest[i][(axis + 1) % 3], _rest[i][(axis + 2) % 3]);
        const GfVec2d a = _flat[1] - _flat[0], b = _flat[2] - _flat[0];
        _twice = a[0] * b[1] - a[1] * b[0];
        if (!(std::abs(_twice) > 0.0))
            return;
        _low = GfVec2d(std::min({_flat[0][0], _flat[1][0], _flat[2][0]}), std::min({_flat[0][1], _flat[1][1], _flat[2][1]}));
        _high = GfVec2d(std::max({_flat[0][0], _flat[1][0], _flat[2][0]}), std::max({_flat[0][1], _flat[1][1], _flat[2][1]}));
        _hasParts = false;

        // In a grid whose squares are larger than the triangle there are four to look at, at most. Nearly all triangles of a
        // fine mesh need no finer one.
        const double large = std::max(_high[0] - _low[0], _high[1] - _low[1]);
        int level = _skin.coarsest;
        double side = std::ldexp(1.0, -level);
        for (; side > large && level <= kFinest; ++level, side *= 0.5)
        {
            const double own = 1.0 / (side * side);
            if (!(_most > own / 3.0))
                return;
            _forSquares(side, [&](int64_t x, int64_t y) { _lookAtLine(level, side, x, y); });
        }
        if (level > kFinest)
            return;
        // In the others most squares are beyond its sides, or not in the picture.
        _setSides();
        _forSquares(side, [&](int64_t x, int64_t y) { _visit(level, x, y); });
    }

    // The squares of a grid that the square around the triangle touches.
    template <class Take>
    void _forSquares(double side, const Take& take) const
    {
        const int64_t left = int64_t(std::floor(_low[0] / side));
        for (int64_t y = int64_t(std::floor(_low[1] / side)); double(y) * side <= _high[1]; ++y)
            for (int64_t x = left; double(x) * side <= _high[0]; ++x)
                take(x, y);
    }

    // What changes evenly over the triangle, from what it is at the corners.
    Even _evenOf(double f0, double f1, double f2) const
    {
        const GfVec2d a = _flat[1] - _flat[0], b = _flat[2] - _flat[0];
        Even even;
        even.u = ((f1 - f0) * b[1] - (f2 - f0) * a[1]) / _twice;
        even.v = ((f2 - f0) * a[0] - (f1 - f0) * b[0]) / _twice;
        even.base = f0 - even.u * _flat[0][0] - even.v * _flat[0][1];
        return even;
    }

    void _setParts()
    {
        if (!_hasParts)
            for (int i = 0; i < 3; ++i)
                _parts[size_t(i)] = _evenOf(i == 0, i == 1, i == 2);
        _hasParts = true;
    }

    void _setSides()
    {
        _setParts();
        _away = _evenOf(_far[0], _far[1], _far[2]);
        GfVec4d clip[3];
        for (int i = 0; i < 3; ++i)
            clip[i] = GfVec4d(_world[i][0], _world[i][1], _world[i][2], 1.0) * _toClip;
        // What is before the camera and not beyond a side of the window is where all of these are more than 0.
        const auto inside = [&](int i, int side) {
            const double x = side < 4 ? clip[i][side / 2] : -clip[i][2];
            return side < 4 ? kGuard * clip[i][3] + (side % 2 ? x : -x) : clip[i][3] - x;
        };
        for (int side = 0; side < 5; ++side)
            _sides[size_t(side)] = _evenOf(inside(0, side), inside(1, side), inside(2, side));
    }

    // How many places a unit of the surface has at most, so far away.
    double _mostAt(double distance) const
    {
        return _hairs.most(_stretch, std::max(distance, 1e-12), _skin.spacing) * HairDrawer::mostPart(_skin.shadow);
    }

    // The one line of a square of a grid, which is somewhere in it.
    void _lookAtLine(int level, double side, int64_t x, int64_t y)
    {
        const uint32_t sheet = scramble(uint32_t(level + 1024) * 8u + uint32_t(_axis) * 2u + uint32_t(_isUp)) ^ _skin.key;
        const auto number = [&](uint32_t of) { return unitOf(uint32_t(x), uint32_t(y), sheet + of); };
        GfVec2d at;
        for (int i = 0; i < 2; ++i)
        {
            at[i] = double(i == 0 ? x : y) * side + number(uint32_t(i) + 1u) * side;
            if (at[i] < _low[i] || at[i] > _high[i])
                return;
        }
        // A line meets a surface that it goes along less often, and three grids together meet each as often.
        if (!(number(3) < _share) || !_isOn(at))
            return;
        // For a unit of the surface this grid has `own` places, and those before it a third of that.
        const double own = 1.0 / (side * side);
        _setParts();
        _look(at, own / 3.0 + number(4) * own, scramble(sheet + 5u) ^ scramble(uint32_t(x) * 0x9E3779B1u + uint32_t(y)));
    }

    // A square of a grid, and the four squares of the next grid that it has.
    void _visit(int level, int64_t x, int64_t y)
    {
        const double side = std::ldexp(1.0, -level), half = 0.5 * side;
        const GfVec2d low(double(x) * side, double(y) * side), middle = low + GfVec2d(half);
        if (low[0] > _high[0] || low[1] > _high[1] || low[0] + side < _low[0] || low[1] + side < _low[1])
            return;
        for (const Even& part : _parts)
            if (part.most(middle, half) < 0.0)
                return;
        for (const Even& of : _sides)
            if (!(of.most(middle, half) > 0.0))
                return;
        const Even nearer{-_away.base, -_away.u, -_away.v};
        if (!(_mostAt(std::max(-nearer.most(middle, half), _nearest)) > 1.0 / (side * side) / 3.0))
            return;
        _lookAtLine(level, side, x, y);
        if (level < kFinest)
            for (int64_t i = 0; i < 4; ++i)
                _visit(level + 1, 2 * x + i % 2, 2 * y + i / 2);
    }

    // Whether a place is on the triangle. One on an edge of two is on one of them.
    bool _isOn(const GfVec2d& p) const
    {
        for (int i = 0; i < 3; ++i)
        {
            GfVec2d a = _flat[i], b = _flat[(i + 1) % 3];
            // Both triangles at an edge go by the same number.
            const bool isTurned = b[0] < a[0] || (b[0] == a[0] && b[1] < a[1]);
            if (isTurned)
                std::swap(a, b);
            const double side = (b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0]);
            const bool isLeft = side > 0.0 || side == 0.0;
            if (isLeft == (isTurned == (_twice > 0.0)))
                return false;
        }
        return true;
    }

    // Takes a place if more than `wanted` are wanted for a unit of the surface there.
    void _look(const GfVec2d& at, double wanted, uint32_t key)
    {
        const double parts[3] = {_parts[0].at(at), _parts[1].at(at), _parts[2].at(at)};
        const auto mixed = [&](const auto* values) {
            return GfVec3d(values[0]) * parts[0] + GfVec3d(values[1]) * parts[1] + GfVec3d(values[2]) * parts[2];
        };
        Place place;
        place.root = mixed(_world);
        const HairCamera::Seen seen = _hairs.camera().at(place.root);
        if (!seen.isInside)
            return;
        const double most = _hairs.most(_stretch, seen.distance, _skin.spacing);
        if (wanted >= most * HairDrawer::mostPart(_skin.shadow))
            return;
        const Instance& instance = *_skin.instance;
        const Mesh& mesh = *instance.mesh;
        const FurValues& values = mesh.furCorners();
        GfVec3d shape(0.0);
        if (!values.shapes.empty())
            shape = mixed(values.shapes.cdata() + 3 * _triangle);
        if (values.hasLength && !(shape[0] > 0.0))
            return;
        // There is none where a texture cuts the surface out.
        if (instance.glass && clearAt(instance, int(_triangle), parts[1], parts[2], instance.glass) >= 1.0f)
            return;
        place.normal = mixed(_normals).GetNormalized();
        double facing = 0.0;
        const Faces faces{{_skin.number, _skin.number}, {int(_triangle), -1}};
        if (!(wanted < most * _hairs.part(place.root, place.normal, faces, _skin.shadow, _skin.rest, &facing)))
            return;

        place.length = (values.hasLength ? shape[0] : double(_skin.says->length.value_or(0.0f))) * _skin.scale;
        place.lift = std::clamp(values.hasLift ? shape[1] : double(_skin.says->lift.value_or(kUsualFurLift)), 0.0, 1.0);
        GfVec3d way(_skin.says->direction.value_or(kUsualFurDirection));
        if (!values.directions.empty())
            way = mixed(values.directions.cdata() + 3 * _triangle);
        place.way = _toWorld(way).GetNormalized();
        const double out = GfDot(place.way, place.normal);
        place.combed = place.way - place.normal * out;
        if (out < 0.0)
            place.way = place.combed;
        place.combed /= std::max(place.combed.GetLength(), kAlong);
        place.pixels = _hairs.camera().pixelsAt(seen.distance);
        place.face = mesh.triangleFaces()[_triangle];
        place.key = key;
        _places.push_back(place);
    }

    // A direction on the mesh at rest, as the triangle has turned it since.
    GfVec3d _toWorld(const GfVec3d& way) const
    {
        const Instance& instance = *_skin.instance;
        if (instance.mesh->restCorners().empty())
            return instance.transform.TransformDir(way);
        const auto frameOf = [](const GfVec3d* corners) {
            const GfVec3d a = corners[1] - corners[0], b = corners[2] - corners[0], up = GfCross(a, b);
            GfMatrix3d frame;
            frame.SetRow(0, a);
            frame.SetRow(1, b);
            frame.SetRow(2, up / std::sqrt(up.GetLength()));
            return frame;
        };
        GfMatrix3d then = frameOf(_rest), now = frameOf(_world);
        // A mirrored instance winds the other way.
        if (instance.transform.GetDeterminant3() < 0.0)
            now.SetRow(2, -now.GetRow(2));
        return way * then.GetInverse() * now;
    }

    const HairDrawer& _hairs;
    const Skin& _skin;
    GfMatrix4d _toClip, _view;
    std::vector<Place>& _places;

    size_t _triangle = 0;
    GfVec3d _world[3], _rest[3], _normals[3];
    double _far[3];  // how far away the corners are
    double _nearest = 0.0, _stretch = 1.0;
    double _most = 0.0;  // no place on the triangle has more around it

    int _axis = 0;
    bool _isUp = false;  // whether the surface faces the way of the axis
    double _share = 0.0;
    GfVec2d _flat[3], _low, _high;  // the corners as one sees them along the axis, and the square around them
    double _twice = 0.0;
    bool _hasParts = false;
    Even _away;                  // how far away it is
    std::array<Even, 5> _sides;  // of the picture
    std::array<Even, 3> _parts;  // of the corners
};

// The stroke that is made up at a place.
void grow(const Skin& skin, const Place& place, double least, Hair* hair)
{
    const auto number = [&](uint32_t of) { return unitOf(place.key, of, 0x6a09e667u); };
    const double length = std::max(place.length * (1.0 + kUneven * (number(1) - 0.5)), least / place.pixels);
    const GfVec3d stray(number(2) - 0.5, number(3) - 0.5, number(4) - 0.5);
    GfVec3d p = place.root + place.normal * (kOff * length);
    GfVec3d way = place.normal * place.lift + place.combed * (1.0 - place.lift) + stray * kStray;
    // None strays into the skin, which would hide it.
    way = (way - place.normal * std::min(GfDot(way, place.normal), 0.0)).GetNormalized();
    hair->points.clear();
    for (int k = 0; k <= kPieces; ++k)
    {
        const double part = double(k) / kPieces;
        hair->points.push_back({p, skin.fromWorld.Transform(p) * skin.scale, skin.pen * (1.0 - (1.0 - kTip) * part) / place.pixels});
        p += way * (length / kPieces);
        way = (way + place.way * kBend).GetNormalized();
    }
    hair->hasWidths = true;
    hair->style = skin.style;
    hair->primId = skin.instance->mesh->placement.primId;
    hair->instanceId = skin.instance->index;
    hair->elementId = place.face;
    hair->key = place.key;
}

}  // namespace

bool addTufts(const Scene& scene, const Frame& frame, const std::function<bool()>& cancelled, StyleTable* styles,
              Strokes* strokes, TuftStats* stats)
{
    *stats = {};
    std::vector<Skin> skins;
    for (size_t i = 0; i < scene.instances().size(); ++i)
    {
        const Instance& instance = scene.instances()[i];
        const StyleBinding& binding = instance.mesh->placement.styles[size_t(instance.styles)];
        const double size = std::abs(instance.transform.GetDeterminant3());
        // One without a volume has no inverse.
        if (!binding.fur.grows() || !(size > 0.0) || !std::isfinite(size) || instance.mesh->triangles().empty())
            continue;
        StyleBinding pen = binding;
        if (!binding.fur.style.IsEmpty())
            pen.types[size_t(kLineAuthored)] = binding.fur.style;
        Skin skin;
        skin.instance = &instance;
        skin.number = int(i);
        skin.says = &binding.fur;
        skin.style = styles->add(pen) + StyleTable::index(kLineAuthored, false);
        if (!styles->draws(skin.style))
            continue;
        skin.pen = double(styles->styles()[size_t(skin.style)].width);
        skin.spacing = binding.fur.spacing.value_or(kUsualFurSpacing);
        skin.shadow = binding.fur.shadow.value_or(kUsualFurShadow);
        // Without the shadow there is the rim and nothing else.
        skin.rest = HairDrawer::kRest * std::min(double(skin.shadow) / double(kUsualFurShadow), 1.0);
        skin.scale = std::cbrt(size);
        skin.key = scramble((instance.id ? hairKeyOf(*instance.id) : 0u) + uint32_t(instance.index));
        skin.normals = instance.transform.GetInverse().GetTranspose();
        skin.fromWorld = instance.transform.GetInverse();
        GfRange3d bounds = instance.mesh->bounds();
        if (const std::vector<GfVec3f>& rest = instance.mesh->restCorners(); !rest.empty())
        {
            bounds = GfRange3d();
            for (const GfVec3f& corner : rest)
                bounds.UnionWith(GfVec3d(corner));
        }
        const double large = bounds.GetSize().GetLength();
        if (!(large > 0.0) || !std::isfinite(large))
            continue;
        skin.coarsest = std::clamp(-int(std::ceil(std::log2(large))), -kFinest, kFinest);
        // Whoever asks first makes them, which must not be one of many threads.
        instance.mesh->cornerNormals();
        skins.push_back(skin);
    }
    stats->instances = skins.size();

    const HairDrawer hairs(scene, frame, styles->scale());
    for (const Skin& skin : skins)
    {
        const size_t count = skin.instance->mesh->triangles().size();
        std::vector<std::vector<Place>> found((count + kBlock - 1) / kBlock);
        std::atomic<bool> stopped{false};
        WorkParallelForN(found.size(), [&](size_t begin, size_t end) {
            for (size_t block = begin; block < end; ++block)
            {
                if (stopped || cancelled())
                {
                    stopped = true;
                    return;
                }
                Finder finder(hairs, frame, skin, &found[block]);
                for (size_t t = block * kBlock; t < std::min(count, (block + 1) * kBlock); ++t)
                    finder.find(t);
            }
        });
        if (stopped)
            return false;
        std::vector<Place> places;
        for (const std::vector<Place>& some : found)
            places.insert(places.end(), some.begin(), some.end());
        stats->tufts += places.size();
        const double least = kLeastLength * styles->scale();
        if (!drawHairs(places.size(),
                       [&](size_t i, HairStrokes* drawn) {
                           thread_local Hair hair;
                           grow(skin, places[i], least, &hair);
                           hairs.draw(hair, drawn);
                       },
                       cancelled, strokes, &stats->strokes))
            return false;
    }
    return !cancelled();
}

}  // namespace usdcc_npr
