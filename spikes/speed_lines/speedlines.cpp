// Speed lines behind what moves, or a smear of it, from a stage at the frame and at the frames before it.
//   speedlines <stage> <frame> <out.png|out.svg> [<name>=<value>...]
// The lines of the frame come from the renderer. Then every object that moves gets lines behind its rear
// outline, each along the way one of its points has come. Or it is drawn long, with its rear behind on that way.
// The stage says which, for all or for a prim: `line:motion`. See README.md for the names.
//
// Of a stage it reads what the pictures need: meshes, cubes and spheres, posed by skeletons and blend shapes
// or not, subdivision, face subsets, and of the line styles their width, color, opacity, dashes, whether they
// show and what a hand does to them.
#include "core/hand.h"
#include "core/overlap.h"
#include "core/polygon.h"
#include "core/rasterizer.h"
#include "core/round.h"
#include "core/scene.h"
#include "core/stroke.h"
#include "core/subdivision.h"
#include "core/svg.h"
#include "core/visibility.h"

#include <pxr/base/gf/camera.h>
#include <pxr/base/gf/frustum.h>
#include <pxr/imaging/hio/image.h>
#include <pxr/imaging/pxOsd/meshTopology.h>
#include <pxr/imaging/pxOsd/tokens.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/camera.h>
#include <pxr/usd/usdGeom/cube.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/sphere.h>
#include <pxr/usd/usdGeom/subset.h>
#include <pxr/usd/usdGeom/xformable.h>
#include <pxr/usd/usdRender/settings.h>
#include <pxr/usd/usdSkel/animation.h>
#include <pxr/usd/usdSkel/bakeSkinning.h>
#include <pxr/usd/usdSkel/bindingAPI.h>
#include <pxr/usd/usdSkel/skeleton.h>
#include <pxr/usd/usdSkel/root.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

using namespace pxr;
using namespace ulr;

namespace {

// What is drawn for what moves.
enum class Motion
{
    kNone,   // nothing
    kLines,  // speed lines behind it
    kSmear,  // the body itself, drawn long: its rear lags behind and its front runs ahead
    kMultiples,  // the body again where it was before, each time fainter
};

bool readMotion(const std::string& name, Motion* motion)
{
    if (name == "none")
        *motion = Motion::kNone;
    else if (name == "lines")
        *motion = Motion::kLines;
    else if (name == "smear")
        *motion = Motion::kSmear;
    else if (name == "multiples")
        *motion = Motion::kMultiples;
    else
        return false;
    return true;
}

// The stage's settings come over these, and what the command line says comes over the stage's.
struct Options
{
    int width = 1280;           // of the picture, in pixels
    std::string camera;         // its path; the first one of the stage without
    Motion motion = Motion::kLines;
    int subframes = 1;          // times the stage is read at for each frame of a body's way
    double step = 1.0;          // frames from one of these times to the one before: 1 / subframes
    double length = 3.0;        // frames of its way that a line covers, a smear lags or multiples go back
    double lead = 0.0;          // frames that the front of a smear runs ahead
    int copies = 3;             // how many multiples
    double threshold = 4.0;     // pixels a frame: what is slower gets no lines
    double gap = 7.0;           // pixels from one line to the next, across the motion
    double gapDisarray = 0.6;   // how uneven that is, 0 to 1
    int group = 3;              // the most lines in a bundle
    double groupGap = 3.0;      // the gap between two bundles, in gaps
    double lengthDisarray = 0.6;
    double offset = 3.0;        // pixels between the outline and where a line starts
    double weight = 1.0;        // the width of a line where it starts, in widths of the outline
    double weightDisarray = 0.5;
    bool replace = false;       // whether the lines stand for the rear outline, which is left out
    bool whole = false;         // whether the meshes of one skeleton count as one body for what is rear
    double scale = 1.0;         // of all line widths
    std::string look = "plain";  // or "pen": the object's lines by hand
    std::vector<std::string> joints;  // the joints whose points smear or are drawn again; all points without
    std::set<std::string> given;  // the names that the command line has
};

bool never() { return false; }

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

// A mesh, or the faces of a prim that is none, as a mesh has them.
struct Shape
{
    VtVec3fArray points;
    Polygons polygons;
    TfToken scheme = PxOsdOpenSubdivTokens->none;
    std::vector<int> faceParts;
};

bool readShape(const UsdPrim& prim, UsdTimeCode time, Shape* shape)
{
    VtVec3fArray* points = &shape->points;
    Polygons* polygons = &shape->polygons;
    if (UsdGeomMesh mesh{prim})
    {
        TfToken orientation;
        mesh.GetPointsAttr().Get(points, time);
        mesh.GetFaceVertexCountsAttr().Get(&polygons->counts, time);
        mesh.GetFaceVertexIndicesAttr().Get(&polygons->indices, time);
        mesh.GetHoleIndicesAttr().Get(&polygons->holes, time);
        mesh.GetOrientationAttr().Get(&orientation, time);
        mesh.GetSubdivisionSchemeAttr().Get(&shape->scheme, time);
        polygons->leftHanded = orientation == UsdGeomTokens->leftHanded;
        const std::vector<UsdGeomSubset> subsets = UsdGeomSubset::GetAllGeomSubsets(mesh);
        if (!subsets.empty())
            shape->faceParts.assign(polygons->counts.size(), -1);
        for (size_t s = 0; s < subsets.size(); ++s)
        {
            VtIntArray faces;
            subsets[s].GetIndicesAttr().Get(&faces, time);
            for (const int face : faces)
                if (face >= 0 && size_t(face) < shape->faceParts.size())
                    shape->faceParts[size_t(face)] = int(s);
        }
        return !points->empty();
    }
    if (UsdGeomCube cube{prim})
    {
        double size = 2.0;
        cube.GetSizeAttr().Get(&size, time);
        const float h = float(0.5 * size);
        for (int i = 0; i < 8; ++i)
            points->push_back(GfVec3f(i & 1 ? h : -h, i & 2 ? h : -h, i & 4 ? h : -h));
        polygons->counts = VtIntArray(6, 4);
        polygons->indices = {0, 2, 3, 1, 4, 5, 7, 6, 0, 1, 5, 4, 2, 6, 7, 3, 0, 4, 6, 2, 1, 3, 7, 5};
        return true;
    }
    if (UsdGeomSphere sphere{prim})
    {
        double radius = 1.0;
        sphere.GetRadiusAttr().Get(&radius, time);
        const int rings = 32, sides = 64;
        points->push_back(GfVec3f(0.0f, float(-radius), 0.0f));
        for (int ring = 1; ring < rings; ++ring)
            for (int side = 0; side < sides; ++side)
            {
                const double up = M_PI * ring / rings - 0.5 * M_PI, around = 2.0 * M_PI * side / sides;
                points->push_back(GfVec3f(GfVec3d(std::cos(up) * std::cos(around), std::sin(up),
                                                  -std::cos(up) * std::sin(around)) * radius));
            }
        points->push_back(GfVec3f(0.0f, float(radius), 0.0f));
        const int top = int(points->size()) - 1;
        const auto at = [&](int ring, int side) { return 1 + (ring - 1) * sides + side % sides; };
        for (int side = 0; side < sides; ++side)
        {
            polygons->counts.push_back(3);
            for (const int index : {0, at(1, side + 1), at(1, side)})
                polygons->indices.push_back(index);
            for (int ring = 1; ring + 1 < rings; ++ring)
            {
                polygons->counts.push_back(4);
                for (const int index : {at(ring, side), at(ring, side + 1), at(ring + 1, side + 1), at(ring + 1, side)})
                    polygons->indices.push_back(index);
            }
            polygons->counts.push_back(3);
            for (const int index : {top, at(rings - 1, side), at(rings - 1, side + 1)})
                polygons->indices.push_back(index);
        }
        return true;
    }
    return false;
}

// An object at the frame and at the times before it.
struct Body
{
    std::shared_ptr<Mesh> mesh;
    std::vector<GfMatrix4d> at;  // its place at the frame, then one step earlier each
    std::vector<GfMatrix4d> ahead;  // and one step later each, for a smear whose front runs ahead
    std::vector<VtVec3fArray> pointsAhead;
    GfMatrix4d toMesh;           // the way back from the world at the frame
    // If its shape changes: its points at the same times, as the stage has them, and its faces as triangles.
    bool bends = false;
    std::vector<VtVec3fArray> points;
    VtVec3iArray triangles;
    std::vector<std::vector<int>> faceTriangles;
    int group = 0;  // bodies of one group are one for what is rear
    bool moves = false;
    Motion motion = Motion::kNone;
    bool lines = false;  // whether it gets speed lines: it moves, and that is its motion
    bool isCopy = false;  // one of another body's multiples
    // If joints are named for its motion: for each of them that it follows, how much each point does, 0 to 1.
    bool byJoints = false;
    std::vector<std::vector<float>> parts;
    StyleBinding binding;
    SdfPath motionStyle;  // what `line:motion:style` names, for it or a prim above
    int style = 0;        // the first style of its speed lines
};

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

struct Lookups
{
    size_t byFace = 0, byAll = 0;
    double furthest = 0.0;  // of the points from the triangles they were found on, in the scene's unit
};

// The way a point of a body has come: where it is at the frame, given in the world, and where it was at each
// step before. On a body whose shape changes the point lies on or near `face`: a line of a smooth surface is a
// little off the faces that the stage has. So the point moves as the nearest place on them does.
std::vector<GfVec3d> wayOf(const Body& body, const GfVec3d& world, int face, Lookups* lookups)
{
    std::vector<GfVec3d> way{world};
    const GfVec3d local = body.toMesh.Transform(world);
    if (!body.bends)
    {
        for (size_t step = 1; step < body.at.size(); ++step)
            way.push_back(body.at[step].Transform(local));
        return way;
    }
    double best = 1e300;
    GfVec3i corners(0);
    GfVec3d weights(0.0);
    const VtVec3fArray& points = body.points[0];
    const auto look = [&](int t) {
        const GfVec3i& triangle = body.triangles[size_t(t)];
        const GfVec3d a(points[size_t(triangle[0])]), b(points[size_t(triangle[1])]), c(points[size_t(triangle[2])]);
        const GfVec3d w = nearestOn(a, b, c, local);
        const double distance = (a * w[0] + b * w[1] + c * w[2] - local).GetLengthSq();
        if (distance < best)
        {
            best = distance;
            corners = triangle;
            weights = w;
        }
    };
    if (face >= 0 && size_t(face) < body.faceTriangles.size())
        for (const int t : body.faceTriangles[size_t(face)])
            look(t);
    // A line where two bodies meet is named after a face of the other one.
    const GfVec3d size = body.mesh->extent();
    const double far = 0.02 * std::max({size[0], size[1], size[2]});
    if (best > far * far)
    {
        for (size_t t = 0; t < body.triangles.size(); ++t)
            look(int(t));
        ++lookups->byAll;
    }
    else
        ++lookups->byFace;
    lookups->furthest = std::max(lookups->furthest, std::sqrt(best));
    const auto onFaces = [&](size_t step) {
        GfVec3d place(0.0);
        for (int i = 0; i < 3; ++i)
            place += GfVec3d(body.points[step][size_t(corners[i])]) * weights[i];
        return body.at[step].Transform(place);
    };
    const GfVec3d off = world - onFaces(0);
    for (size_t step = 1; step < body.at.size(); ++step)
        way.push_back(onFaces(step) + off);
    return way;
}

struct Screen
{
    GfMatrix4d worldToClip, clipToWorld;
    GfRect2i window;
    GfVec3d eye;

