// A small animal with fur, and the stage that holds it. See README.md.
#include "groom.h"

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/rotation.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/basisCurves.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/primvarsAPI.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdGeom/xformCache.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <tuple>

using namespace pxr;

namespace {

// A number from 0 to 1 that is the same for the same two keys.
float unitOf(uint32_t a, uint32_t b)
{
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return float(h >> 8) / float(1u << 24);
}

GfVec3f along(const GfVec3f& flow, const GfVec3f& normal)
{
    GfVec3f on = flow - normal * GfDot(flow, normal);
    if (on.GetLength() < 1e-4f)
        on = GfCross(normal, std::abs(normal[1]) < 0.9f ? GfVec3f(0, 1, 0) : GfVec3f(1, 0, 0));
    return on.GetNormalized();
}

// Every triangle wound so that it faces the way its points do.
void windOutwards(Skin* skin)
{
    for (GfVec3i& t : skin->triangles)
    {
        const GfVec3f facing = GfCross(skin->points[size_t(t[1])] - skin->points[size_t(t[0])],
                                       skin->points[size_t(t[2])] - skin->points[size_t(t[0])]);
        if (GfDot(facing, skin->normals[size_t(t[0])] + skin->normals[size_t(t[1])] + skin->normals[size_t(t[2])]) < 0.0f)
            std::swap(t[1], t[2]);
    }
}

// A ball with its poles up and down, stretched, tilted and put somewhere.
Skin ellipsoid(const std::string& name, const GfVec3d& center, const GfVec3d& radii, const GfRotation& tilt, int around)
{
    Skin skin;
    skin.name = name;
    const GfMatrix4d place = GfMatrix4d().SetScale(radii) * GfMatrix4d().SetRotate(tilt) * GfMatrix4d().SetTranslate(center);
    const GfMatrix4d facing = place.GetInverse().GetTranspose();
    const int rows = around / 2;
    const auto add = [&](const GfVec3d& unit) {
        skin.points.push_back(GfVec3f(place.Transform(unit)));
        skin.normals.push_back(GfVec3f(facing.TransformDir(unit).GetNormalized()));
    };
    add(GfVec3d(0, -1, 0));
    for (int r = 1; r < rows; ++r)
        for (int i = 0; i < around; ++i)
        {
            const double up = M_PI * r / rows, turn = 2.0 * M_PI * i / around;
            add(GfVec3d(std::sin(up) * std::cos(turn), -std::cos(up), std::sin(up) * std::sin(turn)));
        }
    add(GfVec3d(0, 1, 0));
    const auto at = [&](int r, int i) { return r == 0 ? 0 : r == rows ? 1 + (rows - 1) * around : 1 + (r - 1) * around + i % around; };
    const auto triangle = [&](int a, int b, int c) {
        if (a != b && b != c && a != c)
            skin.triangles.push_back(GfVec3i(a, b, c));
    };
    for (int r = 0; r < rows; ++r)
        for (int i = 0; i < around; ++i)
        {
            triangle(at(r, i), at(r, i + 1), at(r + 1, i + 1));
            triangle(at(r, i), at(r + 1, i + 1), at(r + 1, i));
        }
    windOutwards(&skin);
    return skin;
}

// The middle of the tail, from the body to its tip.
const GfVec3d kTail[3] = {GfVec3d(-0.85, 0.05, 0.0), GfVec3d(-1.55, 0.0, 0.05), GfVec3d(-1.8, 0.95, 0.15)};

GfVec3d tailAt(double s)
{
    return kTail[0] * (1 - s) * (1 - s) + kTail[1] * 2 * s * (1 - s) + kTail[2] * s * s;
}
GfVec3d tailWay(double s)
{
    return ((kTail[1] - kTail[0]) * (1 - s) + (kTail[2] - kTail[1]) * s).GetNormalized();
}

// A thin tube along the tail: the fur makes it thick.
Skin tail(int rings, int around)
{
    Skin skin;
    skin.name = "Tail";
    for (int r = 0; r <= rings; ++r)
    {
        const double s = double(r) / rings, radius = 0.1 * (1 - s) + 0.035 * s;
        const GfVec3d way = tailWay(s), side = GfCross(way, GfVec3d(0, 0, 1)).GetNormalized(), other = GfCross(way, side);
        for (int i = 0; i < around; ++i)
        {
            const double turn = 2.0 * M_PI * i / around;
            const GfVec3d out = side * std::cos(turn) + other * std::sin(turn);
            skin.points.push_back(GfVec3f(tailAt(s) + out * radius));
            skin.normals.push_back(GfVec3f(out));
        }
    }
    const int first = int(skin.points.size());
    skin.points.push_back(GfVec3f(tailAt(0.0)));
    skin.normals.push_back(GfVec3f(-tailWay(0.0)));
    skin.points.push_back(GfVec3f(tailAt(1.0) + tailWay(1.0) * 0.04));
    skin.normals.push_back(GfVec3f(tailWay(1.0)));
    for (int i = 0; i < around; ++i)
    {
        for (int r = 0; r < rings; ++r)
        {
            const int a = r * around + i, b = r * around + (i + 1) % around;
            skin.triangles.push_back(GfVec3i(a, b, b + around));
            skin.triangles.push_back(GfVec3i(a, b + around, a + around));
        }
        skin.triangles.push_back(GfVec3i(first, (i + 1) % around, i));
        skin.triangles.push_back(GfVec3i(first + 1, rings * around + i, rings * around + (i + 1) % around));
    }
    windOutwards(&skin);
    return skin;
}

// Combs a skin: `flow` is where the fur wants to go at a place, and `length` how long it is there.
void comb(Skin* skin, float lift, const std::function<GfVec3f(const GfVec3f&)>& flow,
          const std::function<float(const GfVec3f&)>& length)
{
    skin->lift = lift;
    for (size_t i = 0; i < skin->points.size(); ++i)
    {
        skin->direction.push_back(along(flow(skin->points[i]), skin->normals[i]));
        skin->length.push_back(length(skin->points[i]));
    }
}

float smooth(float from, float to, float x)
{
    const float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

GfVec3f mixed(const GfVec3f& a, const GfVec3f& b, const GfVec3f& c, const GfVec3f& parts)
{
    return a * parts[0] + b * parts[1] + c * parts[2];
}

// Strands that grow from places all over the skins with fur, each as its skin is combed there, and that hang a little.
// Then they stick together: every tenth is the middle of a wisp, and those near it lean towards it.
GroomStrands grow(const std::vector<Skin>& skins, int count, int seed)
{
    constexpr int kPieces = 7;
    struct Part
    {
        const Skin* skin;
        int triangle;
        double upTo;  // the area of all parts so far
    };
    std::vector<Part> parts;
    double area = 0.0;
    for (const Skin& skin : skins)
        for (size_t t = 0; skin.hasFur() && t < skin.triangles.size(); ++t)
        {
            const GfVec3i& c = skin.triangles[t];
            area += 0.5 * GfCross(skin.points[size_t(c[1])] - skin.points[size_t(c[0])],
                                  skin.points[size_t(c[2])] - skin.points[size_t(c[0])]).GetLength();
            parts.push_back({&skin, int(t), area});
        }
    std::vector<GfVec3f> raw;
    std::vector<const Skin*> of;
    const uint32_t key = uint32_t(seed) * 7919u;
    for (int i = 0; i < count && !parts.empty(); ++i)
    {
        const uint32_t id = uint32_t(i);
        const double where = double(unitOf(id, key + 1)) * area;
        const Part& part = *std::lower_bound(parts.begin(), parts.end(), where, [](const Part& p, double a) { return p.upTo < a; });
        float u = unitOf(id, key + 2), v = unitOf(id, key + 3);
        if (u + v > 1.0f)
            u = 1.0f - u, v = 1.0f - v;
        const GfVec3f weights(1.0f - u - v, u, v);
        const Skin& skin = *part.skin;
        const GfVec3i& c = skin.triangles[size_t(part.triangle)];
        const auto at = [&](const std::vector<GfVec3f>& values) {
            return mixed(values[size_t(c[0])], values[size_t(c[1])], values[size_t(c[2])], weights);
        };
        const float length = (skin.length[size_t(c[0])] * weights[0] + skin.length[size_t(c[1])] * weights[1] +
                              skin.length[size_t(c[2])] * weights[2]) * (0.7f + 0.6f * unitOf(id, key + 4));
        const GfVec3f normal = at(skin.normals).GetNormalized(), combed = along(at(skin.direction), normal);
        const auto stray = [&](uint32_t n) {
            return GfVec3f(unitOf(id, key + n) - 0.5f, unitOf(id, key + n + 1) - 0.5f, unitOf(id, key + n + 2) - 0.5f);
        };
        GfVec3f p = at(skin.points), way = (normal * skin.lift + combed * (1.0f - skin.lift) + stray(5) * 0.35f).GetNormalized();
        const float droop = 0.1f * std::min(length / 0.15f, 2.5f);
        raw.push_back(p);
        for (int k = 0; k < kPieces; ++k)
        {
            p += way * (length / kPieces);
            raw.push_back(p);
            way = (way + combed * 0.22f + GfVec3f(0, -droop, 0) + stray(8 + 3 * uint32_t(k)) * 0.12f).GetNormalized();
        }
        of.push_back(&skin);
    }

    // The middles of the wisps, by where they start.
    constexpr float kCell = 0.09f;
    const auto cellOf = [&](const GfVec3f& p) {
        return std::make_tuple(int(std::floor(p[0] / kCell)), int(std::floor(p[1] / kCell)), int(std::floor(p[2] / kCell)));
    };
    std::map<std::tuple<int, int, int>, std::vector<size_t>> middles;
    const size_t each = kPieces + 1, strands = raw.size() / each;
    for (size_t s = 0; s < strands; s += 10)
        middles[cellOf(raw[s * each])].push_back(s);

    GroomStrands grown;
    for (size_t s = 0; s < strands; ++s)
    {
        const GfVec3f& root = raw[s * each];
        size_t middle = s;
        float nearest = kCell * kCell;
        const auto [x, y, z] = cellOf(root);
        for (int i = -1; i <= 1 && s % 10 != 0; ++i)
            for (int j = -1; j <= 1; ++j)
                for (int k = -1; k <= 1; ++k)
                {
                    const auto found = middles.find(std::make_tuple(x + i, y + j, z + k));
                    if (found == middles.end())
                        continue;
                    for (const size_t other : found->second)
                    {
                        const float distance = (raw[other * each] - root).GetLengthSq();
                        if (of[other] == of[s] && distance < nearest)
                            nearest = distance, middle = other;
                    }
                }
        const float thick = 0.007f * (0.8f + 0.4f * unitOf(uint32_t(s), key + 40));
        grown.counts.push_back(int(each));
        for (size_t k = 0; k < each; ++k)
        {
            const float part = float(k) / kPieces;
            grown.points.push_back(raw[s * each + k] + (raw[middle * each + k] - raw[s * each + k]) * (0.7f * part));
            grown.widths.push_back(thick * (1.0f - part) + 0.0012f * part);
        }
    }
    return grown;
}

const TfToken kDirection("furDirection"), kLength("furLength"), kLift("furLift");

}  // namespace

Groom makeAnimal(int count, int seed)
{
    Groom groom;
    const GfRotation none(GfVec3d(1, 0, 0), 0.0);
    const GfVec3f nose(1.74f, 0.36f, 0.0f);
    const auto fromNose = [=](const GfVec3f& p) { return p - nose + GfVec3f(0, -0.15f, 0); };

    Skin body = ellipsoid("Body", GfVec3d(0, 0, 0), GfVec3d(1.0, 0.7, 0.72), none, 72);
    comb(&body, 0.35f, [](const GfVec3f&) { return GfVec3f(-1.0f, -0.3f, 0.0f); }, [](const GfVec3f&) { return 0.16f; });
    Skin head = ellipsoid("Head", GfVec3d(1.05, 0.48, 0), GfVec3d(0.5, 0.48, 0.5), none, 56);
    comb(&head, 0.3f, fromNose, [=](const GfVec3f& p) { return 0.04f + 0.08f * smooth(0.25f, 0.9f, (p - nose).GetLength()); });
    Skin snout = ellipsoid("Snout", GfVec3d(1.5, 0.36, 0), GfVec3d(0.27, 0.19, 0.21), none, 40);
    comb(&snout, 0.25f, fromNose, [](const GfVec3f&) { return 0.035f; });
    groom.skins = {body, head, snout};
    for (const int side : {-1, 1})
    {
        const GfRotation tilt = GfRotation(GfVec3d(1, 0, 0), 18.0 * side) * GfRotation(GfVec3d(0, 0, 1), 12.0);
        Skin ear = ellipsoid(side < 0 ? "EarRight" : "EarLeft", GfVec3d(0.98, 1.0, 0.27 * side), GfVec3d(0.13, 0.3, 0.07), tilt, 32);
        const GfVec3f up(tilt.TransformDir(GfVec3d(0, 1, 0)));
        comb(&ear, 0.3f, [=](const GfVec3f&) { return up; }, [](const GfVec3f&) { return 0.05f; });
        groom.skins.push_back(ear);
        // Bare: nothing but the lines of the mesh.
        groom.skins.push_back(ellipsoid(side < 0 ? "EyeRight" : "EyeLeft", GfVec3d(1.42, 0.62, 0.27 * side),
                                        GfVec3d(0.065, 0.075, 0.065), none, 24));
    }
    groom.skins.push_back(ellipsoid("Nose", GfVec3d(1.76, 0.4, 0), GfVec3d(0.06, 0.05, 0.075), none, 24));
    Skin brush = tail(24, 20);
    comb(&brush, 0.55f, [](const GfVec3f& p) {
        // The way of the tail where it is closest.
        double best = 0.0, least = 1e30;
        for (int i = 0; i <= 32; ++i)
            if (const double d = (tailAt(i / 32.0) - GfVec3d(p)).GetLengthSq(); d < least)
                least = d, best = i / 32.0;
        return GfVec3f(tailWay(best));
    }, [](const GfVec3f&) { return 0.42f; });
    groom.skins.push_back(brush);
    groom.strands = grow(groom.skins, count, seed);
    return groom;
}

bool writeGroom(const std::string& path, const Groom& groom)
{
    const UsdStageRefPtr stage = UsdStage::CreateNew(path);
    if (!stage)
        return false;
    UsdGeomSetStageUpAxis(stage, UsdGeomTokens->y);
    stage->SetDefaultPrim(UsdGeomXform::Define(stage, SdfPath("/Animal")).GetPrim());
    for (const Skin& skin : groom.skins)
    {
        UsdGeomMesh mesh = UsdGeomMesh::Define(stage, SdfPath("/Animal/" + skin.name));
        VtIntArray counts(skin.triangles.size(), 3), indices;
        for (const GfVec3i& t : skin.triangles)
            indices.insert(indices.end(), {t[0], t[1], t[2]});
        mesh.CreatePointsAttr(VtValue(VtVec3fArray(skin.points.begin(), skin.points.end())));
        mesh.CreateFaceVertexCountsAttr(VtValue(counts));
        mesh.CreateFaceVertexIndicesAttr(VtValue(indices));
        mesh.CreateNormalsAttr(VtValue(VtVec3fArray(skin.normals.begin(), skin.normals.end())));
        mesh.SetNormalsInterpolation(UsdGeomTokens->vertex);
        mesh.CreateSubdivisionSchemeAttr(VtValue(UsdGeomTokens->none));
        if (!skin.hasFur())
            continue;
        const UsdGeomPrimvarsAPI primvars(mesh);
        primvars.CreatePrimvar(kDirection, SdfValueTypeNames->Vector3fArray, UsdGeomTokens->vertex)
            .Set(VtVec3fArray(skin.direction.begin(), skin.direction.end()));
        primvars.CreatePrimvar(kLength, SdfValueTypeNames->FloatArray, UsdGeomTokens->vertex)
            .Set(VtFloatArray(skin.length.begin(), skin.length.end()));
        primvars.CreatePrimvar(kLift, SdfValueTypeNames->Float, UsdGeomTokens->constant).Set(skin.lift);
    }
    UsdGeomBasisCurves curves = UsdGeomBasisCurves::Define(stage, SdfPath("/Animal/Fur"));
    curves.CreateTypeAttr(VtValue(UsdGeomTokens->linear));
    curves.CreateCurveVertexCountsAttr(VtValue(VtIntArray(groom.strands.counts.begin(), groom.strands.counts.end())));
    curves.CreatePointsAttr(VtValue(VtVec3fArray(groom.strands.points.begin(), groom.strands.points.end())));
    curves.CreateWidthsAttr(VtValue(VtFloatArray(groom.strands.widths.begin(), groom.strands.widths.end())));
    curves.SetWidthsInterpolation(UsdGeomTokens->vertex);
    return stage->GetRootLayer()->Save();
}

bool readGroom(const std::string& path, Groom* groom, std::string* report)
{
    const UsdStageRefPtr stage = UsdStage::Open(path);
    if (!stage)
    {
        *report = "no stage";
        return false;
    }
    UsdGeomXformCache places;
    size_t furred = 0;
    for (const UsdPrim& prim : stage->Traverse())
    {
        const GfMatrix4d place = places.GetLocalToWorldTransform(prim);
        VtVec3fArray points;
        if (const UsdGeomMesh mesh{prim})
        {
            VtIntArray counts, indices;
            if (!mesh.GetPointsAttr().Get(&points) || !mesh.GetFaceVertexCountsAttr().Get(&counts) ||
                !mesh.GetFaceVertexIndicesAttr().Get(&indices))
                continue;
            Skin skin;
            skin.name = prim.GetName().GetString();
            for (const GfVec3f& p : points)
                skin.points.push_back(GfVec3f(place.Transform(GfVec3d(p))));
            size_t first = 0;
            for (const int count : counts)
            {
                for (int i = 1; i + 1 < count; ++i)
                    skin.triangles.push_back(GfVec3i(indices[first], indices[first + size_t(i)], indices[first + size_t(i) + 1]));
                first += size_t(count);
            }
            VtVec3fArray normals;
            if (mesh.GetNormalsAttr().Get(&normals) && normals.size() == points.size())
                for (const GfVec3f& n : normals)
                    skin.normals.push_back(GfVec3f(place.TransformDir(GfVec3d(n)).GetNormalized()));
            else
            {
                // Those of the faces around each point, larger ones counting for more.
                skin.normals.assign(points.size(), GfVec3f(0.0f));
                for (const GfVec3i& t : skin.triangles)
                {
                    const GfVec3f facing = GfCross(skin.points[size_t(t[1])] - skin.points[size_t(t[0])],
                                                   skin.points[size_t(t[2])] - skin.points[size_t(t[0])]);
                    for (int c = 0; c < 3; ++c)
                        skin.normals[size_t(t[c])] += facing;
                }
                for (GfVec3f& n : skin.normals)
                    n.Normalize();
            }
            const UsdGeomPrimvarsAPI primvars(mesh);
            VtVec3fArray direction;
            VtFloatArray length;
            if (primvars.GetPrimvar(kDirection).Get(&direction) && primvars.GetPrimvar(kLength).Get(&length) &&
                direction.size() == points.size() && length.size() == points.size())
            {
                for (size_t i = 0; i < points.size(); ++i)
                    skin.direction.push_back(along(GfVec3f(place.TransformDir(GfVec3d(direction[i]))), skin.normals[i]));
                skin.length.assign(length.begin(), length.end());
                primvars.GetPrimvar(kLift).Get(&skin.lift);
                ++furred;
            }
            groom->skins.push_back(skin);
        }
        else if (const UsdGeomBasisCurves curves{prim})
        {
            VtIntArray counts;
            VtFloatArray widths;
            if (!curves.GetPointsAttr().Get(&points) || !curves.GetCurveVertexCountsAttr().Get(&counts))
                continue;
            curves.GetWidthsAttr().Get(&widths);
            // One for each point, or else the first for all of them.
            const bool each = widths.size() == points.size();
            for (size_t i = 0; i < points.size(); ++i)
            {
                groom->strands.points.push_back(GfVec3f(place.Transform(GfVec3d(points[i]))));
                groom->strands.widths.push_back(each ? widths[i] : widths.empty() ? 0.005f : widths[0]);
            }
            groom->strands.counts.insert(groom->strands.counts.end(), counts.begin(), counts.end());
        }
    }
    *report = std::to_string(groom->skins.size()) + " meshes, " + std::to_string(furred) + " of them with fur, and " +
              std::to_string(groom->strands.counts.size()) + " strands";
    return !groom->skins.empty();
}
