// Turns cubes, spheres, cones, cylinders, capsules and planes into meshes for this renderer,
// so the delegate only has to handle meshes.
#pragma once

#include <pxr/pxr.h>
#include <pxr/imaging/hd/sceneIndexPlugin.h>

PXR_NAMESPACE_OPEN_SCOPE

class HdUlr_ImplicitSurfaceSceneIndexPlugin : public HdSceneIndexPlugin
{
public:
    HdUlr_ImplicitSurfaceSceneIndexPlugin();

protected:
    HdSceneIndexBaseRefPtr _AppendSceneIndex(const HdSceneIndexBaseRefPtr& inputScene,
                                             const HdContainerDataSourceHandle& inputArgs) override;
};

PXR_NAMESPACE_CLOSE_SCOPE
