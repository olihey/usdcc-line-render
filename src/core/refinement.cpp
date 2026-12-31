#include "core/refinement.h"

#include "core/blocks.h"

#include <opensubdiv/far/topologyLevel.h>
#include <opensubdiv/sdc/bilinearScheme.h>
#include <opensubdiv/sdc/catmarkScheme.h>
#include <opensubdiv/sdc/loopScheme.h>

#include <vector>

using namespace pxr;
namespace Far = OpenSubdiv::Far;
namespace Sdc = OpenSubdiv::Sdc;

namespace usdcc_npr {

namespace {

constexpr size_t kPointsPerBlock = 2048;

// The names of the methods in these are what Sdc::Scheme asks for.

// How much of each point around it a new point has.
class Mask
{
public:
    using Weight = double;

    // Makes room for this many. What was there is lost.
    void reserve(int vertices, int edges, int faces)
    {
        const auto grow = [](std::vector<double>* weights, int count) {
            if (weights->size() < size_t(count))
                weights->resize(size_t(count));
        };
        grow(&_vertices, vertices);
        grow(&_edges, edges);
        grow(&_faces, faces);
        _vertexCount = _edgeCount = _faceCount = 0;
        _isForCenters = false;
    }

    int GetNumVertexWeights() const { return _vertexCount; }
    int GetNumEdgeWeights() const { return _edgeCount; }
    int GetNumFaceWeights() const { return _faceCount; }
    void SetNumVertexWeights(int count) { _vertexCount = count; }
    void SetNumEdgeWeights(int count) { _edgeCount = count; }
    void SetNumFaceWeights(int count) { _faceCount = count; }
    const double& VertexWeight(int i) const { return _vertices[size_t(i)]; }
    const double& EdgeWeight(int i) const { return _edges[size_t(i)]; }
    const double& FaceWeight(int i) const { return _faces[size_t(i)]; }
    double& VertexWeight(int i) { return _vertices[size_t(i)]; }
    double& EdgeWeight(int i) { return _edges[size_t(i)]; }
    double& FaceWeight(int i) { return _faces[size_t(i)]; }
    bool AreFaceWeightsForFaceCenters() const { return _isForCenters; }
    void SetFaceWeightsForFaceCenters(bool isForCenters) { _isForCenters = isForCenters; }

private:
    std::vector<double> _vertices, _edges, _faces;
    int _vertexCount = 0, _edgeCount = 0, _faceCount = 0;
    bool _isForCenters = false;
};

struct AroundFace
{
    int count;

    int GetNumVertices() const { return count; }
};

struct AroundEdge
{
    const Far::TopologyLevel& level;
    int edge;

    int GetNumFaces() const { return level.GetEdgeFaces(edge).size(); }
    float GetSharpness() const { return level.GetEdgeSharpness(edge); }
    void GetChildSharpnesses(const Sdc::Crease&, float sharpness[2]) const
    {
        sharpness[0] = sharpness[1] = GetSharpness() - 1.0f;
    }
    void GetNumVerticesPerFace(int counts[]) const
    {
        const Far::ConstIndexArray faces = level.GetEdgeFaces(edge);
        for (int i = 0; i < faces.size(); ++i)
            counts[i] = level.GetFaceVertices(faces[i]).size();
    }
};

struct AroundPoint
{
    const Far::TopologyLevel &level, &next;
    int point, child;

