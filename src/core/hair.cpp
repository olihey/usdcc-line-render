#include "core/hair.h"

#include "core/noise.h"
#include "core/paint.h"

#include <pxr/base/gf/vec4d.h>
#include <pxr/base/work/loops.h>

#include <algorithm>
#include <atomic>
#include <cmath>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Hairs that one thread works on at a time. The same for every picture, so that the strokes come in the same order.
constexpr size_t kBlock = 256;
// Pixels, as lengths of a style are. A hair is nowhere thinner, and what is seen of it is not shorter.
constexpr double kThinnest = 0.4, kShortest = 1.5;
// Between two points of a hair a surface is looked for every so many pixels, but not more often than this.
constexpr double kLook = 4.0;
constexpr int kMostLooks = 64;
// And from the middle of a wide one to its border, where it has to be free too, in so many directions around it.
constexpr int kMostAcross = 3, kAround = 8;
// The part of the way from the camera that a surface may be before a place without hiding it: a hair starts on one.
constexpr double kOnSurface = 1e-4;
// How dark a place in a shadow is at least, and how much of a surface's projected size counts at its rim.
constexpr double kInShadow = 0.85, kLeastFacing = 0.35;
// The part that is wanted at the rim.
constexpr double kHairRim = 1.0;

double smoothStep(double from, double to, double x)
{
    return ease(std::clamp((x - from) / (to - from), 0.0, 1.0));
}

}  // namespace

HairCamera::HairCamera(const Frame& frame)
    : _window(frame.window), _view(frame.view), _projection(frame.projection), _toClip(frame.view * frame.projection),
      _fromClip(_toClip.GetInverse()), _hasPerspective(frame.projection[3][3] == 0.0), _pixel(pixelSize(frame))
{
    const GfMatrix4d fromView = frame.view.GetInverse();
    _eye = fromView.ExtractTranslation();
    _back = fromView.TransformDir(GfVec3d(0, 0, 1)).GetNormalized();
}

HairCamera::Seen HairCamera::at(const GfVec3d& world) const
{
    const GfVec4d clip = GfVec4d(world[0], world[1], world[2], 1.0) * _toClip;
    Seen seen;
    if (clip[3] <= 1e-12)
        return seen;
    seen.clip = GfVec2d(clip[0], clip[1]) / clip[3];
    seen.p = GfVec2f(float(_window.GetMinX() + (seen.clip[0] * 0.5 + 0.5) * _window.GetWidth()),
                     float(_window.GetMinY() + (seen.clip[1] * 0.5 + 0.5) * _window.GetHeight()));
    const double depth = clip[2] / clip[3];
    seen.depth = float(depth * 0.5 + 0.5);
    seen.distance = -_view.Transform(world)[2];
    seen.isInside = std::abs(seen.clip[0]) <= kGuard && std::abs(seen.clip[1]) <= kGuard && std::abs(depth) <= 1.0;
    return seen;
}

double HairCamera::distanceOf(double depth) const
{
    const double clip = 2.0 * depth - 1.0;
    return (_projection[3][2] - clip * _projection[3][3]) / (_projection[2][2] - clip * _projection[2][3]);
}

GfVec3d HairCamera::worldAt(const GfVec2f& p, double distance) const
{
    const double w = -distance * _projection[2][3] + _projection[3][3];
    const double z = (-distance * _projection[2][2] + _projection[3][2]) / w;
    return _fromClip.Transform(GfVec3d(2.0 * (double(p[0]) - _window.GetMinX()) / _window.GetWidth() - 1.0,
                                       2.0 * (double(p[1]) - _window.GetMinY()) / _window.GetHeight() - 1.0, z));
}

HairDrawer::HairDrawer(const Scene& scene, const Frame& frame, double scale)
    : _scene(scene), _camera(frame), _hides(frame.settings.hideOccluded), _scale(scale)
{
    const std::optional<GfVec3d>& light = frame.settings.markLight;
    const double length = light ? light->GetLength() : 0.0;
    _light = length > 0.0 && std::isfinite(length) ? *light / length
                                                   : frame.view.GetInverse().TransformDir(GfVec3d(kLight)).GetNormalized();
    const GfRange3d bounds = scene.bounds();
    _reach = bounds.IsEmpty() ? 0.0 : 2.0 * bounds.GetSize().GetLength();
}

double HairDrawer::most(double area, double distance, float spacing) const
{
    const double pixels = _camera.pixelsAt(distance), apart = std::max(double(spacing) * _scale, 1e-3);
    return area * pixels * pixels / (apart * apart);
}

double HairDrawer::mostPart(float shadow)
{
    return std::max(kHairRim, double(shadow)) + kRest;
}