    explicit Screen(const Frame& frame)
        : worldToClip(frame.view * frame.projection), clipToWorld(worldToClip.GetInverse()), window(frame.window),
          eye(frame.view.GetInverse().ExtractTranslation())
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
};

struct Counts
{
    size_t seeds = 0, lines = 0, cut = 0;
    double length = 0.0, fastest = 0.0;  // pixels of speed lines, and pixels a frame of the fastest seed
    Lookups lookups;
};

// The way a point of a body has come.
struct Track
{
    std::vector<GfVec3d> way;  // in the world: from the last time after the frame to the first one before it
    int now = 0;               // which of them is at the frame

    // Where the point was `steps` earlier, or will be if that is negative: on a smooth curve through the places
    // it is known to have, and straight on beyond the first and the last of them.
    GfVec3d earlier(double steps) const
    {
        const int last = int(way.size()) - 1;
        const double x = now + steps;
        if (x >= last)
            return way[size_t(last)] + (way[size_t(last)] - way[size_t(last - 1)]) * (x - last);
        if (x <= 0.0)
            return way[0] + (way[0] - way[1]) * -x;
        const int from = int(std::floor(x));
        const double u = x - from;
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

// The way of one of a body's own points, which are `points` at the frame.
Track trackOf(const Body& body, const VtVec3fArray& points, size_t i)
{
    Track track;
    for (size_t step = body.ahead.size(); step-- > 0;)
        track.way.push_back(body.ahead[step].Transform(GfVec3d(body.bends ? body.pointsAhead[step][i] : points[i])));
    track.now = int(track.way.size());
    for (size_t step = 0; step < body.at.size(); ++step)
        track.way.push_back(body.at[step].Transform(GfVec3d(body.bends ? body.points[step][i] : points[i])));
    return track;
}

// How fast a point is on screen at the frame, in pixels a frame, and which way it goes in the world. 0 if it
// cannot be seen.
double speedOf(const Track& track, const Screen& screen, const Options& options, GfVec3d* along)
{
    const GfVec3d& at = track.way[size_t(track.now)];
    const GfVec3d& was = track.way[size_t(track.now) + 1];
    GfVec2d now, before;
    double depth, w;
    if (!screen.project(at, &now, &depth, &w) || !screen.project(was, &before, &depth, &w))
        return 0.0;
    *along = at - was;
    return along->Normalize() > 0.0 ? (now - before).GetLength() / options.step : 0.0;
}

// The points of a body as a smear frame has them: what faces back along its way lags behind on that way, and
// what faces forward runs ahead, so the body is drawn long. `points` are its own at the frame.
VtVec3fArray smeared(const Body& body, const VtVec3fArray& points, const VtVec3iArray& triangles, const Screen& screen,
                     const Options& options)
{
    std::vector<GfVec3d> normals(points.size(), GfVec3d(0.0));
    for (const GfVec3i& triangle : triangles)
    {
        const GfVec3d a(points[size_t(triangle[0])]), b(points[size_t(triangle[1])]), c(points[size_t(triangle[2])]);
        const GfVec3d normal = GfCross(b - a, c - a);
        for (int i = 0; i < 3; ++i)
            normals[size_t(triangle[i])] += normal;
    }
    const GfMatrix4d normalToWorld = body.toMesh.GetTranspose();
    VtVec3fArray result = points;
    for (size_t i = 0; i < points.size(); ++i)
    {
        const Track track = trackOf(body, points, i);
        GfVec3d along;
        const double speed = speedOf(track, screen, options, &along);
        GfVec3d normal = normalToWorld.TransformDir(normals[i]);
        if (speed <= options.threshold || normal.Normalize() == 0.0)
            continue;
        const double facing = GfDot(normal, along), fast = 1.0 - options.threshold / speed;
        const double frames = facing < 0.0 ? options.length * -facing * fast : -options.lead * facing * fast;
        result[i] = GfVec3f(body.toMesh.Transform(track.earlier(frames / options.step)));
    }
    return result;
}

// How the points of a mesh follow the joints of its skeleton.
struct Skin
{
    VtIntArray indices;    // `per` joints for each point, or for all of them if there are no more
    VtFloatArray weights;  // and how much it follows each
    int per = 0;
    VtTokenArray joints;   // their paths in the skeleton
};

bool readSkin(const UsdPrim& prim, Skin* skin)
{
    const UsdSkelBindingAPI binding(prim);
    const UsdGeomPrimvar indices = binding.GetJointIndicesPrimvar(), weights = binding.GetJointWeightsPrimvar();
    if (!indices || !weights || !indices.Get(&skin->indices) || !weights.Get(&skin->weights))
        return false;
    skin->per = indices.GetElementSize();
    if (!binding.GetJointsAttr().Get(&skin->joints) || skin->joints.empty())
        if (const UsdSkelSkeleton skeleton = binding.GetInheritedSkeleton())
            skeleton.GetJointsAttr().Get(&skin->joints);
    return skin->per > 0 && !skin->joints.empty() && skin->indices.size() == skin->weights.size();
}

// For each named joint that some point of the mesh follows more than half: how much each point follows it or
// a joint below it.
std::vector<std::vector<float>> partsOf(const Skin& skin, size_t points, const std::vector<std::string>& names)
{
    std::vector<std::vector<float>> parts;
    const bool isOne = skin.indices.size() == size_t(skin.per);  // the same joints for every point
    for (const std::string& name : names)
    {
        std::vector<char> isBelow;
        for (const TfToken& joint : skin.joints)
        {
            const std::string path = "/" + joint.GetString() + "/";
            isBelow.push_back(path.find("/" + name + "/") != std::string::npos);
        }
        std::vector<float> weights(points, 0.0f);
        bool any = false;
        for (size_t i = 0; i < points; ++i)
        {
            const size_t first = isOne ? 0 : i * size_t(skin.per);
            if (first + size_t(skin.per) > skin.indices.size())
                break;
            for (size_t k = first; k < first + size_t(skin.per); ++k)
                if (skin.indices[k] >= 0 && size_t(skin.indices[k]) < isBelow.size() && isBelow[size_t(skin.indices[k])])
                    weights[i] += skin.weights[k];
            any = any || weights[i] >= 0.5f;
        }
        if (any)
            parts.push_back(weights);
    }
    return parts;
}

// The points of a body as a smear frame has them, where joints say what smears: what follows a joint goes as one
// piece. Its rear, as it lies along the way it goes, lags behind on that way and its front runs ahead, less where
// a point follows the joint less. So a hand is drawn long and stays a hand, and it stays on its arm.
VtVec3fArray smearedParts(const Body& body, const VtVec3fArray& points, const Screen& screen, const Options& options)
{
    VtVec3fArray result = points;
    for (const std::vector<float>& weights : body.parts)
    {
        std::vector<size_t> of;
        std::vector<Track> tracks;
        GfVec3d way(0.0);
        double speed = 0.0;
        size_t solid = 0;
        for (size_t i = 0; i < points.size(); ++i)
        {
            if (weights[i] <= 0.0f)
                continue;
            of.push_back(i);
            tracks.push_back(trackOf(body, points, i));
            if (weights[i] < 0.5f)
                continue;
            GfVec3d along;
            const Track& track = tracks.back();
            speed += speedOf(track, screen, options, &along);
            way += track.way[size_t(track.now)] - track.way[size_t(track.now) + 1];
            ++solid;
        }
        if (solid == 0 || (speed /= double(solid)) <= options.threshold || way.Normalize() == 0.0)
            continue;
        const double fast = 1.0 - options.threshold / speed;
        double low = 1e300, high = -1e300;
        for (size_t k = 0; k < of.size(); ++k)
            if (weights[of[k]] >= 0.5f)
            {
                const double along = GfDot(tracks[k].way[size_t(tracks[k].now)], way);
                low = std::min(low, along);
                high = std::max(high, along);
            }
        for (size_t k = 0; k < of.size(); ++k)
        {
            const size_t i = of[k];
            const double along = GfDot(tracks[k].way[size_t(tracks[k].now)], way);
            const double rear = high > low ? std::clamp((high - along) / (high - low), 0.0, 1.0) : 0.0;
            const double frames = double(weights[i]) * fast * (options.length * rear - options.lead * (1.0 - rear));
            result[i] += GfVec3f(body.toMesh.Transform(tracks[k].earlier(frames / options.step))) - points[i];
        }
    }
    return result;
}

// A body as it was some frames earlier, for one of its multiples: its points, and which of them are fast enough
// at the frame to be drawn again. The others stay.
struct Earlier
{
    VtVec3fArray points;
    std::vector<char> isFast;
    int back = 0;  // which of the times before: 0 for the nearest
};

Earlier earlierShape(const Body& body, const VtVec3fArray& points, const Screen& screen, const Options& options,
                     double frames)
{
    Earlier result{points, std::vector<char>(points.size(), 0)};
    for (size_t i = 0; i < points.size(); ++i)
    {
        const Track track = trackOf(body, points, i);
        GfVec3d along;
        if (speedOf(track, screen, options, &along) <= options.threshold)
            continue;
        result.isFast[i] = 1;
        result.points[i] = GfVec3f(body.toMesh.Transform(track.earlier(frames / options.step)));
    }
    return result;
}

// The multiples of a body where joints say what is drawn again: each of its parts that is faster than the
// threshold as a whole, at each of the times before. A part is what follows a joint more than half, so it ends
// at the joint.
std::vector<Earlier> earlierParts(const Body& body, const VtVec3fArray& points, const Screen& screen,
                                  const Options& options)
{
    std::vector<Earlier> result;
    for (const std::vector<float>& weights : body.parts)
    {
        std::vector<size_t> of;
        std::vector<Track> tracks;
        double speed = 0.0;
        for (size_t i = 0; i < points.size(); ++i)
        {
            if (weights[i] < 0.5f)
                continue;
            of.push_back(i);
            tracks.push_back(trackOf(body, points, i));
            GfVec3d along;
            speed += speedOf(tracks.back(), screen, options, &along);
        }
        if (of.empty() || speed / double(of.size()) <= options.threshold)
            continue;
        for (int copy = 1; copy <= options.copies; ++copy)
        {
            Earlier earlier{points, std::vector<char>(points.size(), 0), copy - 1};
            for (size_t k = 0; k < of.size(); ++k)
            {
                earlier.isFast[of[k]] = 1;
                earlier.points[of[k]] = GfVec3f(body.toMesh.Transform(
                    tracks[k].earlier(options.length * copy / options.copies / options.step)));
            }
            result.push_back(earlier);
        }
    }
    return result;
}

// A mesh of some of a shape's faces, with other points than its own.
std::shared_ptr<Mesh> meshOf(const Shape& shape, const VtVec3fArray& points, const std::vector<char>& isKept)
{
    Polygons polygons;
    polygons.leftHanded = shape.polygons.leftHanded;
    MeshInput input;
    const std::set<int> holes(shape.polygons.holes.begin(), shape.polygons.holes.end());
    size_t at = 0;
    for (size_t face = 0; face < shape.polygons.counts.size(); ++face)
    {
        const int count = shape.polygons.counts[face];
        if (isKept[face] && !holes.count(int(face)))
        {
            polygons.counts.push_back(count);
            for (int i = 0; i < count; ++i)
                polygons.indices.push_back(shape.polygons.indices[at + size_t(i)]);
            if (!shape.faceParts.empty())
                input.faceParts.push_back(shape.faceParts[face]);
        }
        at += size_t(count);
    }
    input.points = points;
    input.smooth = shape.scheme == PxOsdOpenSubdivTokens->catmullClark || shape.scheme == PxOsdOpenSubdivTokens->loop;
    triangulate(polygons, shape.points, &input.triangles, &input.triangleFaces);
    const std::shared_ptr<Mesh> mesh = std::make_shared<Mesh>();
    std::shared_ptr<SubdivisionTopology> smooth;
    if (input.smooth)
        smooth = SubdivisionTopology::create(
            PxOsdMeshTopology(shape.scheme,
                              polygons.leftHanded ? PxOsdOpenSubdivTokens->leftHanded : PxOsdOpenSubdivTokens->rightHanded,
                              polygons.counts, polygons.indices),
            input);
    if (smooth && smooth->pointCount() <= input.points.size())
        mesh->setSurface(std::make_shared<Subdivision>(smooth, input));
    else
        mesh->build(input);
    return mesh;
}

// Marks the pixels whose middle a triangle of the body covers.
void cover(const Body& body, const Screen& screen, std::vector<unsigned char>* mask)
{
    const int width = screen.window.GetWidth(), height = screen.window.GetHeight();
    const GfVec2d corner(screen.window.GetMinX(), screen.window.GetMinY());
    std::vector<GfVec2d> pixels;
    std::vector<char> isSeen;
    for (const GfVec3f& point : body.mesh->points())
    {
        GfVec2d at(0.0);
        double depth, w;
        isSeen.push_back(screen.project(body.at[0].Transform(GfVec3d(point)), &at, &depth, &w));
        pixels.push_back(at - corner);
    }
    const auto side = [](const GfVec2d& a, const GfVec2d& b, const GfVec2d& p) {
        return (b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0]);
    };
    for (const GfVec3i& triangle : body.mesh->triangles())
    {
        if (!isSeen[size_t(triangle[0])] || !isSeen[size_t(triangle[1])] || !isSeen[size_t(triangle[2])])
            continue;
        const GfVec2d& a = pixels[size_t(triangle[0])];
        const GfVec2d& b = pixels[size_t(triangle[1])];
        const GfVec2d& c = pixels[size_t(triangle[2])];
        const int x0 = std::max(0, int(std::ceil(std::min({a[0], b[0], c[0]}) - 0.5)));
        const int x1 = std::min(width - 1, int(std::floor(std::max({a[0], b[0], c[0]}) - 0.5)));
        const int y0 = std::max(0, int(std::ceil(std::min({a[1], b[1], c[1]}) - 0.5)));
        const int y1 = std::min(height - 1, int(std::floor(std::max({a[1], b[1], c[1]}) - 0.5)));
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
            {
                const GfVec2d p(x + 0.5, y + 0.5);
                const double u = side(b, c, p), v = side(c, a, p), w = side(a, b, p);
                if ((u >= 0.0 && v >= 0.0 && w >= 0.0) || (u <= 0.0 && v <= 0.0 && w <= 0.0))
                    (*mask)[size_t(y) * size_t(width) + size_t(x)] = 1;
            }
    }
}

// Whether a mask has the pixel that a place of the picture is in.
bool isCovered(const std::vector<unsigned char>& mask, const Screen& screen, const GfVec2d& pixels)
{
    const int x = int(std::floor(pixels[0])) - screen.window.GetMinX();
    const int y = int(std::floor(pixels[1])) - screen.window.GetMinY();
    if (x < 0 || y < 0 || x >= screen.window.GetWidth() || y >= screen.window.GetHeight())
        return false;
    return mask[size_t(y) * size_t(screen.window.GetWidth()) + size_t(x)] != 0;
}

class SpeedLines
{
public:
    SpeedLines(const Scene& scene, const Frame& frame, const std::vector<Body>& bodies, const StyleTable& styles,
               const Options& options)
        : _scene(scene), _screen(frame), _bodies(bodies), _styles(styles), _options(options)
    {
        // Where the camera sees each body that gets lines, or each group of them, whatever else is before it.
        std::map<int, size_t> ofGroup;
        for (size_t i = 0; i < bodies.size(); ++i)
        {
            if (!bodies[i].lines)
            {
                _maskOf.push_back(0);
                continue;
            }
            const size_t fresh = _masks.size();
            const size_t mask = options.whole ? ofGroup.emplace(bodies[i].group, fresh).first->second : fresh;
            if (mask == fresh)
                _masks.emplace_back(size_t(frame.window.GetWidth()) * size_t(frame.window.GetHeight()), 0);
            _maskOf.push_back(mask);
            _cover(bodies[i], &_masks[mask]);
        }
        // A part of a figure that is smeared gets no lines, but none of the figure's lines run over it.
        for (const Body& body : bodies)
            if (options.whole && body.moves && !body.lines && ofGroup.count(body.group))
                _cover(body, &_masks[ofGroup[body.group]]);
    }

