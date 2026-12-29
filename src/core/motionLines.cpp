#include "core/motionLines.h"

#include "core/visibility.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <unordered_map>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

constexpr double kBack = 2.5;      // pixels behind a point, where the test for the rear looks
constexpr double kPiece = 3.0;     // pixels from one point of a line to the next
constexpr double kShortest = 9.0;  // pixels of the reference: a shorter piece of a line is a speck
// The sine of the least angle between a line and the motion for which the line has a rear side.
constexpr double kAcross = 0.26;
// What follows a joint at least this much is a part of it.
constexpr float kPart = 0.5f;
// The ids of the meshes that are drawn again, while their lines are found. No prim has one this high.
constexpr int kFirstCopyId = 0x40000000;

// A number from 0 to 1 that follows from two others.
double chance(uint64_t a, uint64_t b)
{
    uint64_t x = a * 0x9E3779B97F4A7C15ull + b + 0x632BE59BD9B4E019ull;
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 31;
    return double(x >> 11) / double(1ull << 53);
}

// The point of a triangle that is nearest to `p`, as the weights of its corners.
GfVec3d nearestOn(const GfVec3d& a, const GfVec3d& b, const GfVec3d& c, const GfVec3d& p)
{
    const GfVec3d ab = b - a, ac = c - a, ap = p - a;
    const double d1 = GfDot(ab, ap), d2 = GfDot(ac, ap);
    if (d1 <= 0.0 && d2 <= 0.0)
        return GfVec3d(1.0, 0.0, 0.0);
    const GfVec3d bp = p - b;
    const double d3 = GfDot(ab, bp), d4 = GfDot(ac, bp);
    if (d3 >= 0.0 && d4 <= d3)
        return GfVec3d(0.0, 1.0, 0.0);
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0)
        return GfVec3d(1.0 - d1 / (d1 - d3), d1 / (d1 - d3), 0.0);
    const GfVec3d cp = p - c;
    const double d5 = GfDot(ab, cp), d6 = GfDot(ac, cp);
    if (d6 >= 0.0 && d5 <= d6)
        return GfVec3d(0.0, 0.0, 1.0);
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0)
        return GfVec3d(1.0 - d2 / (d2 - d6), 0.0, d2 / (d2 - d6));
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0.0 && d4 - d3 >= 0.0 && d5 - d6 >= 0.0)
    {
        const double w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return GfVec3d(0.0, 1.0 - w, w);
    }
    const double v = vb / (va + vb + vc), w = vc / (va + vb + vc);
    return GfVec3d(1.0 - v - w, v, w);
}

struct Screen
{
    GfMatrix4d worldToClip, clipToWorld;
    GfRect2i window;
    GfVec3d eye;
    bool hasPerspective;

    explicit Screen(const Frame& frame)
        : worldToClip(frame.view * frame.projection), clipToWorld(worldToClip.GetInverse()), window(frame.window),
          eye(frame.view.GetInverse().ExtractTranslation()), hasPerspective(frame.projection[3][3] == 0.0)
    {
    }
    // Pixels and depth, and the distance that divides them. False behind the camera.
    bool project(const GfVec3d& world, GfVec2d* pixels, double* depth, double* w) const
    {
        const GfVec4d clip = GfVec4d(world[0], world[1], world[2], 1.0) * worldToClip;
        if (clip[3] <= 1e-9)
            return false;
        *pixels = GfVec2d(window.GetMinX() + (clip[0] / clip[3] * 0.5 + 0.5) * window.GetWidth(),
                          window.GetMinY() + (clip[1] / clip[3] * 0.5 + 0.5) * window.GetHeight());
        *depth = clip[2] / clip[3] * 0.5 + 0.5;
        *w = clip[3];
        return true;
    }
    GfVec3d world(const GfVec2d& pixels, double depth) const
    {
        const GfVec4d ndc(2.0 * (pixels[0] - window.GetMinX()) / window.GetWidth() - 1.0,
                          2.0 * (pixels[1] - window.GetMinY()) / window.GetHeight() - 1.0, 2.0 * depth - 1.0, 1.0);
        const GfVec4d world = ndc * clipToWorld;
        return GfVec3d(world[0], world[1], world[2]) / world[3];
    }
    // Where the camera looks at a place from.
    GfVec3d from(const GfVec3d& world) const
    {
        if (hasPerspective)
            return eye;
        GfVec2d pixels;
        double depth, w;
        return project(world, &pixels, &depth, &w) ? this->world(pixels, 0.0) : eye;
    }
};

// The pixels of the picture that something covers, within a box around it.
struct Mask
{
    int x = 0, y = 0, width = 0, height = 0;  // from the window's corner
    std::vector<unsigned char> bits;

