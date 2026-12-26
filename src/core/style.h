// How lines look: by the reason they are drawn, by whether something hides them, and by what a prim
// asks for.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/usd/sdf/path.h>

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <vector>

namespace ulr {

// Why a line is drawn. A line has one type; of several that apply, the last one here. That is also
// the order lines are drawn in, so an outline lies over a crease.
enum LineType : int
{
    kLineIntersection,  // where two surfaces run through each other
    kLineCrease,        // a sharp edge, or one between two parts of a mesh
    kLineBorder,        // the open edge of a surface
    kLineAuthored,      // a forced edge
    kLineOutline,       // where a surface turns away from the camera
    kLineTypeCount,
};

// "outline", say: what settings, stages and files call it.
const char* lineTypeName(LineType type);

struct LineStyle
{
    bool show = true;
    float width = 1.5f;                       // pixels
    pxr::GfVec3f color = pxr::GfVec3f(0.0f);  // linear
    float opacity = 1.0f;
    // Lengths of dashes and gaps in turn, as multiples of the width. Empty for a solid line.
    std::vector<float> dashes;
};

// The parts of a style that someone chose. The rest comes from the style underneath.
struct StyleEdits
{
    std::optional<bool> show;
    std::optional<float> width;
    std::optional<pxr::GfVec3f> color;
    std::optional<float> opacity;
    std::optional<std::vector<float>> dashes;

    void apply(LineStyle* style) const;
};

// The styles a prim asks for, by path. An empty path leaves the choice to the prims above, and the
// root path, which no style has, asks for none whatever those say.
struct StyleBinding
{
    pxr::SdfPath all, hidden;
    std::array<pxr::SdfPath, kLineTypeCount> types;

    // This one, completed by what `above` says.
    StyleBinding over(const StyleBinding& above) const;
    // Some order, the same only within one process.
    bool operator<(const StyleBinding& other) const;
};

// What the renderer's settings say about styles.
struct StyleSettings
{
    LineStyle line;
    std::array<StyleEdits, kLineTypeCount> types;
    StyleEdits hidden;
};

// Styles that are drawn as one, in one color: nothing goes between them.
struct StyleLayer
{
    pxr::GfVec3f color;
    float opacity;
    std::vector<int> styles;  // in the order they are drawn in
};

// The finished styles of one frame.
class StyleTable
{
public:
    // For each binding: a style for every type of visible lines, and one for every type of hidden
    // ones. A later step wins: the settings, the settings for the type, the prim's style, the prim's
    // style for the type.
    //
    // A hidden line has the color and the opacity of the visible line of its type. Unless something
    // asks for more it is not shown; if it is, it is dashed and half as wide as `settings.line`.
    using Find = std::function<const StyleEdits*(const pxr::SdfPath&)>;
    StyleTable(const StyleSettings& settings, Find find);

    // The index of the binding's first style. Add an index() to it.
    int add(const StyleBinding& binding);
    static int index(LineType type, bool hidden) { return (hidden ? 0 : kLineTypeCount) + type; }
    // Hidden lines first, then the types in their order.
    static int drawOrder(int style) { return style % (2 * kLineTypeCount); }

    const std::vector<LineStyle>& styles() const { return _styles; }
    // Whether a line of this style leaves a mark.
    bool draws(int style) const
    {
        const LineStyle& s = _styles[size_t(style)];
        return s.show && s.width > 0.0f && s.opacity > 0.0f;
    }
    // Every style that leaves a mark, from the first layer to the last one drawn.
    std::vector<StyleLayer> layers() const;

private:
    StyleSettings _settings;
    Find _find;
    std::map<StyleBinding, int> _known;
    std::vector<LineStyle> _styles;
};

}  // namespace ulr
