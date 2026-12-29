#include "core/surface.h"

#include <pxr/base/gf/math.h>

#include <algorithm>
#include <cmath>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

int sidesOf(int level) { return 8 << level; }

// Turns a profile into rings of points, and joins those by quads.
class Turner
{
public:
    Turner(MeshInput* out, int axis, int sides) : _out(out), _axis(axis), _sides(sides) {}

    // A profile from the bottom to the top. Its points are its own: at a place where two profiles meet
    // there is a sharp edge.
    void add(const std::vector<GfVec2d>& profile, int face)
    {
        std::vector<std::pair<int, bool>> rings;  // the first point, and whether that is all of it
        for (const GfVec2d& p : profile)
        {
            const bool tip = p[0] <= 0.0;
            rings.push_back({int(_points.size()), tip});
            for (int side = 0; side < (tip ? 1 : _sides); ++side)
                _points.push_back(_place(p, side));
        }
        for (size_t r = 0; r + 1 < rings.size(); ++r)
            for (int side = 0; side < _sides; ++side)
            {
                const auto point = [&](size_t ring, int s) {
                    return rings[ring].first + (rings[ring].second ? 0 : s % _sides);
                };
                const int a = point(r, side), b = point(r, side + 1), c = point(r + 1, side + 1), d = point(r + 1, side);
                const int polygon = _polygons++;
                if (a != b)
                    _triangle(a, b, c, face, polygon);
                if (c != d)
                    _triangle(a, c, d, face, polygon);
            }
    }

    void finish()
    {
        _out->points = VtVec3fArray(_points.begin(), _points.end());
        _out->triangles = VtVec3iArray(_triangles.begin(), _triangles.end());
        _out->smooth = true;
    }

private:
    GfVec3f _place(const GfVec2d& p, int side) const
    {
        // From the first eighth of the circle, so that opposite points are exactly opposite.
        const int quarter = _sides / 4, within = side % quarter;
        double x, y;
        if (2 * within <= quarter)
            x = std::cos(M_PI_2 * within / quarter), y = std::sin(M_PI_2 * within / quarter);
        else
            x = std::sin(M_PI_2 * (quarter - within) / quarter), y = std::cos(M_PI_2 * (quarter - within) / quarter);
        for (int q = side / quarter; q > 0; --q)
        {
            const double old = x;
            x = -y;
            y = old;
        }
        GfVec3f result;
        result[_axis] = float(p[1]);
        result[(_axis + 1) % 3] = float(p[0] * x);
        result[(_axis + 2) % 3] = float(p[0] * y);
        return result;
    }

    void _triangle(int a, int b, int c, int face, int polygon)
    {
        _triangles.push_back(GfVec3i(a, b, c));
        _out->triangleFaces.push_back(face);
        _out->trianglePolygons.push_back(polygon);
    }

    MeshInput* _out;
    int _axis, _sides, _polygons = 0;
    std::vector<GfVec3f> _points;
    std::vector<GfVec3i> _triangles;
};

// A part of a half circle around `center` on the axis, from `first` to `last` of its `count` pieces.
void addArc(double radius, double center, int first, int last, int count, std::vector<GfVec2d>* profile)
{
    for (int i = first; i <= last; ++i)
    {
        const double angle = M_PI * i / count;
        const bool pole = i == 0 || i == count;
        const double height = 2 * i == count ? 0.0 : -std::cos(angle);
        profile->push_back(GfVec2d(pole ? 0.0 : radius * std::sin(angle), center + radius * height));
    }
}

}  // namespace

RoundShape::RoundShape(Kind kind, int axis, double height, double bottomRadius, double topRadius)
    : _kind(kind), _axis(axis), _height(height), _bottomRadius(bottomRadius), _topRadius(topRadius)
{
}

bool RoundShape::operator==(const RoundShape& other) const
{
    return _kind == other._kind && _axis == other._axis && _height == other._height &&
           _bottomRadius == other._bottomRadius && _topRadius == other._topRadius;
}

GfRange3d RoundShape::bounds() const
{
    const double radius = std::max(_bottomRadius, _topRadius);
    GfVec3d low(-radius), high(radius);
    if (_kind != Kind::kSphere)
    {
        const bool capsule = _kind == Kind::kCapsule;
        low[_axis] = -0.5 * _height - (capsule ? _bottomRadius : 0.0);
        high[_axis] = 0.5 * _height + (capsule ? _topRadius : 0.0);
    }
    return GfRange3d(low, high);
}

double RoundShape::error(int level) const
{
    const double ofCircle = std::max(_bottomRadius, _topRadius) * (1.0 - std::cos(M_PI / sidesOf(level)));
    // The sides of a cylinder bend in one direction, those of a sphere in two.
    return _kind == Kind::kCylinder ? ofCircle : 2.0 * ofCircle;
}

MeshInput RoundShape::tessellate(int level, double) const
{
    MeshInput result;
    const int sides = sidesOf(level);
    Turner turner(&result, _axis, sides);
    const double top = 0.5 * _height, bottom = -top;
    std::vector<GfVec2d> profile;
    switch (_kind)
    {
    case Kind::kSphere:
        addArc(_bottomRadius, 0.0, 0, sides / 2, sides / 2, &profile);
        turner.add(profile, 0);
        break;
    case Kind::kCapsule:
        addArc(_bottomRadius, bottom, 0, sides / 4, sides / 2, &profile);
        addArc(_topRadius, top, sides / 4, sides / 2, sides / 2, &profile);
        turner.add(profile, 0);
        break;
    case Kind::kCylinder:
        turner.add({{_bottomRadius, bottom}, {_topRadius, top}}, 0);
        if (_bottomRadius > 0.0)
            turner.add({{0.0, bottom}, {_bottomRadius, bottom}}, 1);
        if (_topRadius > 0.0)
            turner.add({{_topRadius, top}, {0.0, top}}, 2);
        break;
    }
    turner.finish();
    return result;
}

MeshInput RoundShape::flatFaces() const
{
    // The ends of a cylinder, at a level where they are as good as round.
    MeshInput result = tessellate(5);
    if (_kind != Kind::kCylinder)
        return MeshInput();
    VtVec3iArray triangles;
    std::vector<int> faces;
    for (size_t t = 0; t < result.triangles.size(); ++t)
        if (result.triangleFaces[t] != 0)
        {
            triangles.push_back(result.triangles.AsConst()[t]);
            faces.push_back(result.triangleFaces[t]);
        }
    result.triangles = std::move(triangles);
    result.triangleFaces = std::move(faces);
    result.trianglePolygons.clear();
    result.smooth = false;
    return result;
}

}  // namespace usdcc_npr