    bool has(int px, int py) const
    {
        px -= x;
        py -= y;
        return px >= 0 && py >= 0 && px < width && py < height && bits[size_t(py) * size_t(width) + size_t(px)] != 0;
    }
};

// The way a point has come.
struct Track
{
    std::vector<GfVec3d> way;  // in the world: at the frame, then one step earlier each. At least two.

    // Where the point was `steps` earlier: on a smooth curve through the places it is known to have had, and
    // straight on beyond the last of them.
    GfVec3d earlier(double steps) const
    {
        const int last = int(way.size()) - 1;
        if (steps >= last)
            return way[size_t(last)] + (way[size_t(last)] - way[size_t(last - 1)]) * (steps - last);
        if (steps <= 0.0)
            return way[0] + (way[0] - way[1]) * -steps;
        const int from = int(std::floor(steps));
        const double u = steps - from;
        const auto at = [&](int i) {
            if (i < 0)
                return way[0] * 2.0 - way[1];
            if (i > last)
                return way[size_t(last)] * 2.0 - way[size_t(last - 1)];
            return way[size_t(i)];
        };
        const GfVec3d p0 = at(from - 1), p1 = at(from), p2 = at(from + 1), p3 = at(from + 2);
        return (p1 * 2.0 + (p2 - p0) * u + (p0 * 2.0 - p1 * 5.0 + p2 * 4.0 - p3) * (u * u) +
                (p1 * 3.0 - p0 - p2 * 3.0 + p3) * (u * u * u)) * 0.5;
    }
};

// The place on a mesh that bends which a point goes with: on one of the triangles its motion has.
struct Hold
{
    GfVec3i corners = GfVec3i(0);
    GfVec3d weights = GfVec3d(0.0);
};

// An instance of a mesh that moves, and where it was.
struct Body
{
    int instance = 0;  // of the scene
    const Mesh* mesh = nullptr;
    const Motion* motion = nullptr;
    MotionKind kind = MotionKind::kNone;
    std::vector<GfMatrix4d> at;  // its place at the frame, then one step earlier each
    GfMatrix4d toMesh;           // the way back from the world at the frame
    bool bends = false;
    // The triangles of the motion's points, by their face.
    const std::vector<std::vector<int>>* faceTriangles = nullptr;
    double step = 1.0;
    int primId = -1, index = 0;
    int style = 0;  // the first of its styles
    size_t mask = 0;
};

// One of a body's multiples, with its lines yet to be found.
struct Copy
{
    std::shared_ptr<Mesh> mesh;
    size_t body;
    int back;  // which of the times: 0 for the nearest
};

class Drawing
{
public:
    Drawing(Scene& scene, const Frame& frame, const std::vector<int>& styleBases, StyleTable* styles)
        : _scene(scene), _frame(frame), _settings(frame.settings.motion.scaled(styles->scale())),
          _styleBases(styleBases), _styles(*styles), _screen(frame)
    {
        const std::vector<Instance>& instances = scene.instances();
        for (size_t i = 0; i < instances.size() && i < styleBases.size(); ++i)
        {
            const Instance& instance = instances[i];
            const Motion* const motion = instance.mesh->placement.motion.get();
            if (!motion || motion->instances.empty())
                continue;
            Body body;
            body.kind = motion->kind.value_or(_settings.kind);
            if (body.kind == MotionKind::kNone)
                continue;
            body.at.push_back(instance.transform);
            for (const std::vector<GfMatrix4d>& then : motion->instances)
                if (size_t(instance.index) < then.size())
                    body.at.push_back(then[size_t(instance.index)]);
            if (body.at.size() != motion->instances.size() + 1)
                continue;
            body.bends = motion->points.size() == body.at.size() && !motion->triangles.empty() &&
                         !motion->points[0].empty();
            for (const VtVec3fArray& points : motion->points)
                body.bends = body.bends && points.size() == motion->points[0].size();
            const auto moves = [&](const GfMatrix4d& then) { return then != body.at[0]; };
            if (!body.bends && std::none_of(body.at.begin() + 1, body.at.end(), moves))
                continue;
            body.instance = int(i);
            body.mesh = instance.mesh;
            body.motion = motion;
            body.toMesh = instance.transform.GetInverse();
            body.step = motion->step > 0.0 ? motion->step : 1.0;
            body.primId = instance.mesh->placement.primId;
            body.index = instance.index;
            body.style = styleBases[i];
            if (body.bends)
                body.faceTriangles = &_facesOf(*motion);
            _ofLine.emplace(std::make_pair(body.primId, body.index), _bodies.size());
            _bodies.push_back(std::move(body));
        }
        if (_bodies.empty())
            return;
        // Where the camera sees each body, or its figure, whatever else is before it.
        std::map<SdfPath, size_t> ofFigure;
        for (Body& body : _bodies)
        {
            const SdfPath& figure = body.motion->figure;
            const bool isFigure = !figure.IsEmpty() && (_settings.whole || body.kind == MotionKind::kMultiples);
            if (isFigure)
            {
                const auto [known, isNew] = ofFigure.emplace(figure, _masks.size());
                body.mask = known->second;
                if (!isNew)
                    continue;
                std::vector<const Instance*> members;
                for (const Instance& instance : instances)
                    if (const Motion* const motion = instance.mesh->placement.motion.get();
                        motion && motion->figure == figure)
                        members.push_back(&instance);
                _masks.push_back(_cover(members));
            }
            else
            {
                body.mask = _masks.size();
                _masks.push_back(_cover({&instances[size_t(body.instance)]}));
            }
        }
    }