double HairDrawer::part(const GfVec3d& root, const GfVec3d& normal, const Faces& faces, float shadow, double rest,
                        double* facing) const
{
    *facing = GfDot(normal, _camera.toEye(root));
    // Also a little behind the rim: what grows there stands out over it.
    const double rim = smoothStep(kFarthest, -0.15, *facing) * (1.0 - smoothStep(0.05, 0.5, *facing));
    double dark = 0.0;
    if (*facing > 0.0 && shadow > 0.0f)
    {
        dark = std::clamp(1.0 - 1.25 * GfDot(normal, _light), 0.0, 1.0);
        if (dark < kInShadow && faces.instance[0] >= 0 && _reach > 0.0 && _scene.shaded(root, root + _light * _reach, faces))
            dark = kInShadow;
        dark = std::pow(dark, 1.5);
    }
    const double weight = std::max(kHairRim * rim, double(shadow) * dark) + (*facing > 0.0 ? rest : 0.0);
    return weight * std::max(std::abs(*facing), kLeastFacing);
}

double HairDrawer::lightAt(const GfVec3d& root, const GfVec3d& normal, const Faces& faces, uint32_t key, int rays,
                           const Shadow& shadow) const
{
    // As the tone of marks: see Toner in surfaceTone.cpp.
    constexpr double kSun = 0.78, kSky = 0.34, kSunFade = 0.8, kSkyReach = 0.18 / 2.0, kGoldenAngle = 2.39996322972865332;
    // The places of a skin that are asked for the shadow on it, and how far off the skin one is for how far away it is,
    // so that a skin that is hollow there does not shade it.
    constexpr int kShadowLooks = 6;
    constexpr double kOffSkin = 0.25;
    double sun = std::max(GfDot(normal, _light), 0.0);
    if (sun > 0.0 && _reach > 0.0 && shadow.dark > 0.0)
    {
        const bool isWide = shadow.along.GetLengthSq() > 0.0 || shadow.aside.GetLengthSq() > 0.0;
        const int looks = isWide ? kShadowLooks : 1;
        int dark = 0;
        for (int i = 0; i < looks; ++i)
        {
            GfVec3d from = root;
            // The first one is the place itself, and the others are spread evenly along the skin.
            if (i > 0)
            {
                const double part = (double(i - 1) + unitOf(key, 20u + uint32_t(i), 0x51ed270bu)) / double(looks - 1);
                const GfVec3d to = shadow.along * part + shadow.aside * (unitOf(key, 40u + uint32_t(i), 0x51ed270bu) - 0.5);
                from += to + normal * (kOffSkin * to.GetLength());
            }
            dark += _scene.shaded(from, from + _light * _reach, faces) ? 1 : 0;
        }
        sun *= 1.0 - std::min(shadow.dark, 1.0) * double(dark) / double(looks);
    }
    double open = 1.0;
    if (rays > 0 && _reach > 0.0)
    {
        const GfVec3d other = std::abs(normal[2]) < 0.9 ? GfVec3d(0.0, 0.0, 1.0) : GfVec3d(1.0, 0.0, 0.0);
        const GfVec3d aside = GfCross(normal, other).GetNormalized(), across = GfCross(normal, aside);
        const double turn = 2.0 * M_PI * unitOf(key, 11u, 0x51ed270bu);
        int free = 0;
        for (int i = 0; i < rays; ++i)
        {
            const double part = (i + 0.5) / rays, out = std::sqrt(part), angle = turn + kGoldenAngle * i;
            const GfVec3d way = (aside * std::cos(angle) + across * std::sin(angle)) * out + normal * std::sqrt(1.0 - part);
            free += _scene.shaded(root, root + way * (kSkyReach * _reach), faces) ? 0 : 1;
        }
        open = double(free) / rays;
    }
    return std::clamp(kSun * std::pow(sun, kSunFade) + kSky * open, 0.0, 1.0);
}

bool HairDrawer::_sees(const GfVec3d& world, StrokeEnd* why) const
{
    const HairCamera::Seen seen = _camera.at(world);
    if (!seen.isInside)
    {
        *why = kEndCut;
        return false;
    }
    *why = kEndHidden;
    return !_hides || _scene.firstHit(_camera.start(seen), world) >= 1.0 - kOnSurface;
}

bool HairDrawer::_covers(const GfVec3d& world, int skin) const
{
    const HairCamera::Seen seen = _camera.at(world);
    if (!_hides || !seen.isInside)
        return false;
    const GfVec3d start = _camera.start(seen);
    // Nearly none has anything before it, and that is fast to say.
    if (!_scene.isHit(start, world, 1.0 - kOnSurface))
        return false;
    const int first = _scene.firstSeen(start, world).instance;
    return first >= 0 && first != skin;
}

