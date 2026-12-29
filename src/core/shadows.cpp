#include "core/shadows.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>
#include <tuple>

using namespace pxr;

namespace usdcc_npr {

namespace {

constexpr double kTileSize = 16.0;
// What is added to a triangle's box, in pixels, for the rounding of the projection.
constexpr double kBoxMargin = 0.05;
// What is left of a float's rounding where only doubles are involved, with room to spare.
constexpr double kDoubleRounding = 0x1p-24;
constexpr size_t kTrianglesPerTask = 4096;
// How many times the rounding of the points two triangles of a clear surface may be apart, where the way to the
// camera goes through both, and still be one sheet there.
constexpr double kSameSheet = 8.0;

// Which occluders a line has met: each can be in many tiles.
class Met
{
public:
    void clear(size_t count)
    {
        if (++_line == 0)
        {
            _lines.assign(_lines.size(), 0);
            _line = 1;
        }
        if (_lines.size() < count)
            _lines.resize(count, 0);
    }
    // Whether this is the first time.
    bool add(uint32_t i)
    {
        const bool isNew = _lines[i] != _line;
        _lines[i] = _line;
        return isNew;
    }

private:
    std::vector<uint32_t> _lines;  // the last line that met each
    uint32_t _line = 0;
};

// Puts the parts in order. Whether they leave nothing of the line.
bool coverAll(std::vector<std::pair<double, double>>* parts)
{
    std::sort(parts->begin(), parts->end());
    double reached = 0.0;
    for (const auto& part : *parts)
    {
        if (reached < part.first)
            return false;
        reached = std::max(reached, part.second);
    }
    return reached >= 1.0;
}

}  // namespace

Shadows::Shadows(const Scene& scene, const Frame& frame, double margin, const Mirror* mirror)
    : _scene(scene), _mirror(mirror), _worldToClip(frame.view * frame.projection), _window(frame.window)
{
    const GfMatrix4d viewToWorld = frame.view.GetInverse();
    const bool parallel = frame.projection[3][3] != 0.0;
    const GfVec4d row = viewToWorld.GetRow(parallel ? 2 : 3);
    _eye = GfVec4d(row[0], row[1], row[2], parallel ? 0.0 : 1.0);

    double width = _window.GetWidth() * margin + 2.0, height = _window.GetHeight() * margin + 2.0;
    _originX = _window.GetMinX() + 0.5 * (_window.GetWidth() - width);
    _originY = _window.GetMinY() + 0.5 * (_window.GetHeight() - height);
    if (mirror)
    {
        const GfVec2d size = (mirror->high() - mirror->low()) * 0.5;
        width = size[0] * _window.GetWidth() + 2.0;
        height = size[1] * _window.GetHeight() + 2.0;
        _originX = _window.GetMinX() + (mirror->low()[0] * 0.5 + 0.5) * _window.GetWidth() - 1.0;
        _originY = _window.GetMinY() + (mirror->low()[1] * 0.5 + 0.5) * _window.GetHeight() - 1.0;
    }
    _tilesX = std::max(int(std::ceil(width / kTileSize)), 1);
    _tilesY = std::max(int(std::ceil(height / kTileSize)), 1);

    struct Task
    {
        int instance;
        size_t begin, end;
    };
    std::vector<Task> tasks;
    const std::vector<Instance>& instances = scene.instances();
    for (size_t i = 0; i < instances.size(); ++i)
    {
        const size_t count = instances[i].mesh->triangles().size();
        for (size_t begin = 0; begin < count; begin += kTrianglesPerTask)
            tasks.push_back({int(i), begin, std::min(begin + kTrianglesPerTask, count)});
    }
    std::vector<std::vector<Occluder>> found(tasks.size());
    WorkParallelForN(tasks.size(), [&](size_t begin, size_t end) {
        for (size_t t = begin; t < end; ++t)
            for (size_t i = tasks[t].begin; i < tasks[t].end; ++i)
            {
                Corner corners[kMostCorners];
                const int count = _corners(instances[size_t(tasks[t].instance)], int(i), corners);
                if (count < 3)
                    continue;
                GfVec3d low(INFINITY), high(-INFINITY);
                for (int c = 0; c < count; ++c)
                {
                    const GfVec3d p = _pixel(_clip(corners[c].point));
                    for (int k = 0; k < 3; ++k)
                    {
                        low[k] = std::min(low[k], p[k]);
                        high[k] = std::max(high[k], p[k]);
                    }
                }
                if (high[0] + kBoxMargin < _originX || low[0] - kBoxMargin > _originX + width ||
                    high[1] + kBoxMargin < _originY || low[1] - kBoxMargin > _originY + height)
                    continue;
                found[t].push_back({tasks[t].instance, int(i), float(low[0] - kBoxMargin), float(low[1] - kBoxMargin),
                                    float(high[0] + kBoxMargin), float(high[1] + kBoxMargin),
                                    // Rounded towards the camera.
                                    std::nextafter(float(low[2]), -INFINITY),
                                    [&] {
                                        const ClearPart* const part =
                                            clearPartOf(instances[size_t(tasks[t].instance)], int(i));
                                        return !part ? 0.0f : part->map ? kByPlace : part->through;
                                    }()});
            }
    });
    for (const std::vector<Occluder>& part : found)
        _occluders.insert(_occluders.end(), part.begin(), part.end());
    _hasClear = std::any_of(_occluders.begin(), _occluders.end(), [](const Occluder& o) { return o.clear != 0.0f; });

    const auto forTiles = [&](const Occluder& o, auto&& use) {
        for (int y = _tileY(o.minY); y <= _tileY(o.maxY); ++y)
            for (int x = _tileX(o.minX); x <= _tileX(o.maxX); ++x)
                use(size_t(y) * size_t(_tilesX) + size_t(x));
    };
    _starts.assign(size_t(_tilesX) * size_t(_tilesY) + 1, 0);
    for (const Occluder& o : _occluders)
        forTiles(o, [&](size_t tile) { ++_starts[tile + 1]; });
    for (size_t i = 1; i < _starts.size(); ++i)
        _starts[i] += _starts[i - 1];
    _entries.resize(_starts.back());
    std::vector<size_t> next(_starts.begin(), _starts.end() - 1);
    for (size_t i = 0; i < _occluders.size(); ++i)
        forTiles(_occluders[i], [&](size_t tile) { _entries[next[tile]++] = uint32_t(i); });
    // From the camera on: a line then meets first what most likely hides all of it.
    WorkParallelForN(_starts.size() - 1, [&](size_t begin, size_t end) {
        for (size_t tile = begin; tile < end; ++tile)
            std::sort(_entries.begin() + std::ptrdiff_t(_starts[tile]),
                      _entries.begin() + std::ptrdiff_t(_starts[tile + 1]), [this](uint32_t x, uint32_t y) {
                          const float depthX = _occluders[x].minDepth, depthY = _occluders[y].minDepth;
                          return depthX != depthY ? depthX < depthY : x < y;
                      });
    });
}

int Shadows::_tileX(double x) const
{
    return std::clamp(int(std::floor((x - _originX) / kTileSize)), 0, _tilesX - 1);
}

int Shadows::_tileY(double y) const
{
    return std::clamp(int(std::floor((y - _originY) / kTileSize)), 0, _tilesY - 1);
}

GfVec4d Shadows::_clip(const GfVec3d& p) const
{
    return GfVec4d(p[0], p[1], p[2], 1.0) * _worldToClip;
}

GfVec3d Shadows::_pixel(const GfVec4d& clip) const
{
    return GfVec3d(_window.GetMinX() + (clip[0] / clip[3] * 0.5 + 0.5) * _window.GetWidth(),
                   _window.GetMinY() + (clip[1] / clip[3] * 0.5 + 0.5) * _window.GetHeight(), clip[2] / clip[3]);
}

int Shadows::_corners(const Instance& instance, int triangle, Corner corners[kMostCorners]) const
{
    const GfVec3i& v = instance.mesh->triangles()[size_t(triangle)];
    Corner all[3];
    double nearness[3];
    for (int i = 0; i < 3; ++i)
    {
        all[i].point = instance.transform.Transform(GfVec3d(instance.mesh->points()[size_t(v[i])]));
        const GfVec4d clip = _clip(all[i].point);
        all[i].w = clip[3];
        nearness[i] = clip[3] + clip[2];  // 0 at the near plane
    }
    int count = 0;
    for (int i = 0; i < 3; ++i)
    {
        const int j = (i + 1) % 3;
        if (nearness[i] > 0.0)
            corners[count++] = all[i];
        if ((nearness[i] > 0.0) != (nearness[j] > 0.0))
        {
            const double t = nearness[i] / (nearness[i] - nearness[j]);
            corners[count++] = {all[i].point * (1.0 - t) + all[j].point * t, all[i].w * (1.0 - t) + all[j].w * t};
        }
    }
    if (!_mirror || count < 3)
        return count;
    Corner before[4];
    double heights[4];
    for (int i = 0; i < count; ++i)
    {
        before[i] = corners[i];
        heights[i] = _mirror->height(corners[i].point) - _mirror->margin();
    }
    int left = 0;
    for (int i = 0; i < count; ++i)
    {
        const int j = (i + 1) % count;
        if (heights[i] > 0.0)
            corners[left++] = before[i];
        if ((heights[i] > 0.0) != (heights[j] > 0.0))
        {
            const double t = heights[i] / (heights[i] - heights[j]);
            corners[left++] = {before[i].point * (1.0 - t) + before[j].point * t,
                               before[i].w * (1.0 - t) + before[j].w * t};
        }
    }
    return left;
}

bool Shadows::_hides(const Occluder& occluder, const Corner& a, const Corner& b, const Faces& faces, double* from,
                     double* to) const
{
    Corner corners[kMostCorners];
    const Instance& instance = _scene.instances()[size_t(occluder.instance)];
    const int count = _corners(instance, occluder.triangle, corners);
    if (count < 3)
        return false;
    const auto toEye = [this](const GfVec3d& p) {
        return GfVec3d(_eye[0], _eye[1], _eye[2]) - p * _eye[3];
    };

    *from = 0.0;
    *to = 1.0;
    // Keeps where a value that goes evenly from `atA` to `atB` is above 0.
    const auto cut = [&](double atA, double atB) {
        if (atA <= 0.0 && atB <= 0.0)
            return false;
        if (atA < 0.0)
            *from = std::max(*from, atA / (atA - atB));
        else if (atB < 0.0)
            *to = std::min(*to, atA / (atA - atB));
        return *from < *to;
    };

    // Behind the triangle, by more than rounding can explain.
    const GfVec3d origin = corners[0].point;
    GfVec3d normal = GfCross(corners[1].point - origin, corners[2].point - origin);
    for (int i = 3; i < count; ++i)
        normal += GfCross(corners[i - 1].point - origin, corners[i].point - origin);
    if (normal.Normalize() == 0.0)
        return false;
    if (GfDot(normal, toEye(origin)) > 0.0)
        normal = -normal;
    const double rounding = std::max(_scene.instances()[size_t(faces.instance[0])].rounding,
                                     _scene.instances()[size_t(faces.instance[1])].rounding);
    const double touching = kRoundingSafety * (instance.rounding + rounding);
    if (!cut(GfDot(normal, a.point - origin) - touching, GfDot(normal, b.point - origin) - touching))
        return false;

    // And between the planes through the camera and the triangle's sides, or beyond them by no more
    // than rounding. An error looks larger the closer it is to the camera than the line.
    const bool isOwn = occluder.instance == faces.instance[0] || occluder.instance == faces.instance[1];
    const double margin = kRoundingSafety * (isOwn ? kDoubleRounding : 1.0);
    for (int i = 0; i < count; ++i)
    {
        const Corner& p = corners[i];
        const Corner& q = corners[(i + 1) % count];
        GfVec3d side = GfCross(q.point - p.point, toEye(p.point));
        if (side.Normalize() == 0.0)
            continue;  // the side points at the camera
        double inside = 0.0;
        for (int k = 0; k < count; ++k)
        {
            const double distance = GfDot(side, corners[k].point - p.point);
            if (std::abs(distance) > std::abs(inside))
                inside = distance;
        }
        // Seen edge-on: thinner than its rounding.
        if (std::abs(inside) <= margin * instance.rounding)
            return false;
        if (inside < 0.0)
            side = -side;
        const double scale = instance.rounding / std::min(p.w, q.w);
        if (!cut(GfDot(side, a.point - p.point) + margin * (scale * a.w + rounding),
                 GfDot(side, b.point - p.point) + margin * (scale * b.w + rounding)))
            return false;
    }
    return true;
}

// Behind a flat triangle the way of a line is straight on the triangle too, and with that in the map. Only the pace is
// different: what is closer to the camera takes more of the triangle.
void Shadows::_look(const Occluder& occluder, const GfVec3d& a, const GfVec3d& b, double from, double to,
                    std::vector<ClearMap::Piece>* pieces) const
{
    const Instance& instance = _scene.instances()[size_t(occluder.instance)];
    const ClearPart& part = *clearPartOf(instance, occluder.triangle);
    const GfVec3i& v = instance.mesh->triangles()[size_t(occluder.triangle)];
    const GfVec2f* const corners = part.coordinates + 3 * size_t(occluder.triangle);
    const GfVec3d origin = instance.point(v[0]);
    const GfVec3d side1 = instance.point(v[1]) - origin, side2 = instance.point(v[2]) - origin;
    const GfVec3d normal = GfCross(side1, side2);
    const double area = GfDot(normal, normal);
    const GfVec2d map0(corners[0]), map1(corners[1]), map2(corners[2]);
    double toward[2];
    GfVec2d ends[2];
    for (int i = 0; i < 2; ++i)
    {
        // Where the way to the camera goes through it.
        const GfVec3d point = a + (b - a) * (i == 0 ? from : to);
        const GfVec3d toEye = GfVec3d(_eye[0], _eye[1], _eye[2]) - point * _eye[3];
        toward[i] = GfDot(normal, toEye);
        const GfVec3d place = point + toEye * (GfDot(normal, origin - point) / toward[i]) - origin;
        ends[i] = map0 + (map1 - map0) * (GfDot(GfCross(place, side2), normal) / area) +
                  (map2 - map0) * (GfDot(GfCross(side1, place), normal) / area);
    }
    // It would be seen edge-on.
    if (!(toward[0] * toward[1] > 0.0))
    {
        pieces->assign(1, {from, to, 0.0f});
        return;
    }
    part.map->cross(ends[0], ends[1], levelOf(instance, part), pieces);
    const auto onWay = [&](double onMap) {
        const double weight = onMap * toward[0];
        return from + (to - from) * weight / (weight + (1.0 - onMap) * toward[1]);
    };
    for (ClearMap::Piece& piece : *pieces)
        piece = {piece.from == 0.0 ? from : onWay(piece.from), piece.to == 1.0 ? to : onWay(piece.to), piece.through};
}

template <class Use, class Next>
void Shadows::_forOccluders(const GfVec3d& a, const GfVec3d& b, const Faces& faces, Use&& use, Next&& next) const
{
    const GfVec3d pixelA = _pixel(_clip(a)), pixelB = _pixel(_clip(b));
    const GfVec2d low(std::min(pixelA[0], pixelB[0]), std::min(pixelA[1], pixelB[1]));
    const GfVec2d high(std::max(pixelA[0], pixelB[0]), std::max(pixelA[1], pixelB[1]));
    const float maxDepth = std::nextafter(float(std::max(pixelA[2], pixelB[2])), INFINITY);

    thread_local Met met;
    met.clear(_occluders.size());
    // The tiles under the line, a row at a time.
    const GfVec3d along = pixelB - pixelA;
    for (int y = _tileY(low[1]); y <= _tileY(high[1]); ++y)
    {
        double x0 = low[0], x1 = high[0];
        if (std::abs(along[1]) > 1e-9)
        {
            const double bottom = _originY + y * kTileSize;
            const double t0 = std::clamp((bottom - pixelA[1]) / along[1], 0.0, 1.0);
            const double t1 = std::clamp((bottom + kTileSize - pixelA[1]) / along[1], 0.0, 1.0);
            x0 = std::min(pixelA[0] + along[0] * t0, pixelA[0] + along[0] * t1);
            x1 = std::max(pixelA[0] + along[0] * t0, pixelA[0] + along[0] * t1);
        }
        for (int x = _tileX(x0 - 0.01); x <= _tileX(x1 + 0.01); ++x)
        {
            const size_t tile = size_t(y) * size_t(_tilesX) + size_t(x);
            for (size_t i = _starts[tile]; i < _starts[tile + 1]; ++i)
            {
                const Occluder& o = _occluders[_entries[i]];
                if (o.minDepth > maxDepth)
                    break;  // and so are all that follow
                if (o.minX > high[0] || o.maxX < low[0] || o.minY > high[1] || o.maxY < low[1] ||
                    !met.add(_entries[i]))
                    continue;
                if ((o.instance == faces.instance[0] && o.triangle == faces.triangle[0]) ||
                    (o.instance == faces.instance[1] && o.triangle == faces.triangle[1]))
                    continue;
                if (!use(o))
                    return;
            }
            if (!next())
                return;
        }
    }
}

void Shadows::visible(const GfVec3d& a, const GfVec3d& b, const Faces& faces,
                      std::vector<std::pair<double, double>>* parts) const
{
    parts->clear();
    const Corner cornerA{a, _clip(a)[3]}, cornerB{b, _clip(b)[3]};
    thread_local std::vector<std::pair<double, double>> hidden;
    hidden.clear();
    thread_local std::vector<ClearMap::Piece> pieces;
    size_t before = 0;  // how many there were at the last tile
    bool isHidden = false;
    _forOccluders(
        a, b, faces,
        [&](const Occluder& o) {
            std::pair<double, double> part;
            if (o.clear > 0.0f || !_hides(o, cornerA, cornerB, faces, &part.first, &part.second))
                return true;
            if (o.clear == kByPlace)
            {
                _look(o, a, b, part.first, part.second, &pieces);
                for (const ClearMap::Piece& piece : pieces)
                    if (piece.through <= 0.0f)
                        hidden.push_back({piece.from, piece.to});
                return true;
            }
            isHidden = part.first <= 0.0 && part.second >= 1.0;
            hidden.push_back(part);
            return !isHidden;
        },
        [&] {
            // Many small triangles hide a line as well as a large one does.
            isHidden = hidden.size() > before && coverAll(&hidden);
            before = hidden.size();
            return !isHidden;
        });
    if (isHidden)
        return;
    std::sort(hidden.begin(), hidden.end());
    double reached = 0.0;
    for (const auto& part : hidden)
    {
        if (reached < part.first)
            parts->push_back({reached, part.first});
        reached = std::max(reached, part.second);
    }
    if (reached < 1.0)
        parts->push_back({reached, 1.0});
}

void Shadows::covers(const GfVec3d& a, const GfVec3d& b, const Faces& faces, std::vector<SightPart>* parts) const
{
    parts->clear();
    parts->push_back({0.0, 1.0, Sight()});
    if (!_hasClear)
        return;
    // A clear triangle and the part of the way that is behind it.
    struct Pane
    {
        double from, to;
        int instance;
        float clear;
        GfVec3d point, normal;  // its plane, with a normal one long
        double rounding;
    };
    thread_local std::vector<ClearMap::Piece> pieces;
    thread_local std::vector<Pane> panes;
    panes.clear();
    const Corner cornerA{a, _clip(a)[3]}, cornerB{b, _clip(b)[3]};
    _forOccluders(
        a, b, faces,
        [&](const Occluder& o) {
            Pane pane;
            if (o.clear == 0.0f || !_hides(o, cornerA, cornerB, faces, &pane.from, &pane.to))
                return true;
            const Instance& instance = _scene.instances()[size_t(o.instance)];
            const GfVec3i& v = instance.mesh->triangles()[size_t(o.triangle)];
            pane.instance = o.instance;
            pane.clear = o.clear;
            pane.point = instance.point(v[0]);
            pane.normal =
                GfCross(instance.point(v[1]) - pane.point, instance.point(v[2]) - pane.point).GetNormalized();
            pane.rounding = instance.rounding;
            if (o.clear != kByPlace)
            {
                panes.push_back(pane);
                return true;
            }
            _look(o, a, b, pane.from, pane.to, &pieces);
            for (const ClearMap::Piece& piece : pieces)
                if (piece.through > 0.0f)
                {
                    pane.from = piece.from;
                    pane.to = piece.to;
                    pane.clear = piece.through;
                    panes.push_back(pane);
                }
            return true;
        },
        [] { return true; });
    if (panes.empty())
        return;

    // In the order of the triangles, so that the parts are the same every time.
    std::sort(panes.begin(), panes.end(), [](const Pane& x, const Pane& y) {
        return std::tie(x.from, x.to, x.instance, x.clear) < std::tie(y.from, y.to, y.instance, y.clear);
    });
    thread_local std::vector<double> cuts;
    cuts.assign({0.0, 1.0});
    for (const Pane& pane : panes)
    {
        cuts.push_back(pane.from);
        cuts.push_back(pane.to);
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());

    // A clear surface that the way to the camera goes through, and where.
    struct Sheet
    {
        const Pane* pane;
        GfVec3d place;
    };
    thread_local std::vector<Sheet> met;
    parts->clear();
    const double rounding = std::max(_scene.instances()[size_t(faces.instance[0])].rounding,
                                     _scene.instances()[size_t(faces.instance[1])].rounding);
    size_t first = 0;  // of the panes that may still be before a part
    for (size_t i = 0; i + 1 < cuts.size(); ++i)
    {
        const double from = cuts[i], to = cuts[i + 1];
        const GfVec3d point = a + (b - a) * (0.5 * (from + to));
        const GfVec3d toEye = GfVec3d(_eye[0], _eye[1], _eye[2]) - point * _eye[3];
        Sight sight;
        met.clear();
        while (first < panes.size() && panes[first].to <= from)
            ++first;
        for (size_t k = first; k < panes.size() && panes[k].from <= from; ++k)
        {
            const Pane& pane = panes[k];
            if (pane.to < to)
                continue;
            // Where the way to the camera goes through it.
            const double toward = GfDot(pane.normal, toEye);
            const GfVec3d place =
                toward != 0.0 ? point + toEye * (GfDot(pane.normal, pane.point - point) / toward) : point;
            // Two triangles of a surface that touch there are one sheet.
            const double doubt = kSameSheet * kRoundingSafety * (pane.rounding + rounding);
            if (std::any_of(met.begin(), met.end(), [&](const Sheet& other) {
                    return other.pane->instance == pane.instance &&
                           isSameCrossing(other.place, other.pane->normal, place, pane.normal, doubt);
                }))
                continue;
            met.push_back({&pane, place});
            ++sight.panes;
            sight.through *= pane.clear;
        }
        if (!parts->empty() && parts->back().sight.panes == sight.panes && parts->back().sight.through == sight.through)
            parts->back().to = to;
        else
            parts->push_back({from, to, sight});
    }
}

}  // namespace usdcc_npr