    bool isEmpty() const { return _bodies.empty(); }

    // Adds the lines to the strokes, and leaves out the rear outlines if they stand for them.
    void addLines(Strokes* strokes, MotionStats* stats) const
    {
        const auto wants = [](const Body& body) { return body.kind == MotionKind::kLines; };
        if (std::none_of(_bodies.begin(), _bodies.end(), wants))
            return;
        Strokes result, added;
        for (const Stroke& stroke : strokes->strokes)
        {
            const StrokePoint* const first = strokes->points.data() + stroke.begin;
            const size_t count = stroke.end - stroke.begin;
            const Body* const body = StyleTable::isVisible(stroke.style) && !StyleTable::isUnder(stroke.style) &&
                                             StyleTable::drawOrder(stroke.style) % kLineTypeCount != kLineMotion
                                         ? _bodyOf(*first)
                                         : nullptr;
            if (!body || body->kind != MotionKind::kLines || count < 2)
            {
                _keep(stroke, first, count, false, false, &result);
                continue;
            }
            // A straight edge has points at its ends only, and those are corners, where rear and front meet.
            const std::vector<StrokePoint> points = _inPieces(first, count);
            stats->lines += _seed(*body, points.data(), points.size(), &added);
            if (!_settings.replace)
            {
                _keep(stroke, first, count, false, false, &result);
                continue;
            }
            // What is left of the stroke itself: its pieces that are no rear outline.
            const size_t pieces = points.size() - 1;
            std::vector<char> isRear(pieces, 0);
            for (size_t i = 0; i < pieces; ++i)
                isRear[i] = _isRear(*body, mix(points[i], points[i + 1], 0.5), GfVec2d(points[i + 1].p - points[i].p));
            for (size_t i = 0; i < pieces;)
            {
                size_t end = i;
                while (end < pieces && !isRear[end])
                    ++end;
                if (end > i)
                {
                    _keep(stroke, points.data() + i, end - i + 1, i > 0, end < pieces, &result);
                    stats->cut += end - i < pieces;
                }
                i = end + 1;
            }
        }
        _append(added, &result);
        *strokes = std::move(result);
    }

