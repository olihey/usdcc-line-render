// The three ways to draw smoke, with nothing but strokes of the renderer's own media. See README.md.
#pragma once

#include "shapes.h"
#include "tone.h"

#include "core/rasterizer.h"

#include <pxr/usd/sdf/path.h>

#include <map>
#include <memory>
#include <string>

// Linear colors.
struct Palette
{
    pxr::GfVec3f ground, shadow, body, light, hot;
};

extern const std::map<std::string, Palette> kPalettes;
// The color of a sheet of paper.
extern const pxr::GfVec3f kSheet;

// Seconds, from some time on.
double now();

// A linear number as a screen shows it.
float fromLinear(float v);

// Over a ground of one color. The picture's rows count from the bottom, a file's from the top.
bool writePicture(const std::string& path, const usdcc_npr::Image& image, const pxr::GfVec3f& ground);

// The looks of a picture, by name, and the table that the renderer draws from.
class Looks
{
public:
    usdcc_npr::StyleSettings settings;

    usdcc_npr::StyleEdits& operator[](const std::string& name) { return _edits[pxr::SdfPath("/" + name)]; }

    // A look at a width. Paint and watercolor take the width of a brush from its style, not from a stroke's points,
    // so each width is a style of its own. The type is the order: a later one is drawn over an earlier one.
    int style(const std::string& name, usdcc_npr::LineType type, float width)
    {
        if (!_table)
            _table = std::make_unique<usdcc_npr::StyleTable>(settings, [this](const pxr::SdfPath& path) {
                const auto found = _edits.find(path);
                return found == _edits.end() ? nullptr : &found->second;
            });
        const pxr::SdfPath sized("/" + name + "_" + std::to_string(int(std::lround(width * 4.0f))));
        if (!_edits.count(sized))
        {
            usdcc_npr::StyleEdits edits = _edits[pxr::SdfPath("/" + name)];
            edits.width = width;
            _edits[sized] = edits;
        }
        usdcc_npr::StyleBinding binding;
        binding.all = sized;
        return _table->add(binding) + usdcc_npr::StyleTable::index(type, false);
    }
    const usdcc_npr::StyleTable& table() const { return *_table; }

private:
    std::map<pxr::SdfPath, usdcc_npr::StyleEdits> _edits;
    std::unique_ptr<usdcc_npr::StyleTable> _table;
};

// What the tones are cut from: the tone map, blurred a little. `lit` and `heat` are times `alpha` here, so that
// those of several frames can be added.
struct Soft
{
    Field alpha, lit, heat;
};

Soft softOf(const ToneMap& map, double smooth);
// `a` of the first and `b` of the second.
Soft mixOf(const Soft& first, float a, const Soft& second, float b);

struct Tones
{
    Field alpha, lit, heat;
    // Where there is smoke, where it is not in shadow, where it is in the light, and where it is hot. Each is above 0
    // inside, and all are inside the first.
    Field smoke, body, light, hot;
    // The same from the light side: where it is not in the light, and where it is in shadow.
    Field notLight, shadow, notHot;
    float low = 0.0f, high = 0.0f;  // the tones between which the body is
    bool hasHeat = false;
};

// Cuts the tones. Without `low` and `high` they are cut so that shadow and light each get their part of this
// picture, whatever the light does to this volume. With them they are cut at those tones, the same in every picture.
Tones tonesOf(const Soft& soft, double shadowPart, double lightPart, float low = -1.0f, float high = -1.0f);
Tones tonesOf(const ToneMap& map, double smooth, double shadowPart, double lightPart);

// The tone map as it is, for comparison: no shapes, only how lit the smoke is.
usdcc_npr::Image softPicture(const ToneMap& map, const Palette& palette);

// The tones as areas of one color each, filled pixel by pixel: what a fill in the rasterizer would give, to compare.
usdcc_npr::Image filled(const Tones& tones, const Palette& palette);

// Several pictures side by side at half their size, each over its own ground, with white between them.
usdcc_npr::Image sheetOf(const std::vector<std::pair<const usdcc_npr::Image*, pxr::GfVec3f>>& pictures, int columns);

struct Drawn
{
    usdcc_npr::Image image;
    size_t strokes = 0;
    double seconds = 0.0;
};

// 1. Outlines: the border of the smoke and of each tone, as a brush pen draws them.
Drawn outlines(const Tones& tones, int width, int height);

enum class Fill
{
    kInk,
    kGouache,
};

// 2. Flat shapes: each tone an area of one color, the darkest first and the lighter ones over it.
Drawn flatShapes(const Tones& tones, const Palette& palette, Fill fill, int width, int height);

// The same in watercolor, which goes from light to dark: a pale wash over all the smoke, then one over all that is
// not in the light, then one over the shadow. Each dries before the next. What is hot stays bare paper.
Drawn washes(const Tones& tones, const Palette& palette, bool wet, int width, int height);

// 3. Strokes carried by the smoke: places in the volume that the camera sees, each a stroke of a brush in oil, in
// the tone of the picture at its place, and along the forms. A place keeps its brush for as long as it is there, and
// its stroke the way it went: `way` of each is read, and `way` and `tone` are set.
Drawn carried(const Tones& tones, std::vector<Seed>& seeds, const Palette& palette, int key, int width, int height);
