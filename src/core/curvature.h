// Lines along the curvature of a surface, for marks that follow its form.
#pragma once

#include <pxr/base/gf/matrix3d.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/pxr.h>

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <tuple>
#include <vector>

namespace usdcc_npr {

class Mesh;

struct CurvatureNumbers
{
    std::vector<double> ofCorners;  // three for each triangle
    // For each triangle, if this is not empty: numbers that are so far apart are one, as on a ring, where they grow all the
    // way round. It is a power of two, so the lines of all steps up to that go on. 0 for a part without that.
    std::vector<double> periods;
    // For each triangle: whether its numbers are only the distance along the axis, as on a flat part, a ball, or one that is
    // too large.
    std::vector<char> isPlain;
};

// Numbers on a surface whose level lines go the way that it is bent the most, as the rings around a limb: three for each
// triangle, for its corners. They change by as much as a place moves, so they stand for the distance along an axis and are
// used as that is. Where the surface is flat or as a ball they are that distance, along `axis`.
//
// With `isAcross` the lines go the other way, along the limb. A small round part, such as the ball of an eye, has planes
// along the lines of what is around it.
//
// `corners` has three places for each triangle. Those at one place are one, and with `hasSharpEdges` not over a sharp edge:
// there the lines of both sides have nothing to do with each other. Empty when `cancelled` stopped it.
CurvatureNumbers numbersAlongCurvature(const std::vector<pxr::GfVec3d>& corners, const pxr::GfVec3d& axis, bool isAcross,
                                       bool hasSharpEdges, const std::function<bool()>& cancelled);

// Keeps them from one picture to the next. Only from the thread that draws a scene.
class CurvatureCache
{
public:
    // For a mesh at rest, in its own space once `toOwn` has stretched it.
    //
    // Those of a subdivision surface come from its cage, so they are the same however fine it is.
    struct Request
    {
        const Mesh* mesh;
        pxr::GfMatrix3d toOwn;
        pxr::GfVec3d axis;
        bool isAcross;
    };
    // Computes what is not there yet, many at once. False when `cancelled` stopped it.
    bool prepare(const std::vector<Request>& requests, const std::function<bool()>& cancelled);
    // What was prepared, or null. They are for a size of one, as all that is only scaled has the same: `scale` is what they
    // have to be multiplied by.
    std::shared_ptr<const CurvatureNumbers> find(const Request& request, double* scale) const;
    // At the end of a picture: forgets what was not asked for in the last few.
    void endPicture();

private:
    // The version of a geometry or the shape at rest, the stretch and the axis, and which way.
    using Key = std::tuple<uint64_t, std::array<int, 12>, bool>;
    struct Entry
    {
        std::shared_ptr<const CurvatureNumbers> numbers;
        int unused = 0;
        std::optional<Key> shape;  // of a mesh: the one that its numbers come from
    };
    static Key _keyOf(uint64_t of, const Request& request);
    std::map<Key, Entry> _ofMeshes;  // by the version of their geometry
    std::map<Key, Entry> _ofShapes;  // as they were computed. A mesh that moves has a new geometry in every picture, and
                                     // the same shape at rest
};

}  // namespace usdcc_npr
