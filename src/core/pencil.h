// A pencil on paper, as a contact between the two: the lead leaves something wherever the paper is high enough
// for the pressure. No texture lies over a line, and nothing remembers what the paper already holds. The paper is
// here too, for whatever else is drawn on it.
#pragma once

#include "core/stroke.h"

#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec3f.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace usdcc_npr {

// The height of the paper at a place, as a normal distribution with a deviation of 1 has it. Bumps finer than a
// pixel are left out, and `lost` is the deviation they would have added.
struct Height
{
    double height = 0.0;
    double lost = 1.0;
};

// The paper of a picture, for grain that stays on it. Whatever it is made of, its heights are spread as a normal
// distribution's are: what touches a part of it touches that part of any sheet.
class Sheet
{
public:
    explicit Sheet(const Paper& paper);
    Height at(int x, int y) const;
    int size() const { return _size; }  // pixels until the sheet repeats, or 0 if it is all the same

private:
    // A sheet with a shape of its own, not the plain one.
    void _shape(const Paper& paper);

    int _size = 0;  // pixels until the sheet repeats
    double _lost = 1.0;
    std::vector<float> _heights;
};

// The last sheet that was asked for is kept: a viewport wants the same one for every picture.
std::shared_ptr<const Sheet> findSheet(const Paper& paper);

// For grain that stays on the lines: where a point of a stroke is on its object, and what is one pixel to the
// side of it. The paper is a noise in the object's space then.
struct GrainAnchor
{
    pxr::GfVec3d place = pxr::GfVec3d(0.0), side = pxr::GfVec3d(0.0);
    double level = 0.0;  // the size of the largest bumps there, as a power of 2
    uint32_t key = 0;
    bool isSet = false;
};

// One for each point of the strokes, set for those that are drawn with a pencil and know their place.
std::vector<GrainAnchor> findGrainAnchors(const Strokes& strokes, const StyleTable& styles);

// The paper at a part `t` of the way between two points of a stroke, and `side` pixels to its side.
Height heightOnLine(const GrainAnchor& a, const GrainAnchor& b, double t, double side, const Paper& paper);

// The part of a whole sheet that lies lower than a pixel's paper, from 0 to 1.
double partBelow(const Height& height);

// The part of a pixel's paper that is touched by what leaves the lowest part `open` of a whole sheet alone.
// `soft` is how gradually the contact begins, as a part of the paper's roughness.
double touchedPart(const Height& height, double open, double soft);

// The part of the paper that the lead touches in a pixel at some distance from the middle of a line. The line is
// `width` pixels wide there, and `usual` where nothing makes it thinner: a thinner line presses less.
double touchAt(const Pencil& pencil, double distance, double width, double usual);

// How dark a pixel gets, from 0 to 1, where the lead touches that part of the paper. This is the mean over all
// bumps that are lost in the pixel, so a line has the same tone at any resolution.
double coatAt(const Pencil& pencil, double touch, const Height& height);

// What a pixel is covered by after another coat: the more there is, the less sticks.
double addCoat(double before, double coat);

// How much harder a pastel presses at a place than elsewhere, `along` pixels of the reference from where its stroke
// begins and `across` from -1 to 1 between its borders: the same for all of a stroke with that key. Its mean is 1.
double streakAt(double along, double across, uint32_t key);

// What a crayon leaves at a place, where wax of that thickness lies already: wax fills the hollows, so the next
// stroke finds more to stick to. Its lumps are `scale` times as large (see StyleTable::scale()).
struct WaxDab
{
    double cover = 0.0;  // how much of the pixel it covers
    double thick = 0.0;  // about 1 at most, in lumps
};
WaxDab waxAt(const Pencil& crayon, double touch, const Height& height, double before, int x, int y,
             double scale = 1.0);

// The color of wax over what lies there, which shows through a little: `covered` is how much of it there is.
pxr::GfVec3f waxColor(const pxr::GfVec3f& color, const pxr::GfVec3f& under, double covered);

// The mean opacity over the width of a line, for a file that can't have grain.
double pencilTone(const Pencil& pencil);

}  // namespace usdcc_npr
