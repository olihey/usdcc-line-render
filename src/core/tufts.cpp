#include "core/tufts.h"

#include "core/hair.h"
#include "core/noise.h"
#include "core/paint.h"

#include <pxr/base/gf/matrix3d.h>
#include <pxr/base/gf/vec2d.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <map>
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
// Painted fur: how much of its length times its width a stroke covers, and how far to the side a skin still counts.
constexpr double kLeaf = 0.7, kSide = 0.35;
// A painted stroke is not narrower than this part of its length.
constexpr double kNarrowest = 0.02;
// How much lighter the lighter strokes are, which part of all they are, and how much the light of one differs from the
// next.
constexpr double kBrighter = 0.12, kBright = 0.1, kToneVariety = 0.08;
// Pixels, as lengths of a style are. A painted stroke is at least this long, and the hairs of its brush are as fine as
// those of one that is this wide.
constexpr double kLeastPaint = 16.0, kBrush = 10.0;
// A painted stroke has its full size where this part more of them are wanted than it needs.
constexpr double kGrow = 0.35;
// The pieces of a painted stroke, each of which is laid in its own turn, and the rays that look for what is around a
// place, for its light.
constexpr size_t kCuts = 3;
constexpr int kSkyRays = 8;
// Painted fur is an area over the marks of surfaces, whose orders are less than 0: see surfaceMarks.cpp.
constexpr int kPaintOrder = 0;
// The finest grid, for what is much too large or too close: its lines are 2 to the power of it to a unit.
constexpr int kFinest = 40;

