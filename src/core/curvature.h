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

// Numbers on a surface whose level lines go the way that it is bent the most, as the rings around a limb: three for each
// triangle, for its corners. They change by as much as a place moves, so they stand for the distance along an axis and are
// used as that is. Where the surface is flat or as a ball they are that distance, along `axis`.
//
// With `isAcross` the lines go the other way, along the limb.
//
// `corners` has three places for each triangle. Those at one place are one, and with `hasSharpEdges` not over a sharp edge:
// there the lines of both sides have nothing to do with each other. Empty when `cancelled` stopped it.
std::vector<double> numbersAlongCurvature(const std::vector<pxr::GfVec3d>& corners, const pxr::GfVec3d& axis, bool isAcross,
                                          bool hasSharpEdges, const std::function<bool()>& cancelled);

// Keeps them from one picture to the next. Only from the thread that draws a scene.
class CurvatureCache
{
public:
    // Those of a mesh at rest, in its own space once `toOwn` has stretched it. They are for a size of one, as all that
    // is only scaled has the same: `scale` is what they have to be multiplied by. Null when `cancelled` stopped it.
    //
    // Those of a subdivision surface come from its cage, so they are the same however fine it is.
    std::shared_ptr<const std::vector<double>> find(const Mesh& mesh, const pxr::GfMatrix3d& toOwn, const pxr::GfVec3d& axis,
                                                    bool isAcross, const std::function<bool()>& cancelled, double* scale);
    // At the end of a picture: forgets what was not asked for in the last few.
    void endPicture();

private:
    // The version of a geometry or the shape at rest, the stretch and the axis, and which way.
    using Key = std::tuple<uint64_t, std::array<int, 12>, bool>;
    struct Entry
    {
        std::shared_ptr<const std::vector<double>> numbers;
        int unused = 0;
        std::optional<Key> shape;  // of a mesh: the one that its numbers come from
    };
    std::map<Key, Entry> _ofMeshes;  // by the version of their geometry
    std::map<Key, Entry> _ofShapes;  // as they were computed. A mesh that moves has a new geometry in every picture, and
                                     // the same shape at rest
};

}  // namespace usdcc_npr
