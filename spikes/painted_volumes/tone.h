// What a painter looks at before the first stroke: for each pixel how much smoke is there, how lit it is and how hot.
// One ray for each pixel adds up what lies along it, which smooths what a turbulent volume has too much of.
#pragma once

#include "grid.h"

#include <pxr/base/gf/vec2f.h>

#include <cstdint>
#include <vector>

struct Camera
{
    pxr::GfVec3d eye, right, up, back;  // `back` points from the scene to the eye
    double tanHalf = 0.3;               // of half the angle from the bottom of the picture to its top
};

// A camera that sees all of a volume from its front, a little from the side and from above.
Camera cameraFor(const Volume& volume, int width, int height);
// The same for a box in the world, which can hold the volume at more than one time.
Camera cameraFor(const pxr::GfVec3d& low, const pxr::GfVec3d& high, int width, int height);
// Makes a box in the world as large as it must be to hold a volume.
void extend(const Volume& volume, pxr::GfVec3d* low, pxr::GfVec3d* high);

// Rows count from the bottom, as in the renderer's pictures.
struct ToneMap
{
    int width = 0, height = 0;
    std::vector<float> alpha;  // how much of what is behind the smoke it hides
    std::vector<float> lit;    // from 0 in its own shadow to 1 in full light, of the smoke that is seen. 0 without smoke
    std::vector<float> heat;   // from 0 to 1, of the smoke that is seen
};

// A place in the smoke that the camera sees.
struct Seed
{
    pxr::GfVec2f pixel;
    float depth;  // distance from the camera
    float lit, heat;
    pxr::GfVec3d world{0.0};  // where it is
    uint32_t id = 0;          // the same for as long as it is there
    pxr::GfVec2f way{0.0f};   // along which its stroke went the last time. 0 if it had none yet
    int tone = -1;            // of its stroke the last time. -1 if it had none yet
};

class Marcher
{
public:
    // The light comes from the upper left and a little from the front, as it does for paint. `thick` is how much
    // smoke a ray through the body of the volume meets: at 4 it hides all but 2 % of what is behind it.
    // Without `seesForm` smoke is lit only by how much smoke lies between it and the light.
    // With a `strength`, that of another frame, the smoke hides as much as it did there, and `thick` does not count.
    Marcher(const Volume& volume, const Camera& camera, int width, int height, double thick, bool seesForm = true,
            double strength = 0.0);
    double strength() const { return _strength; }

    ToneMap toneMap() const;
    // Places in the volume, more where there is more smoke, that at least `clear` of the way to the camera is clear
    // for. The same for one `key`.
    std::vector<Seed> seeds(int count, double clear, int key) const;
    // A place in the world as it is in this frame: where it is in the picture, and how lit and how hot. Also how much
    // smoke is at the place and how much of the way to the camera is clear. False if it is not in the picture.
    bool see(const pxr::GfVec3d& world, Seed* seed, float* density, float* clear) const;
    // How the smoke moves at a place in the world, in the world's units a second. 0 if the volume does not say.
    pxr::GfVec3d flow(const pxr::GfVec3d& world) const;

    double seconds = 0.0;  // that the light took

private:
    pxr::GfVec3d _ray(double x, double y) const;
    // Where a ray is in the volume: from `near` to `far`, in the world's units. False if it misses.
    bool _span(const pxr::GfVec3d& origin, const pxr::GfVec3d& way, double* near, double* far) const;
    float _litAt(const pxr::GfVec3d& place) const;
    // Of a place in the grid: its pixel and its distance from the camera along the way it looks. False behind it.
    bool _project(const pxr::GfVec3d& place, pxr::GfVec2f* pixel, double* depth) const;
    // How much of the way from the camera to a place in the grid is clear.
    double _clearTo(const pxr::GfVec3d& place) const;

    const Volume& _volume;
    Camera _camera;
    int _width, _height;
    bool _seesForm;
    pxr::GfMatrix4d _toGrid;
    pxr::GfVec3d _eye;       // in the grid
    pxr::GfVec3d _light;     // the way to it, in the world
    double _step;            // the world's units
    double _strength = 1.0;  // how much a unit of the world of full density hides, as an exponent
    std::vector<float> _shade;  // the smoke between each voxel and the light
};