double smoothStep(double from, double to, double x)
{
    const double t = std::clamp((x - from) / (to - from), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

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
    bool isPainted = false;
    double least = 0.0;    // pixels of this picture: a painted stroke is at least this long
    double cover = 0.0;    // how many painted strokes lie over a place
    double wide = 0.0;     // how wide a painted stroke is, as a part of its length
    double widest = 0.0;   // and at most, in the world, where that is more than the least one is
    double densest = 0.0;  // no pixel of a painted skin has more places than this
    std::optional<GfVec3f> pigment;  // the color of the paint, if it is not that of the skin
    bool hasMixColor = false;        // whether its style says what else is on the brush
    double variety = 1.0;  // how much the color of one painted stroke differs from the next, against what it does alone
    double shade = 1.0;    // how dark the shadow is that something throws on painted fur
    double soft = 1.0;     // and how many times the size of a stroke the skin is that says how dark it is
    double clear = 0.0;    // the part of half its width that something in front of a painted stroke must leave free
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
    // Of painted fur: how much of its size it has, the color of the skin, and how light it is there.
    double grown = 1.0;
    GfVec3f color{1.0f};
    double light = 1.0;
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
        if (_skin.isPainted)
        {
            const double pixels = _hairs.camera().pixelsAt(std::max(distance, 1e-12));
            return _stretch * pixels * pixels * _skin.densest;
        }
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
        if (wanted >= (_skin.isPainted ? _mostAt(seen.distance) : most * HairDrawer::mostPart(_skin.shadow)))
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
        GfVec2d size(0.0);  // of a painted stroke, in the world: how long and how wide
        const Faces faces{{_skin.number, _skin.number}, {int(_triangle), -1}};
        place.length = (values.hasLength ? shape[0] : double(_skin.says->length.value_or(0.0f))) * _skin.scale;
        place.pixels = _hairs.camera().pixelsAt(seen.distance);
        if (_skin.isPainted)
        {
            // As many as cover the skin so many times, whatever their size: larger ones are fewer.
            facing = GfDot(place.normal, _hairs.camera().toEye(place.root));
            const double weight = smoothStep(HairDrawer::kFarthest, -0.15, facing) * std::max(std::abs(facing), kSide);
            const double length = std::max(place.length * place.pixels, _skin.least);
            const double width = std::min(_skin.wide * length, std::max(_skin.widest * place.pixels, _skin.wide * _skin.least));
            const double all = _stretch * place.pixels * place.pixels * _skin.cover / (kLeaf * width * length) * weight;
            if (!(wanted < all))
                return;
            // One that is only just wanted is small, so that none is there all at once.
            place.grown = smoothStep(0.0, kGrow, all / wanted - 1.0);
            place.color = _skin.pigment.value_or(colorOf(instance, int(_triangle)));
            if (const ColorPart* const part = colorPartOf(instance, int(_triangle)); !_skin.pigment && part && part->map)
            {
                const GfVec2f* const at = part->coordinates + 3 * _triangle;
                const GfVec2d first(at[0]), alongU = GfVec2d(at[1]) - first, alongV = GfVec2d(at[2]) - first;
                // How many values of the map half the width of the stroke is.
                const double onMap = std::abs(alongU[0] * alongV[1] - alongU[1] * alongV[0]) * part->map->density();
                const double area = GfCross(_world[1] - _world[0], _world[2] - _world[0]).GetLength();
                const double values = std::sqrt(onMap / area) * 0.5 * width / place.pixels;
                place.color = part->map->at(first + alongU * parts[1] + alongV * parts[2], values);
            }
            size = GfVec2d(length, width) / place.pixels;
        }
        else if (!(wanted < most * _hairs.part(place.root, place.normal, faces, _skin.shadow, _skin.rest, &facing)))
            return;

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
        if (_skin.isPainted)
        {
            // A stroke is as dark as the skin under it, and not as the one place where it starts: so the border of a
            // shadow is a few strokes wide, and something thin throws a pale one.
            HairDrawer::Shadow shadow;
            shadow.dark = _skin.shade;
            if (_skin.soft > 0.0)
            {
                GfVec3d along = place.combed;
                if (!(along.GetLength() > 1e-6))
                    along = GfCross(place.normal, std::abs(place.normal[2]) < 0.9 ? GfVec3d(0, 0, 1) : GfVec3d(1, 0, 0));
                along.Normalize();
                shadow.along = along * (_skin.soft * size[0]);
                shadow.aside = GfCross(place.normal, along) * (_skin.soft * size[1]);
            }
            place.light = _hairs.lightAt(place.root, place.normal, faces, key, kSkyRays, shadow);
        }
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
    const double length = std::max(place.length * (1.0 + kUneven * (number(1) - 0.5)), least / place.pixels) * place.grown;
    const GfVec3d stray(number(2) - 0.5, number(3) - 0.5, number(4) - 0.5);
    GfVec3d p = place.root + place.normal * (kOff * length);
    GfVec3d way = place.normal * place.lift + place.combed * (1.0 - place.lift) + stray * kStray;
    // None strays into the skin, which would hide it.
    way = (way - place.normal * std::min(GfDot(way, place.normal), 0.0)).GetNormalized();
    hair->points.clear();
    for (int k = 0; k <= kPieces; ++k)
    {
        const double part = double(k) / kPieces;
        // A painted one is a leaf: it gets wide at once, and narrow towards its tip.
        const double leaf = (0.5 + 0.5 * std::sin(std::min(part / 0.3, 1.0) * M_PI / 2.0)) *
                            (1.0 - 0.75 * std::pow(std::max((part - 0.3) / 0.7, 0.0), 1.6));
        const double widest = std::max(skin.widest, skin.wide * skin.least / place.pixels);
        const double width = skin.isPainted ? std::min(skin.wide * length, widest) * leaf
                                            : skin.pen * (1.0 - (1.0 - kTip) * part) / place.pixels;
        hair->points.push_back({p, skin.fromWorld.Transform(p) * skin.scale, width});
        p += way * (length / kPieces);
        way = (way + place.way * kBend).GetNormalized();
    }
    hair->hasWidths = true;
    hair->style = skin.style;
    hair->primId = skin.instance->mesh->placement.primId;
    hair->instanceId = skin.instance->index;
    hair->elementId = place.face;
    hair->key = place.key;
    hair->color = hair->mixColor = {};
    hair->isFilling = skin.isPainted;
    hair->usual = skin.isPainted ? skin.pen : 0.0;
    hair->clear = skin.isPainted ? skin.clear : 0.0;
    hair->skin = skin.number;
    if (!skin.isPainted)
        return;
    // No two strokes are mixed quite alike, as those of paint on a surface: some are warmer and some cooler.
    constexpr int kHues = 4;
    const GfVec3f hues[kHues] = {GfVec3f(1.0f), GfVec3f(1.12f, 0.98f, 0.86f), GfVec3f(0.9f, 1.0f, 1.14f),
                                 GfVec3f(1.08f, 1.06f, 1.02f)};
    const GfVec3f hue = GfVec3f(1.0f) + (hues[std::min(int(number(5) * kHues), kHues - 1)] - GfVec3f(1.0f)) * float(skin.variety);
    const double light = std::clamp(place.light + skin.variety * (kToneVariety * (number(6) - 0.5) +
                                                                  (number(7) < kBright ? kBrighter : 0.0)), 0.0, 1.0);
    const GfVec3f lit = GfCompMult(litPaint(place.color, float(light)), hue);
    hair->color = GfVec3f(std::min(lit[0], 1.0f), std::min(lit[1], 1.0f), std::min(lit[2], 1.0f));
    if (!skin.hasMixColor)
        hair->mixColor = litPaint(place.color, float(std::min(light + 0.17, 1.0)));
}

// Cuts painted strokes into pieces and adds them, the farthest first.
void lay(const Strokes& painted, Strokes* strokes)
{
    struct Piece
    {
        size_t stroke, begin, end;
        float depth;
        uint32_t chance;
    };
    std::vector<Piece> pieces;
    for (size_t s = 0; s < painted.strokes.size(); ++s)
    {
        const Stroke& stroke = painted.strokes[s];
        const size_t steps = stroke.end - stroke.begin - 1;
        const size_t cuts = std::clamp(kCuts, size_t(1), steps);
        for (size_t c = 0; c < cuts; ++c)
        {
            Piece piece{s, stroke.begin + c * steps / cuts, stroke.begin + (c + 1) * steps / cuts + 1, 0.0f, 0u};
            for (size_t i = piece.begin; i < piece.end; ++i)
                piece.depth += painted.points[i].depth / float(piece.end - piece.begin);
            // Of two that are as far away, the same one is first in every picture.
            piece.chance = scramble(stroke.brush);
            pieces.push_back(piece);
        }
    }
    std::stable_sort(pieces.begin(), pieces.end(), [&](const Piece& a, const Piece& b) {
        return a.depth != b.depth ? a.depth > b.depth : a.chance < b.chance;
    });
    const size_t base = strokes->strokes.size();
    for (const Piece& piece : pieces)
    {
        Stroke stroke = painted.strokes[piece.stroke];
        if (piece.begin > stroke.begin)
            stroke.ends[0] = kEndCut;
        if (piece.end < stroke.end)
            stroke.ends[1] = kEndCut;
        stroke.begin = strokes->points.size();
        strokes->points.insert(strokes->points.end(), painted.points.begin() + std::ptrdiff_t(piece.begin),
                               painted.points.begin() + std::ptrdiff_t(piece.end));
        stroke.end = strokes->points.size();
        stroke.line = base + piece.stroke;
        strokes->strokes.push_back(stroke);
    }
}

// The styles of painted fur, by the path of what each prim says of its own: -1 shows nothing.
using Brushes = std::map<SdfPath, int>;

// What painted fur is drawn with. False if its style shows nothing.
bool paint(const FurEdits& says, Brushes* brushes, StyleTable* styles, Skin* skin)
{
    // Flat paint that covers. A brush that runs out would do so on every piece of a stroke.
    LineStyle pen;
    pen.medium = Medium::kOil;
    pen.oil.load = 1.6f;
    pen.oil.bristles = 0.12f;
    pen.oil.relief = pen.oil.gloss = pen.oil.runOut = pen.oil.mix = 0.0f;
    pen = steady(styles->edited(pen, says.style));
    // The strokes have their own widths.
    pen.width = float(kBrush * styles->scale());
    const auto [known, isNew] = brushes->emplace(says.style, -1);
    if (isNew && pen.show && pen.opacity > 0.0f)
        known->second = styles->addArea(pen, kPaintOrder);
    if (known->second < 0)
        return false;
    skin->style = known->second;
    skin->pen = double(pen.width);
    if (styles->says(says.style, &StyleEdits::color))
        skin->pigment = pen.color;
    skin->hasMixColor = styles->says(says.style, &StyleEdits::mixColor);
    skin->least = kLeastPaint * styles->scale();
    skin->cover = std::max(double(says.cover.value_or(kUsualFurCover)), 0.0);
    skin->wide = std::max(double(says.width.value_or(kUsualFurWidth)), kNarrowest);
    const double widest = double(says.widest.value_or(0.0f));
    skin->widest = widest > 0.0 ? widest * skin->scale : 1e30;
    skin->densest = skin->cover / (kLeaf * skin->wide * skin->least * skin->least);
    skin->variety = std::max(double(says.variety.value_or(kUsualFurVariety)), 0.0);
    skin->shade = std::clamp(double(says.shade.value_or(kUsualFurShade)), 0.0, 1.0);
    skin->soft = std::max(double(says.soft.value_or(kUsualFurSoft)), 0.0);
    skin->clear = 1.0 - std::clamp(double(says.overlap.value_or(kUsualFurOverlap)), 0.0, 1.0);
    return true;
}

}  // namespace