    // Adds the lines to the strokes, and leaves out the rear outlines if they stand for them.
    Counts add(Strokes* strokes) const
    {
        Counts counts;
        _lookups = &counts.lookups;
        _counts = &counts;
        Strokes result, added;
        for (size_t index = 0; index < strokes->strokes.size(); ++index)
        {
            const Stroke& stroke = strokes->strokes[index];
            const int prim = strokes->points[stroke.begin].primId;
            const bool isCandidate = StyleTable::isVisible(stroke.style) && !StyleTable::isUnder(stroke.style) &&
                                     prim >= 0 && size_t(prim) < _bodies.size() && _bodies[size_t(prim)].lines;
            if (!isCandidate)
            {
                _keep(stroke, strokes->points.data() + stroke.begin, stroke.end - stroke.begin, false, false, &result);
                continue;
            }
            const Body& body = _bodies[size_t(prim)];
            // A straight edge has points at its ends only, and those are corners, where rear and front meet.
            std::vector<StrokePoint> points;
            for (size_t i = stroke.begin; i < stroke.end; ++i)
            {
                if (i > stroke.begin)
                {
                    const StrokePoint& a = strokes->points[i - 1];
                    const StrokePoint& b = strokes->points[i];
                    const int parts = int(std::ceil((b.p - a.p).GetLength() / kPiece));
                    for (int part = 1; part < parts; ++part)
                        points.push_back(mix(a, b, double(part) / parts));
                }
                points.push_back(strokes->points[i]);
            }
            _seed(body, stroke, points.data(), points.size(), uint64_t(index), &added, &counts);
            if (!_options.replace)
            {
                _keep(stroke, strokes->points.data() + stroke.begin, stroke.end - stroke.begin, false, false, &result);
                continue;
            }
            // What is left of the stroke itself: its pieces that are no rear outline.
            const size_t pieces = points.size() - 1;
            std::vector<char> isRear(pieces, 0);
            for (size_t i = 0; i < pieces; ++i)
                isRear[i] = _isRear(body, mix(points[i], points[i + 1], 0.5), GfVec2d(points[i + 1].p - points[i].p));
            for (size_t i = 0; i < pieces;)
            {
                size_t end = i;
                while (end < pieces && !isRear[end])
                    ++end;
                if (end > i)
                {
                    _keep(stroke, points.data() + i, end - i + 1, i > 0, end < pieces, &result);
                    counts.cut += end - i < pieces;
                }
                i = end + 1;
            }
        }
        size_t line = 0;
        for (const Stroke& stroke : result.strokes)
            line = std::max(line, stroke.line + 1);
        for (Stroke stroke : added.strokes)
        {
            const size_t shift = result.points.size() - stroke.begin;
            result.points.insert(result.points.end(), added.points.begin() + long(stroke.begin),
                                 added.points.begin() + long(stroke.end));
            stroke.begin += shift;
            stroke.end += shift;
            stroke.line = line++;
            result.strokes.push_back(stroke);
        }
        *strokes = std::move(result);
        return counts;
    }

private:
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

