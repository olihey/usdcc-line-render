// Materials. All that counts here is whether something is a mirror where it is flat, how much of what is behind it shows
// through, and how bright it is. Only lines in mirrors, lines behind clear surfaces and marks on surfaces need that:
// while no frame draws any of these, a material is not read at all.
#pragma once

#include "hydra/strandColor.h"

#include "core/clearMap.h"
#include "core/scene.h"

#include <pxr/pxr.h>
#include <pxr/imaging/hd/material.h>

#include <memory>
#include <optional>

PXR_NAMESPACE_OPEN_SCOPE

class HdRenderIndex;

class HdUsdccNprMaterial final : public HdMaterial
{
public:
    explicit HdUsdccNprMaterial(SdfPath const& id) : HdMaterial(id) {}

    HdDirtyBits GetInitialDirtyBitsMask() const override { return AllDirty; }
    void Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits) override;
    void Finalize(HdRenderParam* renderParam) override;

    // What the scene is told of a material.
    struct Told
    {
        bool isMirror = false;
        usdcc_npr::ClearMaterial clear;
        usdcc_npr::ColorMaterial color;
        // The color of each strand of hair, if they differ and it can be told.
        std::shared_ptr<const HdUsdccNprStrandColor> strands;
    };

private:
    friend void HdUsdccNprDirtyUnreadMaterials(HdRenderIndex& index);

    // Reads this one and all others that are to be read in this round, on all threads: Hydra asks one after the other.
    void _ReadAhead(HdRenderIndex& index);
    void _SetUnread(HdRenderParam* renderParam, bool isUnread);

    std::optional<Told> _ahead;  // read, and not yet told
    bool _isUnread = false;      // left out by the last Sync(), as nothing asked
};

// Has those materials read in the next round that have not been, now that a frame asks for them.
void HdUsdccNprDirtyUnreadMaterials(HdRenderIndex& index);

PXR_NAMESPACE_CLOSE_SCOPE