bool addTufts(const Scene& scene, const Frame& frame, const std::function<bool()>& cancelled, StyleTable* styles,
              Strokes* strokes, TuftStats* stats)
{
    *stats = {};
    std::vector<Skin> skins;
    Brushes brushes;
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
        skin.scale = std::cbrt(size);
        skin.isPainted = binding.fur.fur == SurfaceFur::kPaint;
        if (skin.isPainted)
        {
            if (!paint(binding.fur, &brushes, styles, &skin))
                continue;
        }
        else
        {
            skin.style = styles->add(pen) + StyleTable::index(kLineAuthored, false);
            if (!styles->draws(skin.style))
                continue;
            skin.pen = double(styles->styles()[size_t(skin.style)].width);
        }
        skin.spacing = binding.fur.spacing.value_or(kUsualFurSpacing);
        skin.shadow = binding.fur.shadow.value_or(kUsualFurShadow);
        // Without the shadow there is the rim and nothing else.
        skin.rest = HairDrawer::kRest * std::min(double(skin.shadow) / double(kUsualFurShadow), 1.0);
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
    Strokes painted;  // of all skins, which are laid together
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
        const double least = skin.isPainted ? skin.least : kLeastLength * styles->scale();
        if (!drawHairs(places.size(),
                       [&](size_t i, HairStrokes* drawn) {
                           thread_local Hair hair;
                           grow(skin, places[i], least, &hair);
                           hairs.draw(hair, drawn);
                       },
                       cancelled, skin.isPainted ? &painted : strokes, &stats->strokes))
            return false;
    }
    lay(painted, strokes);
    return !cancelled();
}

}  // namespace usdcc_npr