    // Adds the outlines of where bodies were. False when `cancelled` stopped it.
    bool addMultiples(const std::function<bool()>& cancelled, Strokes* strokes, MotionStats* stats)
    {
        std::vector<Copy> copies;
        for (size_t b = 0; b < _bodies.size(); ++b)
            if (_bodies[b].kind == MotionKind::kMultiples)
                _copy(b, &copies);
        if (copies.empty())
            return true;
        stats->multiples = copies.size();
        const int count = std::clamp(_settings.count, 1, 16);
        const int none = _styles.addNone();
        bool isWhole = true;
        for (int time = 0; time < count && isWhole; ++time)
        {
            // The meshes of one time come into the scene by themselves, once the lines of the rest are found,
            // and of the lines found then only theirs are kept.
            std::vector<std::shared_ptr<Mesh>> extras;
            std::vector<int> bases(_styleBases.size(), none);
            std::vector<const Copy*> shown;
            const float faint = 1.0f - float(time + 1) / float(count + 1);
            for (const Copy& copy : copies)
            {
                if (copy.back != time)
                    continue;
                copy.mesh->placement.primId = kFirstCopyId + int(shown.size());
                extras.push_back(copy.mesh);
                bases.push_back(_styles.addFaded(_bodies[copy.body].style, faint));
                shown.push_back(&copy);
            }
            if (extras.empty())
                continue;
            _scene.setExtras(std::move(extras));
            std::vector<Segment> segments;
            isWhole = _scene.commit(_frame, cancelled) && _scene.instances().size() == bases.size() &&
                      findSegments(_scene, _frame, _styles, bases, cancelled, &segments);
            if (!isWhole)
                break;
            Strokes found;
            joinSegments(segments, _styles, &found, _frame.settings.creaseAngle);
            Strokes kept;
            for (Stroke stroke : found.strokes)
            {
                const int id = found.points[stroke.begin].primId - kFirstCopyId;
                if (id < 0 || size_t(id) >= shown.size() || stroke.end - stroke.begin < 2)
                    continue;
                const Body& body = _bodies[shown[size_t(id)]->body];
                // It is drawn with the motion lines, under the lines of what is there now.
                stroke.style = stroke.style - StyleTable::drawOrder(stroke.style) % kLineTypeCount + kLineMotion;
                // Of a line, the runs that are not over the figure itself, which is drawn over its multiples.
                std::vector<StrokePoint> points =
                    _inPieces(found.points.data() + stroke.begin, stroke.end - stroke.begin);
                for (StrokePoint& point : points)
                {
                    point.primId = body.primId;
                    point.instanceId = body.index;
                }
                const Mask& figure = _masks[body.mask];
                size_t begin = 0;
                for (size_t at = 0; at <= points.size(); ++at)
                    if (at == points.size() || _has(figure, GfVec2d(points[at].p)))
                    {
                        if (at - begin > 1)
                            _keep(stroke, points.data() + begin, at - begin, begin > 0, at < points.size(), &kept);
                        begin = at + 1;
                    }
            }
            _append(kept, strokes);
        }
        // As it was, for what looks at the scene after the lines are found.
        _scene.setExtras({});
        return isWhole && _scene.commit(_frame, cancelled);
    }

private:
    const std::vector<std::vector<int>>& _facesOf(const Motion& motion)
    {
        const auto [known, isNew] = _faces.emplace(&motion, std::vector<std::vector<int>>());
        if (isNew)
            for (size_t t = 0; t < motion.triangles.size(); ++t)
            {
                const int face = t < motion.triangleFaces.size() ? motion.triangleFaces[t] : int(t);
                if (face < 0)
                    continue;
                if (size_t(face) >= known->second.size())
                    known->second.resize(size_t(face) + 1);
                known->second[size_t(face)].push_back(int(t));
            }
        return known->second;
    }

    const Body* _bodyOf(const StrokePoint& point) const
    {
        const auto found = _ofLine.find(std::make_pair(point.primId, point.instanceId));
        return found == _ofLine.end() ? nullptr : &_bodies[found->second];
    }

    // The points of a stroke, and more between them so that no two are far apart.
    static std::vector<StrokePoint> _inPieces(const StrokePoint* points, size_t count)
    {
        std::vector<StrokePoint> result;
        for (size_t i = 0; i < count; ++i)
        {
            if (i > 0)
            {
                const int parts = int(std::ceil((points[i].p - points[i - 1].p).GetLength() / kPiece));
                for (int part = 1; part < parts; ++part)
                    result.push_back(mix(points[i - 1], points[i], double(part) / parts));
            }
            result.push_back(points[i]);
        }
        return result;
    }

    // Appends a part of a stroke, cut off at the ends that say so.
    static void _keep(const Stroke& stroke, const StrokePoint* points, size_t count, bool cutStart, bool cutEnd,
                      Strokes* result)
    {
        Stroke piece = stroke;
        piece.begin = result->points.size();
        result->points.insert(result->points.end(), points, points + count);
        piece.end = result->points.size();
        if (cutStart || cutEnd)
            piece.closed = false;
        if (cutStart)
            piece.ends[0] = kEndCut;
        if (cutEnd)
            piece.ends[1] = kEndCut;
        float distance = 0.0f;
        for (size_t i = piece.begin; i < piece.end; ++i)
        {
            if (i > piece.begin)
                distance += (result->points[i].p - result->points[i - 1].p).GetLength();
            if (cutStart)
                result->points[i].distance = distance;
        }
        result->strokes.push_back(piece);
    }

    // Appends strokes as lines of their own.
    static void _append(const Strokes& added, Strokes* result)
    {
        size_t line = 0;
        for (const Stroke& stroke : result->strokes)
            line = std::max(line, stroke.line + 1);
        for (Stroke stroke : added.strokes)
        {
            const size_t shift = result->points.size() - stroke.begin;
            result->points.insert(result->points.end(), added.points.begin() + ptrdiff_t(stroke.begin),
                                  added.points.begin() + ptrdiff_t(stroke.end));
            stroke.begin += shift;
            stroke.end += shift;
            stroke.line = line++;
            result->strokes.push_back(stroke);
        }
    }