    Track _track(const Body& body, const StrokePoint& point) const
    {
        return Track{wayOf(body, _screen.world(GfVec2d(point.p), point.depth), point.elementId, _lookups)};
    }

    // How far a point moves on screen in a frame, in pixels, and which way.
    GfVec2d _speed(const Track& track) const
    {
        GfVec2d now, before;
        double depth, w;
        if (!_screen.project(track.way[0], &now, &depth, &w) || !_screen.project(track.way[1], &before, &depth, &w))
            return GfVec2d(0.0);
        return (now - before) / _options.step;
    }

    void _cover(const Body& body, std::vector<unsigned char>* mask) const { cover(body, _screen, mask); }

    // Whether the camera sees something of the body, or of its group, at a place.
    bool _covers(const Body& body, const GfVec3d& world) const
    {
        GfVec2d pixels;
        double depth, w;
        if (!_screen.project(world, &pixels, &depth, &w))
            return false;
        const int x = int(std::floor(pixels[0])) - _screen.window.GetMinX();
        const int y = int(std::floor(pixels[1])) - _screen.window.GetMinY();
        if (x < 0 || y < 0 || x >= _screen.window.GetWidth() || y >= _screen.window.GetHeight())
            return false;
        const std::vector<unsigned char>& mask = _masks[_maskOf[size_t(&body - _bodies.data())]];
        return mask[size_t(y) * size_t(_screen.window.GetWidth()) + size_t(x)] != 0;
    }

    // Whether a point of a line is on the outline of its body, on the side that the body comes from: a little
    // back along its way there is nothing of the body, and nothing before it.
    // `along` is the way the line runs there. A line that runs along the motion is neither rear nor front.
    bool _isRear(const Body& body, const StrokePoint& point, const GfVec2d& along) const
    {
        const Track track = _track(body, point);
        const GfVec2d way = _speed(track);
        const double speed = way.GetLength();
        if (speed < _options.threshold)
            return false;
        const double across = std::abs(along[0] * way[1] - along[1] * way[0]);
        if (across < kAcross * along.GetLength() * speed)
            return false;
        const GfVec3d back = track.earlier(kBack / (speed * _options.step));
        return !_covers(body, back) && _isFree(back);
    }

    bool _isFree(const GfVec3d& world) const { return !_scene.occluded(world, _screen.eye, Faces{{-1, -1}, {-1, -1}}); }

