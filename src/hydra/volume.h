// Smoke in Hydra: a volume, and the fields that say which grid of which file it is made of.
#pragma once

#include "hydra/lineStyle.h"
#include "hydra/vdb.h"
#include "core/volume.h"

#include <pxr/pxr.h>
#include <pxr/imaging/hd/field.h>
#include <pxr/imaging/hd/volume.h>

#include <memory>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

// The Hydra type of an OpenVDBAsset prim.
TfToken const& HdUlrFieldType();

class HdUlrField final : public HdField
{
public:
    explicit HdUlrField(SdfPath const& id) : HdField(id) {}

    HdDirtyBits GetInitialDirtyBitsMask() const override { return AllDirty; }
    void Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits) override;

    HdUlrVdbGrid const& GetGrid() const { return _grid; }

private:
    HdUlrVdbGrid _grid;
};

class HdUlrVolume final : public HdVolume
{
public:
    explicit HdUlrVolume(SdfPath const& id) : HdVolume(id) {}

    HdDirtyBits GetInitialDirtyBitsMask() const override;
    void Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits,
              TfToken const& reprToken) override;
    void UpdateRenderTag(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam) override;
    void Finalize(HdRenderParam* renderParam) override;

protected:
    void _InitRepr(TfToken const&, HdDirtyBits*) override {}
    HdDirtyBits _PropagateDirtyBits(HdDirtyBits bits) const override { return bits; }

private:
    // Reads the files that its fields name now, and in the frames beside this one if it is asked to, but for those
    // that it has.
    void _ReadSmoke(HdSceneDelegate* sceneDelegate);
    // Hands the scene what it is and where, or takes it out if there is no smoke.
    void _Place(HdRenderParam* renderParam);

    // What has been read, that of the frame itself first. In the next frame most of it is asked for again.
    struct Read
    {
        HdUlrVdbSmoke smoke;
        std::shared_ptr<const ulr::Volume> volume;  // null if there is none
    };
    std::vector<Read> _read;
    ulr::VolumePlacement _placement;
    ulr::StyleBinding _styles;  // of this prim and those above it, not of its instances
    HdUlrVolumeReading _reading;
    bool _isSynced = false;
    bool _isCarried = false;  // whether it is counted as one with strokes that go with the smoke
};

PXR_NAMESPACE_CLOSE_SCOPE