    int GetNumEdges() const { return level.GetVertexEdges(point).size(); }
    int GetNumFaces() const { return level.GetVertexFaces(point).size(); }
    float GetSharpness() const { return level.GetVertexSharpness(point); }
    float* GetSharpnessPerEdge(float sharpness[]) const
    {
        const Far::ConstIndexArray edges = level.GetVertexEdges(point);
        for (int i = 0; i < edges.size(); ++i)
            sharpness[i] = level.GetEdgeSharpness(edges[i]);
        return sharpness;
    }
    float GetChildSharpness(const Sdc::Crease&) const { return next.GetVertexSharpness(child); }
    float* GetChildSharpnessPerEdge(const Sdc::Crease& crease, float sharpness[]) const
    {
        const int count = GetNumEdges();
        std::vector<float> own(static_cast<size_t>(count));
        GetSharpnessPerEdge(own.data());
        crease.SubdivideEdgeSharpnessesAroundVertex(count, own.data(), sharpness);
        return sharpness;
    }
};

int oppositeOn(const Far::TopologyLevel& level, int edge, int point)
{
    const Far::ConstIndexArray ends = level.GetEdgeVertices(edge);
    return ends[0] == point ? ends[1] : ends[0];
}

// The sums below start with 0 and are in the order OpenSubdiv has: another one would be rounded in another way.

template <Sdc::SchemeType kScheme>
void refine(const Far::TopologyRefiner& refiner, int level, const GfVec3d* from, GfVec3d* to)
{
    const Far::TopologyLevel &parent = refiner.GetLevel(level - 1), &next = refiner.GetLevel(level);
    const Sdc::Scheme<kScheme> scheme(refiner.GetSchemeOptions());

    // The points in the middle of faces first, as the others are made of them too. Triangles have none.
    if (Sdc::Scheme<kScheme>::GetTopologicalSplitType() == Sdc::SPLIT_TO_QUADS)
        forBlocks(size_t(parent.GetNumFaces()), kPointsPerBlock, [&](size_t, size_t begin, size_t end) {
            Mask mask;
            for (int face = int(begin); face < int(end); ++face)
            {
                const int child = parent.GetFaceChildVertex(face);
                if (!Far::IndexIsValid(child))
                    continue;
                const Far::ConstIndexArray corners = parent.GetFaceVertices(face);
                mask.reserve(corners.size(), 0, 0);
                scheme.ComputeFaceVertexMask(AroundFace{corners.size()}, mask);
                GfVec3d sum(0.0);
                for (int i = 0; i < corners.size(); ++i)
                    sum += from[corners[i]] * mask.VertexWeight(i);
                to[child] = sum;
            }
        });

    forBlocks(size_t(parent.GetNumEdges()), kPointsPerBlock, [&](size_t, size_t begin, size_t end) {
        Mask mask;
        for (int edge = int(begin); edge < int(end); ++edge)
        {
            const int child = parent.GetEdgeChildVertex(edge);
            if (!Far::IndexIsValid(child))
                continue;
            const Far::ConstIndexArray ends = parent.GetEdgeVertices(edge), faces = parent.GetEdgeFaces(edge);
            mask.reserve(2, 0, faces.size());
            scheme.ComputeEdgeVertexMask(AroundEdge{parent, edge}, mask,
                                         parent.GetEdgeSharpness(edge) > 0.0f ? Sdc::Crease::RULE_CREASE
                                                                              : Sdc::Crease::RULE_SMOOTH,
                                         next.GetVertexRule(child));
            GfVec3d sum(0.0);
            sum += from[ends[0]] * mask.VertexWeight(0);
            sum += from[ends[1]] * mask.VertexWeight(1);
            for (int i = 0; i < faces.size() && mask.GetNumFaceWeights() > 0; ++i)
            {
                if (mask.AreFaceWeightsForFaceCenters())
                {
                    sum += to[parent.GetFaceChildVertex(faces[i])] * mask.FaceWeight(i);
                    continue;
                }
                // The corner of the triangle that is not on the edge.
                const Far::ConstIndexArray edges = parent.GetFaceEdges(faces[i]);
                const Far::ConstIndexArray corners = parent.GetFaceVertices(faces[i]);
                sum += from[corners[(edges.FindIndex(edge) + 2) % corners.size()]] * mask.FaceWeight(i);
            }
            to[child] = sum;
        }
    });

    forBlocks(size_t(parent.GetNumVertices()), kPointsPerBlock, [&](size_t, size_t begin, size_t end) {
        Mask mask;
        for (int point = int(begin); point < int(end); ++point)
        {
            const int child = parent.GetVertexChildVertex(point);
            if (!Far::IndexIsValid(child))
                continue;
            const Far::ConstIndexArray edges = parent.GetVertexEdges(point), faces = parent.GetVertexFaces(point);
            mask.reserve(1, edges.size(), faces.size());
            scheme.ComputeVertexVertexMask(AroundPoint{parent, next, point, child}, mask, parent.GetVertexRule(point),
                                           next.GetVertexRule(child));
            GfVec3d sum(0.0);
            for (int i = 0; i < faces.size() && mask.GetNumFaceWeights() > 0; ++i)
                sum += to[parent.GetFaceChildVertex(faces[i])] * mask.FaceWeight(i);
            for (int i = 0; i < edges.size() && mask.GetNumEdgeWeights() > 0; ++i)
                sum += from[oppositeOn(parent, edges[i], point)] * mask.EdgeWeight(i);
            sum += from[point] * mask.VertexWeight(0);
            to[child] = sum;
        }
    });
}

template <Sdc::SchemeType kScheme, class Use>
void limits(const Far::TopologyRefiner& refiner, const GfVec3d* points, const int* wanted, size_t count, const Use& use)
{
    const Far::TopologyLevel& level = refiner.GetLevel(refiner.GetMaxLevel());
    const Sdc::Scheme<kScheme> scheme(refiner.GetSchemeOptions());
    forBlocks(count, kPointsPerBlock, [&](size_t, size_t begin, size_t end) {
        Mask place, alongU, alongV;
        std::vector<int> opposite;  // the corners of the faces around a point that are farthest from it
        for (size_t at = begin; at < end; ++at)
        {
            const int point = wanted[at];
            const Far::ConstIndexArray edges = level.GetVertexEdges(point), faces = level.GetVertexFaces(point);
            if (edges.size() == 0)
            {
                use(at, points[point], GfVec3d(0.0), GfVec3d(0.0));
                continue;
            }
            for (Mask* const mask : {&place, &alongU, &alongV})
                mask->reserve(1, edges.size(), std::max(edges.size(), faces.size()));
            scheme.ComputeVertexLimitMask(AroundPoint{level, level, point, point}, place, alongU, alongV,
                                          level.GetVertexRule(point));
            opposite.clear();
            const Far::ConstLocalIndexArray inFaces = level.GetVertexFaceLocalIndices(point);
            for (int i = 0; i < faces.size(); ++i)
            {
                const Far::ConstIndexArray corners = level.GetFaceVertices(faces[i]);
                opposite.push_back(corners[(inFaces[i] + 2) % corners.size()]);
            }
            const auto sumOf = [&](const Mask& mask) {
                GfVec3d sum(0.0);
                for (int i = 0; i < mask.GetNumFaceWeights(); ++i)
                    sum += points[opposite[size_t(i)]] * mask.FaceWeight(i);
                for (int i = 0; i < mask.GetNumEdgeWeights(); ++i)
                    sum += points[oppositeOn(level, edges[i], point)] * mask.EdgeWeight(i);
                sum += points[point] * mask.VertexWeight(0);
                return sum;
            };
            use(at, sumOf(place), sumOf(alongU), sumOf(alongV));
        }
    });
}

}  // namespace

void refinePoints(const Far::TopologyRefiner& refiner, int level, const GfVec3d* from, GfVec3d* to)
{
    switch (refiner.GetSchemeType())
    {
    case Sdc::SCHEME_BILINEAR: refine<Sdc::SCHEME_BILINEAR>(refiner, level, from, to); break;
    case Sdc::SCHEME_CATMARK: refine<Sdc::SCHEME_CATMARK>(refiner, level, from, to); break;
    case Sdc::SCHEME_LOOP: refine<Sdc::SCHEME_LOOP>(refiner, level, from, to); break;
    }
}

void findLimits(const Far::TopologyRefiner& refiner, const GfVec3d* points, const int* wanted, size_t count,
                const std::function<void(size_t, const GfVec3d&, const GfVec3d&, const GfVec3d&)>& use)
{
    switch (refiner.GetSchemeType())
    {
    case Sdc::SCHEME_BILINEAR: limits<Sdc::SCHEME_BILINEAR>(refiner, points, wanted, count, use); break;
    case Sdc::SCHEME_CATMARK: limits<Sdc::SCHEME_CATMARK>(refiner, points, wanted, count, use); break;
    case Sdc::SCHEME_LOOP: limits<Sdc::SCHEME_LOOP>(refiner, points, wanted, count, use); break;
    }
}

}  // namespace usdcc_npr
