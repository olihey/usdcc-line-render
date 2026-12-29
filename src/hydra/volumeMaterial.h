// What a material says about the colors of smoke and fire. It is read from MaterialX: the light that comes out of a
// volume has to be a function of one of its fields, as it is in most fires.
#pragma once

#include "core/volume.h"

#include <pxr/pxr.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/tf/token.h>
#include <pxr/imaging/hd/sceneIndex.h>
#include <pxr/usd/sdf/path.h>

#include <cstddef>
#include <functional>
#include <string>

PXR_NAMESPACE_OPEN_SCOPE

struct HdUsdccNprVolumeMaterial
{
    // The field that light comes from, and how much light, for a number of it: red, green and blue over a length of 1
    // in the scene. Without a name nothing glows.
    TfToken heat;
    std::function<GfVec3f(float)> light;
    // Whether there is smoke, how much of the light that falls on it goes on from there, and how much a density of 1
    // takes away over a length of 1.
    bool hasSmoke = false;
    GfVec3f albedo{0.0f};
    float dims = 0.0f;

    size_t key = 0;       // another one for another light
    std::string problem;  // what can't be read of it, if there is something
};

// Of a material prim of a scene.
HdUsdccNprVolumeMaterial HdUsdccNprReadVolumeMaterial(HdSceneIndexBaseRefPtr const& scene, SdfPath const& id);

// Gives a look the colors of a material, one for each of the tones and one for each of the cuts of the heat that the
// look has. `look->hottest` is the heat with the last color; without one that is where the color changes no more.
void HdUsdccNprTakeSmokeColors(HdUsdccNprVolumeMaterial const& material, usdcc_npr::VolumeLook* look);
void HdUsdccNprTakeHeatColors(HdUsdccNprVolumeMaterial const& material, usdcc_npr::VolumeLook* look);

PXR_NAMESPACE_CLOSE_SCOPE