void HairDrawer::draw(const Hair& hair, HairStrokes* found) const
{
    // A place on the hair: a point of it, or one between two that are far apart in the picture.
    struct Place
    {
        HairPoint on;
        bool isPoint = false;
        // Of a wide one that asks for it: so far around its middle it has to be free as well, to its side and along it,
        // as the brush is round. And at how many places on the way there it is asked, so that nothing small lies between.
        GfVec3d side{0.0}, ahead{0.0};
        int looks = 0;
        // Whether it is asked all around the place, and not only to its two sides: where the stroke ends nearer than it
        // is wide, so that the places before and after it do not ask for what lies along the stroke.
        bool isRound = true;
    };
    const auto mixed = [](const HairPoint& a, const HairPoint& b, double t) {
        return HairPoint{a.world + (b.world - a.world) * t, a.own + (b.own - a.own) * t, a.width + (b.width - a.width) * t};
    };
    thread_local std::vector<Place> places;
    places.clear();
    HairCamera::Seen before;
    for (const HairPoint& point : hair.points)
    {
        const HairCamera::Seen seen = _camera.at(point.world);
        if (!places.empty())
        {
            const HairPoint from = places.back().on;
            // So that something thin between two points of a wire hides it.
            const bool isKnown = seen.isInside && before.isInside;
            const int steps = isKnown ? std::min(int(double((seen.p - before.p).GetLength()) / (kLook * _scale)), kMostLooks)
                                      : kMostLooks / 4;
            for (int i = 1; i <= steps; ++i)
                places.push_back({mixed(from, point, double(i) / double(steps + 1)), false});
        }
        places.push_back({point, true});
        before = seen;
    }
    // A wide one is hidden also where something lies before the round of the brush around its middle.
    const bool isWide = hair.hasWidths && hair.clear > 0.0 && _hides;
    if (isWide)
    {
        thread_local std::vector<double> runs;
        runs.assign(places.size(), 0.0);
        for (size_t k = 1; k < places.size(); ++k)
            runs[k] = runs[k - 1] + (places[k].on.world - places[k - 1].on.world).GetLength();
        for (size_t k = 0; k < places.size(); ++k)
        {
            const GfVec3d& at = places[k].on.world;
            const GfVec3d along = places[std::min(k + 1, places.size() - 1)].on.world - places[k > 0 ? k - 1 : 0].on.world;
            const GfVec3d across = GfCross(_camera.toEye(at), along);
            const double length = across.GetLength();
            if (!(length > 0.0))
                continue;
            const double away = 0.5 * places[k].on.width * std::min(hair.clear, 1.0);
            places[k].side = across * (away / length);
            places[k].ahead = along.GetNormalized() * away;
            const HairCamera::Seen seen = _camera.at(at);
            const double pixels = seen.isInside ? away * _camera.pixelsAt(seen.distance) : 0.0;
            places[k].looks = std::clamp(int(std::ceil(pixels / (kLook * _scale))), 1, kMostAcross);
            places[k].isRound = away >= std::min(runs[k], runs.back() - runs[k]);
        }
    }
    const auto sees = [&](const GfVec3d& world, const GfVec3d& side, const GfVec3d& ahead, int looks, bool isEnd, StrokeEnd* why) {
        if (!_sees(world, why))
        {
            // Behind something else it ends flat: a round end would reach half its width over what hides it.
            if (isWide && *why == kEndHidden && _covers(world, hair.skin))
                *why = kEndCut;
            return false;
        }
        for (int i = looks; i >= 1; --i)
            for (int around = 0; around < kAround; around += isEnd ? 1 : kAround / 2)
            {
                const double angle = 2.0 * M_PI * (around + (isEnd ? 0.5 * (i % 2) : 0.0)) / kAround;
                const GfVec3d to = (side * std::cos(angle) + ahead * std::sin(angle)) * (double(i) / double(looks));
                if (_covers(world + to, hair.skin))
                {
                    *why = kEndCut;
                    return false;
                }
            }
        return true;
    };
    size_t shown = places.size();
    if (hair.reaches)
        while (shown > 0 && !hair.reaches(places[shown - 1].on.world))
            --shown;
    if (shown == 0)
        return;
    // The pen is at least as wide as its style where the hair starts, and gets thin as the hair does.
    const double pen = hair.hasWidths && places[0].on.width > 0.0 ? hair.pen / places[0].on.width : 0.0;

    size_t runStart = found->points.size();
    StrokeEnd startEnd = kEndPoint;
    bool isWhole = shown == places.size();
    const auto add = [&](const HairPoint& on) {
        const HairCamera::Seen seen = _camera.at(on.world);
        StrokePoint point;
        point.p = seen.p;
        point.depth = seen.depth;
        const double pixels = _camera.pixelsAt(seen.distance);
        point.width = float(std::max(hair.hasWidths ? on.width * std::max(pixels, pen) : hair.pen, kThinnest * _scale));
        if (hair.usual > 0.0)
            point.part = float(double(point.width) / hair.usual);
        const bool isFirst = found->points.size() == runStart;
        point.distance = isFirst ? 0.0f : found->points.back().distance + (seen.p - found->points.back().p).GetLength();
        point.primId = hair.primId;
        point.instanceId = hair.instanceId;
        point.elementId = hair.elementId;
        point.place = GfVec4d(on.own[0], on.own[1], on.own[2], 1.0) / _camera.divisor(seen.distance);
        found->points.push_back(point);
    };
    const auto end = [&](StrokeEnd why) {
        const size_t size = found->points.size() - runStart;
        if (size >= 2 && double(found->points.back().distance) >= kShortest * _scale)
        {
            Stroke stroke{runStart, found->points.size(), hair.style, 0, false, false, false};
            stroke.ends[0] = startEnd;
            stroke.ends[1] = why;
            stroke.brush = scramble(hair.key) | 1u;
            stroke.color = hair.color;
            stroke.mixColor = hair.mixColor;
            stroke.isFilling = hair.isFilling;
            found->strokes.push_back(stroke);
        }
        else
            found->points.resize(runStart);
        runStart = found->points.size();
    };
    bool wasSeen = false;
    StrokeEnd whyNot = kEndHidden;
    for (size_t k = 0; k < places.size(); ++k)
    {
        StrokeEnd why = kEndHidden;
        // Beyond what is left out there is nothing, and up to there it is not asked again.
        const bool isSeen = k < shown && sees(places[k].on.world, places[k].side, places[k].ahead, places[k].looks,
                                              places[k].isRound || k + 1 == shown, &why);
        if (k > 0 && isSeen != wasSeen)
        {
            // Where between the two places the hair comes into sight or leaves it.
            const Place& inside = places[isSeen ? k : k - 1];
            const Place& outside = places[isSeen ? k - 1 : k];
            const HairPoint& in = inside.on;
            const HairPoint& out = outside.on;
            const bool isLeftOut = !isSeen && k == shown;
            double a = 0.0, b = 1.0;
            for (int i = 0; i < 5; ++i)
            {
                const double middle = 0.5 * (a + b);
                const GfVec3d world = in.world + (out.world - in.world) * middle;
                StrokeEnd unused = kEndHidden;
                const GfVec3d side = inside.side + (outside.side - inside.side) * middle;
                const GfVec3d ahead = inside.ahead + (outside.ahead - inside.ahead) * middle;
                const int looks = std::max(inside.looks, outside.looks);
                ((isLeftOut ? hair.reaches(world) : sees(world, side, ahead, looks, true, &unused)) ? a : b) = middle;
            }
            if (isSeen)
                startEnd = whyNot;
            add(mixed(in, out, a));
        }
        if (isSeen)
        {
            if (k == 0)
                startEnd = kEndPoint;
            if (places[k].isPoint)
                add(places[k].on);
        }
        else
        {
            isWhole = false;
            whyNot = why;
            if (wasSeen)
                end(why);
        }
        wasSeen = isSeen;
    }
    const size_t strokesBefore = found->strokes.size();
    if (wasSeen)
        end(kEndPoint);
    // A curve that goes around, and all of which is seen, has no ends.
    if (hair.isClosed && isWhole && found->strokes.size() > strokesBefore)
        found->strokes.back().closed = true;
}

