// What a texture says of a surface: how much of what is behind it shows through it from place to place, or where it is
// cut out and not there at all.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/gf/matrix3d.h>
#include <pxr/base/gf/vec2d.h>
#include <pxr/base/tf/token.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace usdcc_npr {

class ClearMap
{
public:
    // What there is beyond the borders of the texture.
    enum class Wrap
    {
        kRepeat,
        kMirror,
        kClamp,
        kOutside,  // one value everywhere. The texture's own values do not run into it.
    };

    // How the texture lies on a surface. A place on it is the surface's coordinates, as a row and with a 1 behind them,
    // times `transform`: (0, 0) is one corner of the texture and (1, 1) the one opposite.
    struct Layout
    {
        Wrap wrap[2] = {Wrap::kRepeat, Wrap::kRepeat};
        double outside = 0.0;  // the value for kOutside
        pxr::GfMatrix3d transform{1.0};
    };

    // A surface that is there, or not there where a value is above `at`. Where it is, it lets `there` through.
    struct Cut
    {
        float at = 0.5f;
        float there = 0.0f;
    };

    // `values` has a row after the other, beginning at (0, 0). Each says how much shows through, from 0 to 1. With a
    // cut it is there or not, and nothing between. Without one the values count in eighths.
    ClearMap(int width, int height, std::vector<float> values, const Layout& layout, std::optional<Cut> cut);

    // Whether anything shows through anywhere.
    bool isClear() const;
    bool isCutOut() const { return _cut.has_value(); }

    // The cut of values that are those of a cut-out: nearly all of them are either 1 or one lower value, and what is
    // between is where one goes over into the other. Nothing for any others.
    static std::optional<Cut> findCut(int width, int height, const std::vector<float>& values);

    // Each level has half the width and height of the one before, and the last one a single value.
    int levelCount() const { return int(_levels.size()); }
    // The level where a pixel has one to two values, if the first one has 2 to the power of `fineness` of them.
    int levelFor(double fineness) const;
    int width(int level = 0) const { return _levels[size_t(level)].width; }
    int height(int level = 0) const { return _levels[size_t(level)].height; }
    // How much larger an area is in values of the first level than in the surface's coordinates.
    double density() const;

    // How much shows through at a place given by the surface's coordinates. Nothing for what is no number.
    float at(const pxr::GfVec2d& place, int level) const;

    // A part of a straight way over the surface, from 0 to 1, where the same shows through everywhere.
    struct Piece
    {
        double from, to;
        float through;
    };
    // All of them, in order. They are calculated and not looked for, so none is too short to be found.
    void cross(const pxr::GfVec2d& from, const pxr::GfVec2d& to, int level, std::vector<Piece>* pieces) const;
    // The same for a way along the side of a triangle whose third corner is at `inside`, a little inside of it: on the
    // side itself the values on both sides of a texture's border may be as close to each other as rounding.
    void crossBeside(const pxr::GfVec2d& from, const pxr::GfVec2d& to, const pxr::GfVec2d& inside, int level,
                     std::vector<Piece>* pieces) const;
    // How long a way is in the values of a level.
    double lengthOf(const pxr::GfVec2d& from, const pxr::GfVec2d& to, int level) const;

    // A part of the border between what is there and a hole.
    struct Trace
    {
        // As the parts of the triangle's second and third corner in each. The first one is not repeated at the end.
        std::vector<pxr::GfVec2d> points;
        bool closed = false;
    };
    // The border of a cut-out on a triangle with these coordinates, without what runs along the triangle's sides.
    // `detail` is how many times a value has twice the size of a pixel, and the curves follow the map as closely as
    // that needs.
    void trace(const pxr::GfVec2d corners[3], int level, int detail, std::vector<Trace>* traces) const;

    // Whether what lets so much through is a hole.
    static bool isHole(float through) { return through >= 1.0f; }

private:
    struct Level
    {
        int width, height;
        std::vector<float> values;
        float cut;
    };

    pxr::GfVec2d _place(const pxr::GfVec2d& coordinates, const Level& level) const;
    bool _isOutside(const Level& level, const pxr::GfVec2d& place) const;
    float _value(const Level& level, long x, long y) const;
    float _through(float cut, double value) const;
    void _cross(const pxr::GfVec2d& a, const pxr::GfVec2d& b, int level, std::vector<Piece>* pieces) const;

    std::vector<Level> _levels;
    Layout _layout;
    std::optional<Cut> _cut;
    float _throughOutside = 0.0f;
};

// What a material says of how much shows through: a number, or a map that is only made when a frame needs it.
struct ClearMaterial
{
    float through = 0.0f;
    // Null if there is no map. It may give null, and then nothing shows through.
    std::function<std::shared_ptr<const ClearMap>()> load;
    std::string key;           // the same for maps that are the same
    pxr::TfToken coordinates;  // the name of those by which the map lies on a mesh
    // Where on the map all of a mesh is that has no such coordinates, as the material says it: a renderer shows the
    // texture's color at this place there.
    pxr::GfVec2d fallback{0.0};
};

}  // namespace usdcc_npr
