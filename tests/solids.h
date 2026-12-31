// Simple solids and a camera, for tests of the core without Hydra.
#pragma once

#include "core/frame.h"
#include "core/mesh.h"
#include "core/scene.h"
#include "core/surfaceTone.h"

#include <pxr/base/gf/frustum.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace pxr;
using namespace usdcc_npr;

inline int failures = 0;

inline void check(bool ok, const std::string& what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++failures;
}

inline std::string text(double value) { return std::to_string(value); }
inline bool isNear(double a, double b, double tolerance) { return std::abs(a - b) <= tolerance; }

inline const auto kGoOn = [] { return false; };
// Where surfaces are and how dark, everywhere.
inline bool findTone(const Scene& scene, const Frame& frame, const std::vector<char>& wanted,
                     const std::optional<GfVec3d>& light, const std::function<bool()>& cancelled, SurfaceTone* tone,
                     int rays = kToneRays)
{
    return findSurfaces(scene, frame, wanted, cancelled, tone) &&
           findSurfaceTone(scene, frame, wanted, light, rays, {}, cancelled, tone);
}

// From z = 10 to the middle of the scene, with y up in the picture. That is 4 high at z = 0.
inline Frame frameOf(int width, int height, bool isParallel = true)
{
    GfFrustum frustum;
    frustum.SetPosition(GfVec3d(0, 0, 10));
    const double aspect = double(width) / double(height);
    if (isParallel)
        frustum.SetProjectionType(GfFrustum::Orthographic);
    const double half = isParallel ? 2.0 : 0.2;
    frustum.SetWindow(GfRange2d(GfVec2d(-half * aspect, -half), GfVec2d(half * aspect, half)));
    frustum.SetNearFar(GfRange1d(1.0, 100.0));
    Frame frame;
    frame.view = frustum.ComputeViewMatrix();
    frame.projection = frustum.ComputeProjectionMatrix();
    frame.width = width;
    frame.height = height;
    frame.window = GfRect2i(GfVec2i(0), width, height);
    return frame;
}

inline void addMesh(Scene* scene, const std::string& path, const MeshInput& input,
                    const std::vector<GfMatrix4d>& instances = {GfMatrix4d(1.0)}, bool shades = true)
{
    const auto mesh = std::make_shared<Mesh>();
    mesh->build(input);
    Placement placement;
    placement.instances = instances;
    placement.styles = {{}};
    placement.instanceStyles.assign(instances.size(), 0);
    placement.styles[0].marks.shades = shades;
    placement.mirror.material = SdfPath(path + "_Material");
    scene->setMesh(SdfPath(path), mesh, placement);
    scene->applyEdits();
}

// Corners in order around it.
inline MeshInput quad(const GfVec3f& a, const GfVec3f& b, const GfVec3f& c, const GfVec3f& d)
{
    MeshInput input;
    input.points = {a, b, c, d};
    input.triangles = {{0, 1, 2}, {0, 2, 3}};
    input.triangleFaces = {0, 0};
    return input;
}

// Level, from -half to half.
inline MeshInput sheet(float half, float z = 0.0f)
{
    return quad({-half, -half, z}, {half, -half, z}, {half, half, z}, {-half, half, z});
}

inline MeshInput ball(int around, double radius)
{
    MeshInput input;
    const int rows = around / 2;
    input.points.push_back(GfVec3f(0, 0, float(-radius)));
    for (int r = 1; r < rows; ++r)
        for (int i = 0; i < around; ++i)
        {
            const double up = M_PI * r / rows, turn = 2.0 * M_PI * i / around;
            input.points.push_back(GfVec3f(GfVec3d(std::sin(up) * std::cos(turn), std::sin(up) * std::sin(turn), -std::cos(up)) * radius));
        }
    input.points.push_back(GfVec3f(0, 0, float(radius)));
    const auto at = [&](int r, int i) { return r == 0 ? 0 : r == rows ? 1 + (rows - 1) * around : 1 + (r - 1) * around + i % around; };
    const auto add = [&](int a, int b, int c) {
        if (a == b || b == c || a == c)
            return;
        input.triangleFaces.push_back(int(input.triangles.size()));
        input.triangles.push_back(GfVec3i(a, b, c));
    };
    for (int r = 0; r < rows; ++r)
        for (int i = 0; i < around; ++i)
        {
            add(at(r, i), at(r, i + 1), at(r + 1, i + 1));
            add(at(r, i), at(r + 1, i + 1), at(r + 1, i));
        }
    return input;
}