bool drawHairs(size_t count, const std::function<void(size_t, HairStrokes*)>& draw, const std::function<bool()>& cancelled,
               Strokes* strokes, size_t* made)
{
    std::atomic<bool> stopped{false};
    std::vector<HairStrokes> found((count + kBlock - 1) / kBlock);
    WorkParallelForN(found.size(), [&](size_t begin, size_t end) {
        for (size_t block = begin; block < end; ++block)
        {
            if (stopped || cancelled())
            {
                stopped = true;
                return;
            }
            const size_t last = std::min(count, (block + 1) * kBlock);
            for (size_t i = block * kBlock; i < last; ++i)
                draw(i, &found[block]);
        }
    });
    if (stopped)
        return false;
    for (const HairStrokes& part : found)
    {
        const size_t offset = strokes->points.size();
        strokes->points.insert(strokes->points.end(), part.points.begin(), part.points.end());
        for (Stroke stroke : part.strokes)
        {
            stroke.begin += offset;
            stroke.end += offset;
            stroke.line = strokes->strokes.size();
            strokes->strokes.push_back(stroke);
            ++*made;
        }
    }
    return true;
}

uint32_t hairKeyOf(const SdfPath& path)
{
    uint32_t key = 2166136261u;
    for (const char c : path.GetString())
        key = (key ^ uint32_t(uint8_t(c))) * 16777619u;
    return key;
}

}  // namespace usdcc_npr