    // Walks along a stroke and starts a line wherever the next gap is used up. Gaps count across the motion:
    // where the outline runs along it, lines would lie on each other.
    void _seed(const Body& body, const Stroke& stroke, const StrokePoint* points, size_t count, uint64_t key,
               Strokes* added, Counts* counts) const
    {
        uint64_t draw = 0;
        const auto random = [&] { return chance(key * 1000003ull + uint64_t(points[0].primId), draw++); };
        const auto nextGap = [&](bool isBetweenGroups) {
            const double uneven = 1.0 + _options.gapDisarray * (2.0 * random() - 1.0);
            return _options.gap * uneven * (isBetweenGroups ? _options.groupGap : 1.0);
        };
        int left = 1 + int(random() * _options.group);  // of this bundle
        double until = random() * _options.gap;
        for (size_t i = 0; i + 1 < count; ++i)
        {
            const StrokePoint& a = points[i];
            const StrokePoint& b = points[i + 1];
            const GfVec2d speed = _speed(_track(body, a));
            if (speed.GetLength() < _options.threshold)
                continue;
            const GfVec2d way = speed.GetNormalized();
            const GfVec2d along = GfVec2d(b.p) - GfVec2d(a.p);
            const double across = std::abs(along[0] * way[1] - along[1] * way[0]);
            double done = 0.0;
            while (done + until <= across)
            {
                done += until;
                const StrokePoint from = mix(a, b, done / across);
                ++counts->seeds;
                if (_isRear(body, from, along))
                    counts->lines += _draw(body, stroke, from, random(), random(), added);
                --left;
                until = nextGap(left == 0);
                if (left == 0)
                    left = 1 + int(random() * _options.group);
            }
            until -= across - done;
        }
    }

