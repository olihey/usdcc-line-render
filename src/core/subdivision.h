// Subdivision surfaces, by OpenSubdiv.
#pragma once

#include "core/surface.h"

#include <pxr/pxr.h>
#include <pxr/imaging/pxOsd/meshTopology.h>
#include <pxr/imaging/pxOsd/refinerFactory.h>

#include <opensubdiv/far/topologyRefiner.h>

#include <array>
#include <memory>
#include <vector>

namespace usdcc_npr {

// All of a subdivision surface but its points, which may change without the rest.
class SubdivisionTopology
{
public:
    // Null for what OpenSubdiv can't refine. `cage` has the surface's control cage as triangles, and
    // the pairs of points that become lines. Its points tell which of these are at one place.
    static std::shared_ptr<SubdivisionTopology> create(const pxr::PxOsdMeshTopology& topology, const MeshInput& cage);

    // How many points it needs.
    size_t pointCount() const { return size_t(_refiner->GetLevel(0).GetNumVertices()); }

private:
    friend class Subdivision;

    // The marks an edge of the cage can have, in the order of the lists in MeshInput.
    static constexpr int kMarks = 4;

    // Two edges at one place, where the mesh is split. `flipped` when they go in opposite directions.
    struct Twin
    {
        int edge, other;
        bool flipped;
    };

    // The refined mesh of one level and what is known of those before it, without points.
    struct Level
    {
        int level = 0;
        // For each level the points of the last one that its points become, and its twins.
        std::vector<std::vector<int>> finest;
        std::vector<std::vector<Twin>> twins;
    };

    const Level& _refine(int level);
    // The first levels, to measure the surface on.
    const OpenSubdiv::Far::TopologyRefiner& _coarse();
    // Frees what the two above made, which is many times larger than the triangles that come out. Not
    // when the points change, as in an animation: it is made only once for all of them then.
    void _release();

    pxr::PxOsdTopologyRefinerSharedPtr _refiner;
    std::unique_ptr<OpenSubdiv::Far::TopologyRefiner> _coarseRefiner;
    int _finestLevel = 0;
    std::array<std::vector<int>, kMarks> _markedEdges;  // of the cage
    std::vector<int> _straightPairs;  // forced lines between points that no face joins
    std::vector<Twin> _twins;  // of the cage
    Level _level;  // the one refined last
    int _shapes = 0;  // how many surfaces have been made of it
};

class Subdivision final : public Surface
{
public:
    // `cage` as for the topology.
    Subdivision(std::shared_ptr<SubdivisionTopology> topology, const MeshInput& cage);

    pxr::GfRange3d bounds() const override { return _bounds; }
    double error(int level) const override;
    int finestLevel() const override { return _topology->_finestLevel; }
    // Level 0 is the cage itself. On all others the points lie on the surface.
    bool adapts() const override { return true; }
    MeshInput tessellate(int level, double tolerance = 0.0) const override { return carry(_cage.rest, level, tolerance); }
    const MeshInput* cage() const override { return &_cage; }
    MeshInput carry(const pxr::VtVec3fArray& values, int level, double tolerance) const override;
    // Those that all faces around them are in one plane with: only then do they stay in it.
    MeshInput flatFaces() const override;

private:
    std::shared_ptr<SubdivisionTopology> _topology;
    MeshInput _cage;
    pxr::GfRange3d _bounds;
    double _bend = 0.0;  // the largest second difference of the cage's points
    // The errors of the first levels from 1 on, once one is asked for.
    mutable std::vector<double> _measured;
    // The same for each face of these levels and of the cage, and for all that comes of it.
    mutable std::vector<std::vector<double>> _faceErrors;
    void _measure() const;
};

}  // namespace usdcc_npr
