// What a painter looks at before the first stroke: for each pixel how much smoke is there, how lit it is, how hot and
// how far away. A ray for each pixel adds up what lies along it, which evens out much of what a volume is too rough in.
#pragma once

#include "core/frame.h"
#include "core/shapes.h"
#include "core/volume.h"

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/vec2d.h>
#include <pxr/base/gf/vec3d.h>

#include <functional>
#include <vector>

namespace usdcc_npr {

class Scene;

// Of the pixels of a frame's image.
struct ToneMap
{
    Field alpha;  // how much of what is behind the smoke it hides, from 0 to 1
    Field whole;  // the same if no surface stood in the smoke or before it
    // Of that smoke, the nearer the more it counts, also where a surface hides it: so a tone goes on to the surface,
    // and does not change beside it. 0 where there is none.
    Field lit;   // from 0 in its own shadow to 1 in full light
    // From 0 to 1. Of a volume that glows it is not that of the smoke but of the light that comes out of it: x / (1 + x)
    // for x of it, as an eye or a film has less and less of more and more light.
    Field heat;
    Field depth;  // of what is seen, as an image has it. 1 where nothing is
};

// A volume in the scene as a frame's camera sees it.
class Smoke
{
public:
    // `toWorld` is where the volume's object lies, and the volume has to stay as long as this does.
    //
    // `strength` is how much smoke with a density of 1 hides over a length of 1 in the scene: all but exp(-strength)
    // of what is behind it. If it is 0 the volume gets one with which its body just hides what is behind it. That
    // depends on the volume and on the side it is seen from, not on the size of the picture or how near it is.
    //
    // `hottest` is the heat that a map has as 1. If it is 0 that is the hottest place in the volume. One that glows
    // needs none.
    Smoke(const Volume& volume, const pxr::GfMatrix4d& toWorld, const Frame& frame, double strength,
          double hottest = 0.0);

    double strength() const { return _strength; }  // 0 if there is nothing to see
    double hottest() const { return _volume.glows ? 0.0 : _hottest; }  // 0 if nothing is hot, and of what glows
    pxr::GfVec3d middle() const { return 0.5 * (_corner(0) + _corner(7)); }
    // Where the smoke is along a direction that is one long, counted from a place in the world: its middle, and how far
    // it is from that on average (the deviation). Both change as evenly as the smoke does.
    pxr::GfVec2d spreadOn(const pxr::GfVec3d& from, const pxr::GfVec3d& way) const;
    // How much of the way between two places in the world is clear of it, from 0 to 1.
    double clearOn(const pxr::GfVec3d& from, const pxr::GfVec3d& to) const;
    // The place on that way up to which so much of it is clear. False if it is more to the end.
    bool findClear(const pxr::GfVec3d& from, const pxr::GfVec3d& to, double clear, pxr::GfVec3d* place) const;
    // How much smoke is at a place in the world.
    double densityAt(const pxr::GfVec3d& place) const { return _densityAt(_toGrid.Transform(place)); }

    // The light is that of paint: it comes from the upper left, in front of the picture. Surfaces of `scene`, which has
    // to be committed for the frame, hide the smoke behind them, unless the frame's settings say that nothing hides
    // anything. It may be null.
    //
    // `frame` may show another part of the picture than the one this was made for. `cancelled` is asked from more than
    // one thread. False if it says yes: the map is of no use then.
    bool look(const Frame& frame, const Scene* scene, const std::function<bool()>& cancelled, ToneMap* map) const;

private:
    // From one place in the world to another, as places in the grid. Halfway along it is 0.5 in both.
    struct Ray
    {
        pxr::GfVec3d start, way;
        double length;  // in the world
        pxr::GfVec3d at(double t) const { return start + way * t; }
    };
    Ray _rayOf(const pxr::GfVec3d& from, const pxr::GfVec3d& to) const;
    // The part of a ray that is in the box. False if none is.
    bool _span(const Ray& ray, double* from, double* to) const;
    pxr::GfVec3d _corner(int corner) const;
    double _densityAt(const pxr::GfVec3d& place) const
    {
        return std::max(double(_volume.at(_volume.density, place)), 0.0);
    }
    // How much smoke is on a part of a ray, in steps of so many voxels.
    double _smokeOn(const Ray& ray, double from, double to, double voxels) const;
    // How much smoke lies on the way through the body of the volume, for one who looks along `way`.
    double _usual(const pxr::GfVec3d& way) const;
    // For each voxel, how much smoke lies between it and the light. False if cancelled.
    bool _findShade(const pxr::GfVec3d& light, const std::function<bool()>& cancelled, std::vector<float>* shade) const;
    // Whether a voxel or one next to it has smoke. Places between voxels need what all of those around them have.
    bool _isNearSmoke(int x, int y, int z) const;
    double _litAt(const pxr::GfVec3d& place, const pxr::GfVec3d& light, const std::vector<float>& shade) const;

    const Volume& _volume;
    pxr::GfMatrix4d _toWorld, _toGrid;
    double _voxel = 0.0;  // its shortest side in the world
    double _strength = 0.0, _hottest = 0.0;
};

}  // namespace usdcc_npr