    // One line from a point of the outline back along its way, in as many pieces as what hides it leaves.
    size_t _draw(const Body& body, const Stroke& stroke, const StrokePoint& from, double shorter, double thinner,
                 Strokes* added) const
    {
        // A speed line has the style of the body's motion lines.
        const int style = body.style + StyleTable::index(kLineOutline, false);
        if (!_styles.draws(style))
            return 0;
        const Track track = _track(body, from);
        const double speed = _speed(track).GetLength() * _options.step;  // pixels a step
        // Nothing at the threshold, so that lines grow as a body gets faster.
        const double frames = _options.length * (1.0 - _options.lengthDisarray * shorter) *
                              (1.0 - _options.threshold * _options.step / speed);
        const double first = _options.offset / speed, last = first + frames / _options.step;
        _counts->length += (last - first) * speed;
        _counts->fastest = std::max(_counts->fastest, speed / _options.step);
        const int steps = std::max(2, int(std::ceil((last - first) * speed / kPiece)));
        const double head = double(_styles.styles()[size_t(style)].width) * _options.weight *
                            (1.0 - _options.weightDisarray * thinner);
        size_t pieces = 0;
        bool isOpen = false;
        Stroke piece{};
        for (int i = 0; i <= steps; ++i)
        {
            const double part = double(i) / steps;
            const GfVec3d at = track.earlier(first + (last - first) * part);
            GfVec2d pixels;
            double depth, w;
            // A line of a whole figure ends where it would run over the figure itself.
            const bool isOver = _options.whole && _covers(body, at);
            const bool isSeen = !isOver && _screen.project(at, &pixels, &depth, &w) && depth > 0.0 && depth < 1.0 &&
                                _isFree(at);
            if (isSeen)
            {
                StrokePoint point = from;
                point.p = GfVec2f(pixels);
                point.depth = float(depth);
                // In with a short swell, out to a point.
                point.width = float(head * std::sqrt(std::min(part / 0.06, 1.0)) * std::pow(1.0 - part, 0.8));
                // The hand's wobble goes with the place in the world.
                point.place = GfVec4d(at[0], at[1], at[2], 1.0) / w;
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
                if (piece.end - piece.begin > 1 && added->points.back().distance >= kShortest)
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

    static constexpr double kBack = 2.5;   // pixels behind a point, where the test for the rear looks
    static constexpr double kPiece = 3.0;  // pixels from one point of a line to the next
    static constexpr double kShortest = 9.0;  // pixels: a shorter piece of a line is a speck
    // The sine of the least angle between a line and the motion for which the line has a rear side.
    static constexpr double kAcross = 0.26;

    const Scene& _scene;
    Screen _screen;
    const std::vector<Body>& _bodies;
    const StyleTable& _styles;
    const Options& _options;
    std::vector<std::vector<unsigned char>> _masks;
    std::vector<size_t> _maskOf;  // for each body, if it gets lines
    mutable Lookups* _lookups = nullptr;
    mutable Counts* _counts = nullptr;
};

bool writePng(const std::string& path, const Image& image)
{
    const auto encode = [](float v) {
        v = std::clamp(v, 0.0f, 1.0f);
        return (unsigned char)std::lround(255.0f * (v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f));
    };
    std::vector<unsigned char> data;
    for (int y = image.height - 1; y >= 0; --y)
        for (int x = 0; x < image.width; ++x)
        {
            const float* c = &image.color[4 * (size_t(y) * size_t(image.width) + size_t(x))];
            for (int i = 0; i < 3; ++i)
                data.push_back(encode(c[i] + 1.0f - c[3]));  // on a white sheet
        }
    HioImage::StorageSpec storage;
    storage.width = image.width;
    storage.height = image.height;
    storage.format = HioFormatUNorm8Vec3srgb;
    storage.data = data.data();
    const HioImageSharedPtr file = HioImage::OpenForWriting(path);
    return file && file->Write(storage);
}

bool parse(int count, char** words, Options* options)
{
    for (int i = 4; i < count; ++i)
    {
        const std::string word = words[i];
        const size_t equals = word.find('=');
        if (equals == std::string::npos)
            return false;
        const std::string name = word.substr(0, equals), value = word.substr(equals + 1);
        const double number = std::atof(value.c_str());
        if (name == "width") options->width = int(number);
        else if (name == "camera") options->camera = value;
        else if (name == "motion")
        {
            if (!readMotion(value, &options->motion))
                return false;
        }
        else if (name == "subframes") options->subframes = int(number);
        else if (name == "length") options->length = number;
        else if (name == "lead") options->lead = number;
        else if (name == "copies") options->copies = int(number);
        else if (name == "threshold") options->threshold = number;
        else if (name == "gap") options->gap = number;
        else if (name == "gapDisarray") options->gapDisarray = number;
        else if (name == "group") options->group = std::max(1, int(number));
        else if (name == "groupGap") options->groupGap = number;
        else if (name == "lengthDisarray") options->lengthDisarray = number;
        else if (name == "offset") options->offset = number;
        else if (name == "weight") options->weight = number;
        else if (name == "weightDisarray") options->weightDisarray = number;
        else if (name == "replace") options->replace = number != 0.0;
        else if (name == "whole") options->whole = number != 0.0;
        else if (name == "scale") options->scale = number;
        else if (name == "look") options->look = value;
        else if (name == "joints")
        {
            for (size_t at = 0; at <= value.size();)
            {
                const size_t end = std::min(value.find(',', at), value.size());
                if (end > at)
                    options->joints.push_back(value.substr(at, end - at));
                at = end + 1;
            }
        }
        else return false;
        options->given.insert(name);
    }
    return true;
}

// What the stage's render settings say about motion at a time, but for what the command line has.
void readSettings(const UsdPrim& settings, UsdTimeCode time, Options* options)
{
    const auto read = [&](const std::string& name, VtValue* value) {
        const UsdAttribute attribute = settings.GetAttribute(TfToken(name.empty() ? "line:motion" : "line:motion:" + name));
        return !options->given.count(name.empty() ? "motion" : name) && attribute && attribute.Get(value, time);
    };
    const auto number = [&](const char* name, double* value) {
        VtValue found;
        if (read(name, &found) && found.CanCast<double>())
            *value = found.Cast<double>().Get<double>();
    };
    VtValue motion;
    if (read("", &motion))
        readMotion(motion.IsHolding<TfToken>() ? motion.Get<TfToken>().GetString() : motion.Get<std::string>(),
                   &options->motion);
    double subframes = options->subframes, group = options->group, replace = options->replace, whole = options->whole;
    double copies = options->copies;
    number("subframes", &subframes);
    number("length", &options->length);
    number("lead", &options->lead);
    number("copies", &copies);
    options->copies = int(copies);
    number("threshold", &options->threshold);
    number("gap", &options->gap);
    number("gapDisarray", &options->gapDisarray);
    number("group", &group);
    number("groupGap", &options->groupGap);
    number("lengthDisarray", &options->lengthDisarray);
    number("offset", &options->offset);
    number("weight", &options->weight);
    number("weightDisarray", &options->weightDisarray);
    number("replace", &replace);
    number("whole", &whole);
    options->subframes = int(subframes);
    options->group = std::max(1, int(group));
    options->replace = replace != 0.0;
    options->whole = whole != 0.0;
}

// What a prim says about its motion, or the nearest prim above that says something: `line:motion`.
Motion motionOf(const UsdPrim& prim, UsdTimeCode time, Motion otherwise)
{
    for (UsdPrim at = prim; at; at = at.GetParent())
    {
        VtValue value;
        const UsdAttribute attribute = at.GetAttribute(TfToken("line:motion"));
        if (attribute && attribute.HasAuthoredValue() && attribute.Get(&value, time))
        {
            Motion motion = otherwise;
            readMotion(value.IsHolding<TfToken>() ? value.Get<TfToken>().GetString() : value.Get<std::string>(), &motion);
            return motion;
        }
    }
    return otherwise;
}

// The joints a prim names for its motion, or the nearest prim above that names some: `line:motion:joints`.
std::vector<std::string> motionJointsOf(const UsdPrim& prim, UsdTimeCode time, const std::vector<std::string>& otherwise)
{
    for (UsdPrim at = prim; at; at = at.GetParent())
    {
        VtValue value;
        const UsdAttribute attribute = at.GetAttribute(TfToken("line:motion:joints"));
        if (!attribute || !attribute.HasAuthoredValue() || !attribute.Get(&value, time))
            continue;
        std::vector<std::string> names;
        if (value.IsHolding<VtTokenArray>())
            for (const TfToken& name : value.UncheckedGet<VtTokenArray>())
                names.push_back(name.GetString());
        else if (value.IsHolding<VtStringArray>())
            for (const std::string& name : value.UncheckedGet<VtStringArray>())
                names.push_back(name);
        return names;
    }
    return otherwise;
}

// The style a prim asks for its motion lines, or the nearest prim above: `line:motion:style`.
SdfPath motionStyleOf(const UsdPrim& prim)
{
    for (UsdPrim at = prim; at; at = at.GetParent())
    {
        SdfPathVector targets;
        const UsdRelationship relationship = at.GetRelationship(TfToken("line:motion:style"));
        if (relationship && relationship.GetTargets(&targets) && !targets.empty())
            return targets[0];
    }
    return SdfPath();
}

// The styles a prim asks for itself.
StyleBinding readBinding(const UsdPrim& prim)
{
    const auto read = [&prim](const std::string& name) {
        SdfPathVector targets;
        const UsdRelationship relationship = prim.GetRelationship(TfToken(name));
        return relationship && relationship.GetTargets(&targets) && !targets.empty() ? targets[0] : SdfPath();
    };
    StyleBinding binding;
    binding.all = read("line:style");
    for (int type = 0; type < kLineTypeCount; ++type)
        binding.types[size_t(type)] = read(std::string("line:") + lineTypeName(LineType(type)) + ":style");
    return binding;
}

template <class T>
void readInto(const UsdPrim& prim, const char* name, UsdTimeCode time, std::optional<T>* value)
{
    T read;
    const UsdAttribute attribute = prim.GetAttribute(TfToken(name));
    if (attribute && attribute.Get(&read, time))
        *value = read;
}

double secondsSince(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

}  // namespace

int main(int count, char** words)
{
    Options options;
    if (count < 4 || !parse(count, words, &options))
    {
        std::fprintf(stderr, "speedlines <stage> <frame> <out.png|out.svg> [<name>=<value>...]\n");
        return 2;
    }
    const UsdStageRefPtr stage = UsdStage::Open(words[1]);
    if (!stage)
        return 1;
    const double time = std::atof(words[2]);
    const std::string out = words[3];

    // What the stage's render settings say about motion at the frame: so a key turns it off for some frames.
    const UsdPrim settings = stage->GetPrimAtPath(SdfPath(UsdRenderSettings::GetStageRenderSettings(stage).GetPath()));
    if (settings)
        readSettings(settings, UsdTimeCode(time), &options);
    options.subframes = std::max(1, options.subframes);
    options.step = 1.0 / options.subframes;

    const auto start = std::chrono::steady_clock::now();
    // Skeletons and blend shapes pose their meshes for the times that are read, into the session's layer.
    // A layer counts its times in 24ths of a second unless it says otherwise, and the stage may not.
    stage->GetSessionLayer()->SetTimeCodesPerSecond(stage->GetTimeCodesPerSecond());
    stage->SetEditTarget(stage->GetSessionLayer());
    // How meshes follow their skeletons, read before these pose them.
    std::map<SdfPath, Skin> skins;
    for (const UsdPrim& prim : stage->Traverse())
    {
        Skin skin;
        if (prim.IsA<UsdGeomMesh>() && readSkin(prim, &skin))
            skins[prim.GetPath()] = skin;
    }
    // The roots are none any more once their meshes are posed.
    std::vector<SdfPath> roots;
    for (const UsdPrim& prim : stage->Traverse())
        if (prim.IsA<UsdSkelRoot>())
            roots.push_back(prim.GetPath());
    // A line covers some frames, and its way is known at each step of them and one more.
    const int steps = std::max(1, int(std::ceil(options.length / options.step))) + 1;
    const auto timeAt = [&](int step) { return UsdTimeCode(time - step * options.step); };
    // The front of a smear runs ahead, on the way the body is going to take.
    const int ahead = options.lead > 0.0 ? int(std::ceil(options.lead / options.step)) + 1 : 0;
    // Skeletons are posed at the times their animation has, and between two of them a posed point goes straight.
    // But a joint turns there. So the animation gets the times that are read, with what it has between its own.
    if (!roots.empty())
    {
        std::vector<std::pair<UsdAttribute, std::vector<VtValue>>> between;
        for (const UsdPrim& prim : stage->Traverse())
        {
            if (!prim.IsA<UsdSkelAnimation>())
                continue;
            for (const UsdAttribute& attribute : prim.GetAttributes())
            {
                if (!attribute.ValueMightBeTimeVarying())
                    continue;
                between.emplace_back(attribute, std::vector<VtValue>(size_t(steps + ahead) + 1));
                for (int step = -ahead; step <= steps; ++step)
                    attribute.Get(&between.back().second[size_t(step + ahead)], timeAt(step));
            }
        }
        for (const auto& [attribute, values] : between)
            for (int step = -ahead; step <= steps; ++step)
                attribute.Set(values[size_t(step + ahead)], timeAt(step));
    }
    if (!roots.empty() && !UsdSkelBakeSkinning(stage->Traverse(),
                                              GfInterval(time - steps * options.step, time + ahead * options.step)))
        std::fprintf(stderr, "the skeletons could not pose their meshes\n");
    const double posed = secondsSince(start);

    // The camera, as it is at the frame.
    UsdGeomCamera camera;
    for (const UsdPrim& prim : stage->Traverse())
        if (prim.IsA<UsdGeomCamera>() && (options.camera.empty() || prim.GetPath().GetString() == options.camera))
        {
            camera = UsdGeomCamera(prim);
            break;
        }
    if (!camera)
    {
        std::fprintf(stderr, "no camera\n");
        return 1;
    }
    const GfCamera lens = camera.GetCamera(UsdTimeCode(time));
    const GfFrustum frustum = lens.GetFrustum();
    Frame frame;
    frame.width = options.width;
    frame.height = int(std::lround(options.width / lens.GetAspectRatio()));
    frame.window = GfRect2i(GfVec2i(0), frame.width, frame.height);
    frame.view = frustum.ComputeViewMatrix();
    frame.projection = frustum.ComputeProjectionMatrix();
    LineStyle& line = frame.settings.styles.line;
    line.width = float(options.width) / 640.0f;
    // What the stage's render settings say, as far as this reads them.
    if (settings)
    {
        settings.GetAttribute(TfToken("line:creaseAngle")).Get(&frame.settings.creaseAngle, UsdTimeCode(time));
        settings.GetAttribute(TfToken("line:width")).Get(&line.width, UsdTimeCode(time));
    }
    line.width *= float(options.scale);
    if (options.look == "pen")
    {
        line.taper = 8.0f;
        line.tip = 0.3f;
        line.wobble = 0.3f;
        line.wobbleLength = 45.0f;
        line.pressure = 0.3f;
        line.extend = 0.5f;
        line.breakAngle = 45.0f;
    }

    Scene scene;
    std::map<SdfPath, StyleEdits> styleEdits;
    for (const UsdPrim& prim : stage->Traverse())
    {
        if (prim.GetTypeName() != TfToken("LineStyle"))
            continue;
        StyleEdits edits;
        readInto(prim, "line:show", UsdTimeCode(time), &edits.show);
        readInto(prim, "line:width", UsdTimeCode(time), &edits.width);
        readInto(prim, "line:color", UsdTimeCode(time), &edits.color);
        readInto(prim, "line:opacity", UsdTimeCode(time), &edits.opacity);
        readInto(prim, "line:taper", UsdTimeCode(time), &edits.taper);
        readInto(prim, "line:tip", UsdTimeCode(time), &edits.tip);
        readInto(prim, "line:gap", UsdTimeCode(time), &edits.gap);
        readInto(prim, "line:extend", UsdTimeCode(time), &edits.extend);
        readInto(prim, "line:breakAngle", UsdTimeCode(time), &edits.breakAngle);
        readInto(prim, "line:pressure", UsdTimeCode(time), &edits.pressure);
        readInto(prim, "line:wobble", UsdTimeCode(time), &edits.wobble);
        readInto(prim, "line:wobbleLength", UsdTimeCode(time), &edits.wobbleLength);
        readInto(prim, "line:copies", UsdTimeCode(time), &edits.copies);
        readInto(prim, "line:seed", UsdTimeCode(time), &edits.seed);
        VtFloatArray dashes;
        if (const UsdAttribute attribute = prim.GetAttribute(TfToken("line:dashes")); attribute && attribute.Get(&dashes, UsdTimeCode(time)))
            edits.dashes = std::vector<float>(dashes.begin(), dashes.end());
        if (edits.width)
            *edits.width *= float(options.scale);
        scene.setStyle(prim.GetPath(), edits);
        styleEdits[prim.GetPath()] = edits;
    }

    // The bodies, each at all the times.
    std::vector<Body> bodies;
    std::map<SdfPath, int> groups;
    size_t bending = 0, smears = 0, ghosts = 0, ghostStyles = 0;
    // The multiples, for later, and how far back each is: 0 for the nearest.
    std::vector<std::tuple<SdfPath, std::shared_ptr<Mesh>, Placement, int>> pending;
    for (const UsdPrim& prim : stage->Traverse())
    {
        Shape shape;
        const UsdGeomImageable drawn(prim);
        if (!drawn || drawn.ComputeVisibility(UsdTimeCode(time)) == UsdGeomTokens->invisible)
            continue;
        const TfToken purpose = drawn.ComputePurpose();
        if (purpose != UsdGeomTokens->default_ && purpose != UsdGeomTokens->render)
            continue;
        if (!readShape(prim, UsdTimeCode(time), &shape))
            continue;
        Body body;
        const UsdGeomXformable placed(prim);
        for (int step = 0; step <= steps; ++step)
        {
            body.at.push_back(placed.ComputeLocalToWorldTransform(timeAt(step)));
            body.moves = body.moves || !GfIsClose(body.at[size_t(step)], body.at[0], 1e-9);
        }
        for (int step = 1; step <= ahead; ++step)
        {
            body.ahead.push_back(placed.ComputeLocalToWorldTransform(timeAt(-step)));
            body.moves = body.moves || !GfIsClose(body.ahead.back(), body.at[0], 1e-9);
        }
        body.toMesh = body.at[0].GetInverse();
        // A mesh that changes its shape, if it has the same number of points at all the times.
        if (const UsdGeomMesh mesh{prim})
        {
            body.points.push_back(shape.points);
            bool isSame = true, isLike = true;
            for (int step = -ahead; step <= steps; ++step)
            {
                if (step == 0)
                    continue;
                VtVec3fArray points;
                mesh.GetPointsAttr().Get(&points, timeAt(step));
                isLike = isLike && points.size() == shape.points.size();
                isSame = isSame && points == shape.points;
                (step < 0 ? body.pointsAhead : body.points).push_back(points);
            }
            // Those ahead were read from the furthest one on.
            std::reverse(body.pointsAhead.begin(), body.pointsAhead.end());
            body.bends = isLike && !isSame;
        }
        MeshInput input;
        input.points = shape.points;
        input.faceParts = shape.faceParts;
        input.smooth = shape.scheme == PxOsdOpenSubdivTokens->catmullClark || shape.scheme == PxOsdOpenSubdivTokens->loop;
        triangulate(shape.polygons, shape.points, &input.triangles, &input.triangleFaces);
        if (body.bends)
        {
            body.triangles = input.triangles;
            body.faceTriangles.resize(shape.polygons.counts.size());
            for (size_t t = 0; t < input.triangleFaces.size(); ++t)
                body.faceTriangles[size_t(input.triangleFaces[t])].push_back(int(t));
            body.moves = true;
            ++bending;
        }
        body.motion = motionOf(prim, UsdTimeCode(time), options.motion);
        body.lines = body.moves && body.motion == Motion::kLines;
        // With joints named, a smear and multiples are of what follows those, and of nothing else.
        const std::vector<std::string> joints = motionJointsOf(prim, UsdTimeCode(time), options.joints);
        body.byJoints = !joints.empty();
        if (body.byJoints && skins.count(prim.GetPath()) && body.motion != Motion::kNone && body.motion != Motion::kLines)
            body.parts = partsOf(skins[prim.GetPath()], shape.points.size(), joints);
        // A smear is in the shape that the lines are found on.
        if (body.moves && body.motion == Motion::kSmear && (!body.byJoints || !body.parts.empty()))
        {
            input.points = body.byJoints ? smearedParts(body, shape.points, Screen(frame), options)
                                         : smeared(body, shape.points, input.triangles, Screen(frame), options);
            ++smears;
        }
        // Multiples: the body where it was, as often as asked for, back to `length` frames before.
        std::vector<Earlier> copies;
        if (body.moves && body.motion == Motion::kMultiples)
        {
            if (body.byJoints)
                copies = earlierParts(body, shape.points, Screen(frame), options);
            else
                for (int copy = 1; copy <= options.copies; ++copy)
                {
                    copies.push_back(earlierShape(body, shape.points, Screen(frame), options,
                                                  options.length * copy / options.copies));
                    copies.back().back = copy - 1;
                }
        }
        if (!body.bends)
        {
            body.points.clear();
            body.pointsAhead.clear();
        }
        body.mesh = std::make_shared<Mesh>();
        std::shared_ptr<SubdivisionTopology> smooth;
        if (input.smooth)
            smooth = SubdivisionTopology::create(
                PxOsdMeshTopology(shape.scheme,
                                  shape.polygons.leftHanded ? PxOsdOpenSubdivTokens->leftHanded
                                                            : PxOsdOpenSubdivTokens->rightHanded,
                                  shape.polygons.counts, shape.polygons.indices, shape.polygons.holes),
                input);
        if (smooth && smooth->pointCount() <= input.points.size())
            body.mesh->setSurface(std::make_shared<Subdivision>(smooth, input));
        else
            body.mesh->build(input);
        // The meshes below one skeleton's root are one group.
        SdfPath root = prim.GetPath();
        for (const SdfPath& path : roots)
            if (prim.GetPath().HasPrefix(path))
                root = path;
        body.group = groups.emplace(root, int(groups.size())).first->second;

        Placement placement;
        placement.instances = {body.at[0]};
        StyleBinding binding = readBinding(prim);
        for (UsdPrim above = prim.GetParent(); above; above = above.GetParent())
            binding = binding.over(readBinding(above));
        placement.styles = {binding};
        body.binding = binding;
        body.motionStyle = motionStyleOf(prim);
        placement.instanceStyles = {0};
        placement.primId = int(bodies.size());
        scene.setMesh(prim.GetPath(), body.mesh, placement);
        bodies.push_back(body);

        for (size_t copy = 0; copy < copies.size(); ++copy)
        {
            // Of a copy only what is fast is drawn again: the rest would lie on the body itself.
            std::vector<char> isKept(shape.polygons.counts.size(), 1);
            size_t at = 0, kept = 0;
            for (size_t face = 0; face < isKept.size(); ++face)
            {
                for (int i = 0; i < shape.polygons.counts[face]; ++i)
                    if (!copies[copy].isFast[size_t(shape.polygons.indices[at + size_t(i)])])
                        isKept[face] = 0;
                at += size_t(shape.polygons.counts[face]);
                kept += isKept[face];
            }
            if (kept == 0)
                continue;
            Body ghost;
            ghost.mesh = meshOf(shape, copies[copy].points, isKept);
            ghost.at = {body.at[0]};
            ghost.toMesh = body.toMesh;
            ghost.group = body.group;
            ghost.isCopy = true;
            // Of a copy only the outline is drawn, in the body's style for it, fainter the further back it is.
            const float faint = 1.0f - float(copies[copy].back + 1) / float(options.copies + 1);
            ghost.binding = binding;
            ghost.binding.types.fill(SdfPath::AbsoluteRootPath());
            const SdfPath& own = binding.types[kLineOutline].IsEmpty() ? binding.all : binding.types[kLineOutline];
            StyleEdits edits = styleEdits.count(own) ? styleEdits[own] : StyleEdits();
            edits.opacity = edits.opacity.value_or(1.0f) * faint;
            const SdfPath style = SdfPath("/_multiples").AppendChild(TfToken("style" + std::to_string(ghostStyles++)));
            scene.setStyle(style, edits);
            ghost.binding.types[kLineOutline] = style;
            Placement again;
            again.instances = {body.at[0]};
            again.styles = {ghost.binding};
            again.instanceStyles = {0};
            again.primId = int(bodies.size());
            pending.emplace_back(prim.GetPath().AppendChild(TfToken("multiple" + std::to_string(copy + 1))), ghost.mesh,
                                 again, copies[copy].back);
            bodies.push_back(ghost);
            ++ghosts;
        }
    }
    scene.applyEdits();
    const double read = secondsSince(start) - posed;

    // The lines of the frame, as the renderer finds them.
    StyleTable styles(frame.settings.styles, [&scene](const SdfPath& id) { return scene.findStyle(id); });
    const auto linesOf = [&](Strokes* strokes) {
        if (!scene.commit(frame, never))
            return false;
        // The scene has its instances in the order of their paths, not as they were read.
        std::vector<int> styleBases;
        std::vector<char> wanted;
        for (const Instance& instance : scene.instances())
        {
            const int base = styles.add(instance.mesh->placement.styles[size_t(instance.styles)]);
            styleBases.push_back(base);
            wanted.push_back(styles.draws(base + StyleTable::index(kLineIntersection, false)));
        }
        scene.intersect(wanted, never);
        std::vector<Segment> segments;
        findSegments(scene, frame, styles, styleBases, never, &segments);
        joinSegments(segments, styles, strokes, frame.settings.creaseAngle);
        removeCovered(styles, frame.settings.curveTolerance, strokes);
        joinEnds(styles, frame.settings.curveTolerance, strokes);
        roundLines(frame.settings.curveTolerance, strokes);
        return true;
    };
    // Motion lines are a type of line as an outline is one: a body's `line:style`, and over it the style for them.
    for (Body& body : bodies)
    {
        StyleBinding binding = body.binding;
        binding.types.fill(body.motionStyle);
        body.style = styles.add(binding);
    }
    Strokes strokes;
    if (!linesOf(&strokes))
        return 1;
    const size_t plain = strokes.strokes.size();
    const double found = secondsSince(start) - posed - read;

    Counts counts;
    if (std::any_of(bodies.begin(), bodies.end(), [](const Body& body) { return body.lines; }))
        counts = SpeedLines(scene, frame, bodies, styles, options).add(&strokes);
    // Multiples are see-through: they hide nothing, not each other either, so that they can lie over a picture
    // of the surfaces which has none of them. But what is before them hides them, and so does a copy itself and
    // the other copies of the same time. So those of each time come into the scene by themselves, once the lines
    // of the rest are found, and of the lines found then only theirs are kept.
    if (!pending.empty())
    {
        // A figure is drawn over its own multiples, wherever they are: what the camera sees of it.
        const Screen screen(frame);
        std::map<int, std::vector<unsigned char>> figures;
        for (const Body& body : bodies)
            if (body.isCopy)
                figures.emplace(body.group, std::vector<unsigned char>(size_t(frame.width) * size_t(frame.height), 0));
        for (const Body& body : bodies)
            if (!body.isCopy && figures.count(body.group))
                cover(body, screen, &figures[body.group]);
        size_t line = 0;
        for (const Stroke& stroke : strokes.strokes)
            line = std::max(line, stroke.line + 1);
        for (int time = 0; time < options.copies; ++time)
        {
            bool any = false;
            for (auto& [path, mesh, placement, back] : pending)
            {
                if (back == time)
                    scene.setMesh(path, mesh, placement);
                else if (back == time - 1)
                    scene.removeMesh(path);
                any = any || back == time;
            }
            if (!any)
                continue;
            scene.applyEdits();
            Strokes all;
            if (!linesOf(&all))
                return 1;
            for (const Stroke& stroke : all.strokes)
            {
                const int prim = all.points[stroke.begin].primId;
                if (prim < 0 || size_t(prim) >= bodies.size() || !bodies[size_t(prim)].isCopy)
                    continue;
                // Of a multiple's line, the runs that are not over the figure. A straight edge has points at its
                // ends only, so it is cut into short pieces first.
                std::vector<StrokePoint> points;
                for (size_t i = stroke.begin; i < stroke.end; ++i)
                {
                    if (i > stroke.begin)
                    {
                        const StrokePoint& a = all.points[i - 1];
                        const StrokePoint& b = all.points[i];
                        const int parts = int(std::ceil((b.p - a.p).GetLength() / 3.0));
                        for (int part = 1; part < parts; ++part)
                            points.push_back(mix(a, b, double(part) / parts));
                    }
                    points.push_back(all.points[i]);
                }
                const std::vector<unsigned char>& figure = figures[bodies[size_t(prim)].group];
                size_t begin = 0;
                for (size_t at = 0; at <= points.size(); ++at)
                    if (at == points.size() || isCovered(figure, screen, GfVec2d(points[at].p)))
                    {
                        if (at - begin > 1)
                        {
                            Stroke piece = stroke;
                            piece.begin = strokes.points.size();
                            strokes.points.insert(strokes.points.end(), points.begin() + long(begin),
                                                  points.begin() + long(at));
                            piece.end = strokes.points.size();
                            piece.closed = stroke.closed && at - begin == points.size();
                            piece.line = line++;
                            strokes.strokes.push_back(piece);
                        }
                        begin = at + 1;
                    }
            }
        }
    }
    const double added = secondsSince(start) - posed - read - found;
    std::printf("%zu bodies, %zu of them bend, %zu are smeared, %zu multiples, %zu strokes, %zu seeds, %zu speed lines, "
                "%zu outlines cut\n",
                bodies.size() - ghosts, bending, smears, ghosts, plain, counts.seeds, counts.lines, counts.cut);
    std::printf("%.0f pixels of speed lines, the fastest seed moves %.1f pixels a frame\n", counts.length,
                counts.fastest);
    std::printf("points found by their face %zu times, among all faces %zu times, at most %.4f off\n",
                counts.lookups.byFace, counts.lookups.byAll, counts.lookups.furthest);
    std::printf("seconds: %.2f to pose, %.2f to read, %.2f for the lines, %.2f for the speed lines and multiples\n", posed, read,
                found, added);

    if (out.size() > 4 && out.compare(out.size() - 4, 4, ".svg") == 0)
    {
        std::ofstream(out) << toSvg(strokes, styles, frame.window, frame.settings.curveTolerance);
        return 0;
    }
    // Speed lines go through the hand as the others do, with the width they have along their length.
    drawByHand(styles, pixelSize(frame), 0.0, &strokes);
    cutDashes(styles, &strokes);
    Image image;
    image.reset(frame.width, frame.height);
    rasterize(strokes, styles, frame.window, &image);
    return writePng(out, image) ? 0 : 1;
}