    // The way a place on a body has come: where it is at the frame, given in the world, and where it was at
    // each time before. On a body that bends the place lies on or near `face`: a line of a smooth surface is a
    // little off the faces that the scene has. So it moves as the nearest place on them does.
    Track _track(const Body& body, const GfVec3d& world, int face, Hold* hold = nullptr) const
    {
        Track track{{world}};
        const GfVec3d local = body.toMesh.Transform(world);
        if (!body.bends)
        {
            for (size_t step = 1; step < body.at.size(); ++step)
                track.way.push_back(body.at[step].Transform(local));
            return track;
        }
        const Motion& motion = *body.motion;
        double best = 1e300;
        Hold nearest;
        const VtVec3fArray& points = motion.points[0];
        const auto look = [&](int t) {
            const GfVec3i& triangle = motion.triangles[size_t(t)];
            for (int i = 0; i < 3; ++i)
                if (triangle[i] < 0 || size_t(triangle[i]) >= points.size())
                    return;
            const GfVec3d a(points[size_t(triangle[0])]), b(points[size_t(triangle[1])]), c(points[size_t(triangle[2])]);
            const GfVec3d w = nearestOn(a, b, c, local);
            const double distance = (a * w[0] + b * w[1] + c * w[2] - local).GetLengthSq();
            if (distance < best)
            {
                best = distance;
                nearest = {triangle, w};
            }
        };
        if (face >= 0 && size_t(face) < body.faceTriangles->size())
            for (const int t : (*body.faceTriangles)[size_t(face)])
                look(t);
        // A line where two bodies meet is named after a face of the other one.
        const GfVec3d size = body.mesh->extent();
        const double reach = 0.02 * std::max({size[0], size[1], size[2]});
        if (best > reach * reach)
            for (size_t t = 0; t < motion.triangles.size(); ++t)
                look(int(t));
        if (hold)
            *hold = nearest;
        if (best >= 1e300)
        {
            track.way.resize(body.at.size(), world);
            return track;
        }
        const auto onFaces = [&](size_t step) {
            GfVec3d place(0.0);
            for (int i = 0; i < 3; ++i)
                place += GfVec3d(motion.points[step][size_t(nearest.corners[i])]) * nearest.weights[i];
            return body.at[step].Transform(place);
        };
        const GfVec3d off = world - onFaces(0);
        for (size_t step = 1; step < body.at.size(); ++step)
            track.way.push_back(onFaces(step) + off);
        return track;
    }

    Track _track(const Body& body, const StrokePoint& point) const
    {
        return _track(body, _screen.world(GfVec2d(point.p), point.depth), point.elementId);
    }

    // How far a point moves on screen in a frame, in pixels, and which way.
    GfVec2d _speed(const Body& body, const Track& track) const
    {
        GfVec2d now, before;
        double depth, w;
        if (!_screen.project(track.way[0], &now, &depth, &w) || !_screen.project(track.way[1], &before, &depth, &w))
            return GfVec2d(0.0);
        return (now - before) / body.step;
    }

