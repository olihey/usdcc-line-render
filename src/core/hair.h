// What strands of a groom and tufts on a skin have in common: where the camera sees them, how many are wanted at a place,
// and how one becomes strokes. See strandLines.h and tufts.h.
#pragma once

#include "core/frame.h"
#include "core/scene.h"
#include "core/stroke.h"

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/rect2i.h>
#include <pxr/base/gf/vec2d.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3d.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace usdcc_npr {

// The camera of a frame, and where it sees a place.
class HairCamera
{
public:
    explicit HairCamera(const Frame& frame);

    struct Seen
    {
        pxr::GfVec2d clip{0.0};  // from -1 to 1 in the window
        pxr::GfVec2f p{0.0f};    // pixels
        float depth = 0.0f;      // 0 at the near plane, 1 at the far one
        double distance = 0.0;   // along the camera's axis
        bool isInside = false;   // before the camera, and not too far beyond the window to be followed
    };
    Seen at(const pxr::GfVec3d& world) const;
    // One long, from a place towards the camera.
    pxr::GfVec3d toEye(const pxr::GfVec3d& world) const { return _hasPerspective ? (_eye - world).GetNormalized() : _back; }
    // Where the way from the camera to a place starts.
    pxr::GfVec3d start(const Seen& seen) const { return _fromClip.Transform(pxr::GfVec3d(seen.clip[0], seen.clip[1], -1.0)); }
    // The distance of a depth as Seen has it, and the place of a pixel that far away.
    double distanceOf(double depth) const;
    pxr::GfVec3d worldAt(const pxr::GfVec2f& p, double distance) const;
    // How many pixels a length of 1 is that far away.
    double pixelsAt(double distance) const { return 1.0 / (_pixel * (_hasPerspective ? distance : 1.0)); }
    // What the numbers of a place on an object are divided by: see StrokePoint::place.
    double divisor(double distance) const { return _hasPerspective ? distance : 1.0; }

private:
    pxr::GfRect2i _window;
    pxr::GfMatrix4d _view, _projection, _toClip, _fromClip;
    bool _hasPerspective;
    double _pixel;
    pxr::GfVec3d _eye, _back;
};

// A place along a hair.
struct HairPoint
{
    pxr::GfVec3d world;
    pxr::GfVec3d own;    // on its object, in the object's own axes and the world's unit
    double width = 0.0;  // in the world. Only where the hair has widths
};

// A hair as it is, from where it starts, and the strokes that come from it.
struct Hair
{
    std::vector<HairPoint> points;
    bool hasWidths = false;
    bool isClosed = false;  // its last point is its first again
    double pen = 0.0;       // pixels: how wide it is, or where it has widths, how wide it is at least where it starts
    // Pixels: how wide its style is. A style that is drawn by hand has the width of a line from it, and leaves a hair
    // as wide as it is if it knows this. 0: it does not.
    double usual = 0.0;
    int style = 0, primId = -1, instanceId = 0, elementId = 0;
    uint32_t key = 0;  // its own number
    // Linear, in place of that of its style, and the second one on a brush with oil paint. See Stroke.
    std::optional<pxr::GfVec3f> color = {}, mixColor = {};
    bool isFilling = false;  // whether it is paint that fills a surface
    // Of one with widths: so far around its middle, as a part of half its width, it must also be free of what is in
    // front of it, or it is hidden there. Its own object, the instance `skin` of the scene, does not count. 0: only its
    // middle is asked.
    double clear = 0.0;
    int skin = -1;
    // If there is one, the far end of the hair is left out up to the first place for which this is true.
    std::function<bool(const pxr::GfVec3d& world)> reaches;
};

// What one thread found: strokes whose points count from 0.
struct HairStrokes
{
    std::vector<StrokePoint> points;
    std::vector<Stroke> strokes;
};

class HairDrawer
{
public:
    // The scene has to be committed for the frame. `scale`: pixels of this picture for a pixel of the settings.
    HairDrawer(const Scene& scene, const Frame& frame, double scale);

    const HairCamera& camera() const { return _camera; }
    double scale() const { return _scale; }
    // Towards the light, one long.
    const pxr::GfVec3d& light() const { return _light; }

    // How many hairs there would be on a piece of skin at that distance if all were wanted: `spacing` pixels from one to
    // the next, as lengths of a style are. The area is that in the world.
    double most(double area, double distance, float spacing) const;
    // No part is more than this, with a rest up to kRest, for who wants to know without a ray.
    static double mostPart(float shadow);
    // Which part of them is wanted at a place: all at the rim, `shadow` of them where it is dark, and `rest` in the light.
    // `faces` is the skin there, which throws no shadow on itself, and has no instance if nothing is known of it.
    // `facing` gets how much the skin faces the camera: less than 0 on the far side.
    double part(const pxr::GfVec3d& root, const pxr::GfVec3d& normal, const Faces& faces, float shadow, double rest,
                double* facing) const;
    // Hardly any, so that a surface in the light is not bare.
    static constexpr double kRest = 0.03;
    // The skin that faces the camera less than this has no part.
    static constexpr double kFarthest = -0.45;

    // The shadow that something throws on a place of a skin.
    struct Shadow
    {
        double dark = 1.0;  // how dark it is: 0 is none
        // The skin that is asked whether it is in the shadow: from the place so far, and half as far as `aside` to each
        // side. The place is as dark as the part of that which is. Both 0: the place alone is asked.
        pxr::GfVec3d along{0.0}, aside{0.0};
    };
    // How light a place on a skin is, from 0 to 1, as the tone of marks has it: see surfaceTone.cpp. `rays` look for
    // what is around it, each turned by `key`.
    double lightAt(const pxr::GfVec3d& root, const pxr::GfVec3d& normal, const Faces& faces, uint32_t key, int rays,
                   const Shadow& shadow) const;

    // What is seen of a hair, each run a stroke. Surfaces hide it, if the frame has them hide lines.
    void draw(const Hair& hair, HairStrokes* found) const;

private:
    // Whether surfaces let a place of a hair be seen. `why` says why not.
    bool _sees(const pxr::GfVec3d& world, StrokeEnd* why) const;
    // Whether something other than the instance `skin` lies before a place.
    bool _covers(const pxr::GfVec3d& world, int skin) const;

    const Scene& _scene;
    HairCamera _camera;
    bool _hides;
    double _scale;
    pxr::GfVec3d _light;
    double _reach;  // how far away something can throw a shadow
};

// Draws `count` hairs on all threads, and adds their strokes in the order of the hairs. `made` gets how many more there
// are. False when `cancelled` stopped it.
bool drawHairs(size_t count, const std::function<void(size_t, HairStrokes*)>& draw, const std::function<bool()>& cancelled,
               Strokes* strokes, size_t* made);

// The same number for the same path, in every run.
uint32_t hairKeyOf(const pxr::SdfPath& path);

}  // namespace usdcc_npr
