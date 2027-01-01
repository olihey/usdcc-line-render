// Hydra's curves, turned into the line pipeline's strands: wires, and hair and fur.
#pragma once

#include "hydra/lineStyle.h"
#include "hydra/renderParam.h"

#include "core/strands.h"

#include <pxr/pxr.h>
#include <pxr/imaging/hd/basisCurves.h>

#include <memory>
#include <optional>

PXR_NAMESPACE_OPEN_SCOPE

class HdUsdccNprCurves final : public HdBasisCurves
{
public:
    explicit HdUsdccNprCurves(SdfPath const& id) : HdBasisCurves(id) {}

    HdDirtyBits GetInitialDirtyBitsMask() const override;
    void Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits,
              TfToken const& reprToken) override;
    void UpdateRenderTag(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam) override;
    void Finalize(HdRenderParam* renderParam) override;

protected:
    void _InitRepr(TfToken const&, HdDirtyBits*) override {}
    HdDirtyBits _PropagateDirtyBits(HdDirtyBits bits) const override { return bits; }

private:
    // What the curves are made of, with their points at these places.
    usdcc_npr::StrandsInput _Input(HdSceneDelegate* sceneDelegate, VtVec3fArray const& points);
    // Reads the curves again. With the same topology each strand stands for as much of its surface as before.
    void _Read(HdSceneDelegate* sceneDelegate, bool sameTopology);
    // Finds the guides or the locks of long hair where it is at rest, unless it has them.
    void _FindLongHair(HdSceneDelegate* sceneDelegate);
    // Finds the color of each strand for lines in it, unless it has them.
    void _SyncColors(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits dirtyBits);
    // Hands the scene what it is and where, or takes it out if there is nothing.
    void _Place(HdRenderParam* renderParam);

    std::shared_ptr<const usdcc_npr::Strands> _strands;  // the scene's: only ever replaced
    usdcc_npr::StrandPlacement _placement;
    usdcc_npr::StyleBinding _styles;  // of this prim and those above it, not of its instances
    VtVec3fArray _points, _rest;      // as read, and where they were at rest when guides or locks were found
    float _lockSize = 0.0f;           // that they were found for
    std::optional<HdUsdccNprRenderParam::Coordinates> _askedColors;  // what their material said when colors were read
    bool _isSynced = false;
};

PXR_NAMESPACE_CLOSE_SCOPE