    // The pixels whose middle a triangle of one of some instances covers.
    Mask _cover(const std::vector<const Instance*>& members) const
    {
        const GfVec2d corner(_screen.window.GetMinX(), _screen.window.GetMinY());
        std::vector<std::vector<GfVec2d>> pixels(members.size());
        std::vector<std::vector<char>> isSeen(members.size());
        GfVec2d low(1e30), high(-1e30);
        for (size_t m = 0; m < members.size(); ++m)
            for (const GfVec3f& point : members[m]->mesh->points())
            {
                GfVec2d at(0.0);
                double depth, w;
                isSeen[m].push_back(_screen.project(members[m]->transform.Transform(GfVec3d(point)), &at, &depth, &w));
                pixels[m].push_back(at - corner);
                if (!isSeen[m].back())
                    continue;
                for (int i = 0; i < 2; ++i)
                {
                    low[i] = std::min(low[i], at[i] - corner[i]);
                    high[i] = std::max(high[i], at[i] - corner[i]);
                }
            }
        Mask mask;
        mask.x = std::max(0, int(std::floor(std::min(low[0], 1e9))));
        mask.y = std::max(0, int(std::floor(std::min(low[1], 1e9))));
        mask.width = std::max(0, std::min(_screen.window.GetWidth(), int(std::ceil(std::max(high[0], -1e9)))) - mask.x);
        mask.height =
            std::max(0, std::min(_screen.window.GetHeight(), int(std::ceil(std::max(high[1], -1e9)))) - mask.y);
        mask.bits.assign(size_t(mask.width) * size_t(mask.height), 0);
        if (mask.bits.empty())
            return mask;
        const auto side = [](const GfVec2d& a, const GfVec2d& b, const GfVec2d& p) {
            return (b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0]);
        };
        for (size_t m = 0; m < members.size(); ++m)
            for (const GfVec3i& triangle : members[m]->mesh->triangles())
            {
                if (!isSeen[m][size_t(triangle[0])] || !isSeen[m][size_t(triangle[1])] || !isSeen[m][size_t(triangle[2])])
                    continue;
                const GfVec2d& a = pixels[m][size_t(triangle[0])];
                const GfVec2d& b = pixels[m][size_t(triangle[1])];
                const GfVec2d& c = pixels[m][size_t(triangle[2])];
                const int x0 = std::max(mask.x, int(std::ceil(std::min({a[0], b[0], c[0]}) - 0.5)));
                const int x1 = std::min(mask.x + mask.width - 1, int(std::floor(std::max({a[0], b[0], c[0]}) - 0.5)));
                const int y0 = std::max(mask.y, int(std::ceil(std::min({a[1], b[1], c[1]}) - 0.5)));
                const int y1 = std::min(mask.y + mask.height - 1, int(std::floor(std::max({a[1], b[1], c[1]}) - 0.5)));
                for (int y = y0; y <= y1; ++y)
                    for (int x = x0; x <= x1; ++x)
                    {
                        const GfVec2d p(x + 0.5, y + 0.5);
                        const double u = side(b, c, p), v = side(c, a, p), w = side(a, b, p);
                        if ((u >= 0.0 && v >= 0.0 && w >= 0.0) || (u <= 0.0 && v <= 0.0 && w <= 0.0))
                            mask.bits[size_t(y - mask.y) * size_t(mask.width) + size_t(x - mask.x)] = 1;
                    }
            }
        return mask;
    }

    bool _has(const Mask& mask, const GfVec2d& pixels) const
    {
        return mask.has(int(std::floor(pixels[0])) - _screen.window.GetMinX(),
                        int(std::floor(pixels[1])) - _screen.window.GetMinY());
    }

    // Whether the camera sees something of the body, or of its figure, at a place.
    bool _covers(const Body& body, const GfVec3d& world) const
    {
        GfVec2d pixels;
        double depth, w;
        return _screen.project(world, &pixels, &depth, &w) && _has(_masks[body.mask], pixels);
    }

    // Whether nothing is between a place and the camera.
    bool _isFree(const GfVec3d& world) const
    {
        return !_frame.settings.hideOccluded || _scene.firstHit(world, _screen.from(world)) >= 1.0;
    }

    // Whether a point of a line is on the outline of its body, on the side that the body comes from: a little
    // back along its way there is nothing of the body, and nothing before it. `along` is the way the line runs
    // there. A line that runs along the motion is neither rear nor front.
    bool _isRear(const Body& body, const StrokePoint& point, const GfVec2d& along) const
    {
        const Track track = _track(body, point);
        const GfVec2d way = _speed(body, track);
        const double speed = way.GetLength();
        if (speed < double(_settings.threshold))
            return false;
        const double across = std::abs(along[0] * way[1] - along[1] * way[0]);
        if (across < kAcross * along.GetLength() * speed)
            return false;
        const GfVec3d back = track.earlier(kBack / (speed * body.step));
        return !_covers(body, back) && _isFree(back);
    }

    // Walks along a stroke and starts a line wherever the next gap is used up. Gaps count across the motion:
    // where the outline runs along it, lines would lie on each other.
    size_t _seed(const Body& body, const StrokePoint* points, size_t count, Strokes* added) const
    {
        const LineStyle& style = _styles.styles()[size_t(body.style + StyleTable::index(kLineMotion, false))];
        // The same lines for the same piece of a mesh, whatever else is in the picture.
        const uint64_t key = (uint64_t(uint32_t(points[0].primId)) << 32 | uint32_t(points[0].elementId)) +
                             0x9E3779B9ull * uint64_t(uint32_t(points[0].instanceId)) + uint64_t(style.seed);
        uint64_t draw = 0;
        const auto random = [&] { return chance(key, draw++); };
        const double spacing = std::max(double(_settings.spacing), 0.5);  // no closer than pixels can show
        const int group = std::max(_settings.group, 1);
        const auto nextGap = [&](bool isBetweenGroups) {
            const double uneven = 1.0 + double(_settings.spacingDisarray) * (2.0 * random() - 1.0);
            return std::max(spacing * uneven * (isBetweenGroups ? double(_settings.groupSpacing) : 1.0), 0.5);
        };
        int left = 1 + int(random() * group);  // of this bundle
        double until = random() * spacing;
        size_t lines = 0;
        for (size_t i = 0; i + 1 < count; ++i)
        {
            const StrokePoint& a = points[i];
            const StrokePoint& b = points[i + 1];
            const GfVec2d speed = _speed(body, _track(body, a));
            if (speed.GetLength() < double(_settings.threshold))
                continue;
            const GfVec2d way = speed.GetNormalized();
            const GfVec2d along = GfVec2d(b.p) - GfVec2d(a.p);
            const double across = std::abs(along[0] * way[1] - along[1] * way[0]);
            double done = 0.0;
            while (done + until <= across)
            {
                done += until;
                const StrokePoint from = mix(a, b, done / across);
                if (_isRear(body, from, along))
                    lines += _draw(body, from, random(), random(), added);
                --left;
                until = nextGap(left == 0);
                if (left == 0)
                    left = 1 + int(random() * group);
            }
            until -= across - done;
        }
        return lines;
    }

    // One line from a point of the outline back along its way, in as many pieces as what hides it leaves.
    size_t _draw(const Body& body, const StrokePoint& from, double shorter, double thinner, Strokes* added) const
    {
        const int style = body.style + StyleTable::index(kLineMotion, false);
        if (!_styles.draws(style))
            return 0;
        const Track track = _track(body, from);
        const double speed = _speed(body, track).GetLength() * body.step;  // pixels a step
        if (speed <= 0.0)
            return 0;
        // Nothing at the threshold, so that lines grow as a body gets faster.
        const double frames = double(_settings.length) * (1.0 - double(_settings.lengthDisarray) * shorter) *
                              (1.0 - double(_settings.threshold) * body.step / speed);
        const double first = double(_settings.offset) / speed, last = first + frames / body.step;
        if (!(last > first))
            return 0;
        const int steps = std::clamp(int(std::ceil((last - first) * speed / kPiece)), 2, 4096);
        const double head =
            double(_styles.styles()[size_t(style)].width) * (1.0 - double(_settings.widthDisarray) * thinner);
        size_t pieces = 0;
        bool isOpen = false;
        Stroke piece{};
        for (int i = 0; i <= steps; ++i)
        {
            const double part = double(i) / steps;
            const GfVec3d at = track.earlier(first + (last - first) * part);
            GfVec2d pixels;
            double depth = 0.0, w = 1.0;
            // A line of a whole figure ends where it would run over the figure itself.
            const bool isOver = _settings.whole && _covers(body, at);
            const bool isSeen = !isOver && _screen.project(at, &pixels, &depth, &w) && depth > 0.0 && depth < 1.0 &&
                                _isFree(at);
            if (isSeen)
            {
                StrokePoint point = from;
                point.p = GfVec2f(pixels);
                point.depth = float(depth);
                // In with a short swell, out to a point.
                point.width = float(head * std::sqrt(std::min(part / 0.06, 1.0)) * std::pow(1.0 - part, 0.8));
                // What a hand does to the line goes with the place in the world.
                point.place = GfVec4d(at[0], at[1], at[2], 1.0) / (_screen.hasPerspective ? w : 1.0);
                point.turn = {};
                point.isSoft = false;
                point.round = kRoundNot;
                if (!isOpen)
                {
                    piece = Stroke{added->points.size(), 0, style, 0, false, false, false};
                    piece.ends[0] = i == 0 ? kEndPoint : kEndHidden;
                    point.distance = 0.0f;
                    isOpen = true;
                }
                else
                    point.distance = added->points.back().distance + (point.p - added->points.back().p).GetLength();
                added->points.push_back(point);
            }
            if (isOpen && (!isSeen || i == steps))
            {
                piece.end = added->points.size();
                piece.ends[1] = isSeen ? kEndPoint : kEndHidden;
                if (piece.end - piece.begin > 1 && double(added->points.back().distance) >= kShortest * _styles.scale())
                {
                    added->strokes.push_back(piece);
                    ++pieces;
                }
                else
                    added->points.resize(piece.begin);
                isOpen = false;
            }
            if (isOver)
                break;
        }
        return pieces;
    }

    // The meshes of a body's multiples: what is fast of it, where it was at each of their times. The rest would
    // lie on the body itself. Where joints say so, the parts that follow one of them and are fast as a whole.
    void _copy(size_t index, std::vector<Copy>* copies) const
    {
        const Body& body = _bodies[index];
        const Mesh& mesh = *body.mesh;
        const std::vector<GfVec3f>& points = mesh.points();
        const std::vector<GfVec3i>& triangles = mesh.triangles();
        if (triangles.empty())
            return;
        std::vector<int> faceOf(points.size(), -1);
        int faces = 0;
        for (size_t t = 0; t < triangles.size(); ++t)
        {
            const int face = std::max(mesh.triangleFaces()[t], 0);
            faces = std::max(faces, face + 1);
            for (int i = 0; i < 3; ++i)
                faceOf[size_t(triangles[t][i])] = face;
        }
        std::vector<Track> tracks(points.size());
        std::vector<Hold> holds(points.size());
        std::vector<double> speeds(points.size(), 0.0);
        for (size_t i = 0; i < points.size(); ++i)
        {
            if (faceOf[i] < 0)
                continue;
            tracks[i] = _track(body, body.at[0].Transform(GfVec3d(points[i])), faceOf[i], &holds[i]);
            speeds[i] = _speed(body, tracks[i]).GetLength();
        }
        // Which of the points each part has.
        std::vector<std::vector<char>> parts;
        if (body.motion->byParts)
            for (const std::vector<float>& weights : body.motion->parts)
            {
                std::vector<char> has(points.size(), 0);
                double speed = 0.0;
                size_t count = 0;
                for (size_t i = 0; i < points.size(); ++i)
                {
                    if (faceOf[i] < 0)
                        continue;
                    // Without a place on the mesh's own triangles, the point is one of them.
                    double weight = body.bends ? 0.0 : i < weights.size() ? double(weights[i]) : 0.0;
                    for (int c = 0; c < 3 && body.bends; ++c)
                        if (const size_t corner = size_t(holds[i].corners[c]); corner < weights.size())
                            weight += holds[i].weights[c] * double(weights[corner]);
                    if (weight < double(kPart))
                        continue;
                    has[i] = 1;
                    speed += speeds[i];
                    ++count;
                }
                if (count > 0 && speed / double(count) > double(_settings.threshold))
                    parts.push_back(std::move(has));
            }
        else
        {
            std::vector<char> has(points.size(), 0);
            for (size_t i = 0; i < points.size(); ++i)
                has[i] = speeds[i] > double(_settings.threshold);
            parts.push_back(std::move(has));
        }
        const int count = std::clamp(_settings.count, 1, 16);
        for (const std::vector<char>& has : parts)
        {
            // Whole faces only.
            std::vector<char> isKept(size_t(faces), 1);
            for (size_t t = 0; t < triangles.size(); ++t)
                for (int i = 0; i < 3; ++i)
                    if (!has[size_t(triangles[t][i])])
                        isKept[size_t(std::max(mesh.triangleFaces()[t], 0))] = 0;
            MeshInput input;
            std::vector<char> isUsed(points.size(), 0);
            for (size_t t = 0; t < triangles.size(); ++t)
            {
                const int face = std::max(mesh.triangleFaces()[t], 0);
                if (!isKept[size_t(face)])
                    continue;
                input.triangles.push_back(triangles[t]);
                input.triangleFaces.push_back(face);
                for (int i = 0; i < 3; ++i)
                    isUsed[size_t(triangles[t][i])] = 1;
            }
            if (input.triangles.empty())
                continue;
            for (int copy = 1; copy <= count; ++copy)
            {
                VtVec3fArray moved(points.begin(), points.end());
                const double steps = double(_settings.length) * copy / count / body.step;
                for (size_t i = 0; i < points.size(); ++i)
                    if (isUsed[i])
                        moved[i] = GfVec3f(body.toMesh.Transform(tracks[i].earlier(steps)));
                input.points = moved;
                const std::shared_ptr<Mesh> again = std::make_shared<Mesh>();
                again->build(input);
                const Placement& placement = mesh.placement;
                again->placement.instances = {body.at[0]};
                again->placement.styles = {StyleBinding()};
                again->placement.instanceStyles = {0};
                again->placement.renderTag = placement.renderTag;
                copies->push_back({again, index, copy - 1});
            }
        }
    }

    Scene& _scene;
    const Frame& _frame;
    const MotionSettings _settings;  // with lengths in pixels of this picture
    const std::vector<int>& _styleBases;
    StyleTable& _styles;
    Screen _screen;
    std::vector<Body> _bodies;
    std::map<std::pair<int, int>, size_t> _ofLine;  // by the ids its lines have
    std::unordered_map<const Motion*, std::vector<std::vector<int>>> _faces;
    std::vector<Mask> _masks;
};

}  // namespace

bool drawMotion(Scene& scene, const Frame& frame, const std::vector<int>& styleBases,
                const std::function<bool()>& cancelled, StyleTable* styles, Strokes* strokes, MotionStats* stats)
{
    *stats = {};
    Drawing drawing(scene, frame, styleBases, styles);
    if (drawing.isEmpty())
        return true;
    drawing.addLines(strokes, stats);
    if (cancelled())
        return false;
    return drawing.addMultiples(cancelled, strokes, stats);
}

}  // namespace usdcc_npr
