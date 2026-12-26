// A Hydra mesh, turned into the line pipeline's.
#pragma once

#include "core/mesh.h"

#include <pxr/pxr.h>
#include <pxr/imaging/hd/mesh.h>

#include <memory>

PXR_NAMESPACE_OPEN_SCOPE

class HdUlrMesh final : public HdMesh
{
public:
    explicit HdUlrMesh(SdfPath const& id);

    HdDirtyBits GetInitialDirtyBitsMask() const override;
    void Sync(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam, HdDirtyBits* dirtyBits,
              TfToken const& reprToken) override;
    void UpdateRenderTag(HdSceneDelegate* sceneDelegate, HdRenderParam* renderParam) override;
    void Finalize(HdRenderParam* renderParam) override;

protected:
    void _InitRepr(TfToken const& reprToken, HdDirtyBits* dirtyBits) override;
    HdDirtyBits _PropagateDirtyBits(HdDirtyBits bits) const override;

private:
    void _SetTopology(HdSceneDelegate* sceneDelegate);

    std::shared_ptr<ulr::Mesh> _mesh = std::make_shared<ulr::Mesh>();
    // Kept, as Hydra only sends what changed.
    ulr::MeshInput _input;
};

PXR_NAMESPACE_CLOSE_SCOPE
