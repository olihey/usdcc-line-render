// The points of meshes and curves.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/vt/types.h>
#include <pxr/imaging/hd/sceneDelegate.h>

PXR_NAMESPACE_OPEN_SCOPE

// The points of a prim. A skeleton or blend shapes leave none on it, only the computation of them, which this runs.
VtVec3fArray HdUsdccNprReadPoints(HdSceneDelegate* sceneDelegate, SdfPath const& id);

PXR_NAMESPACE_CLOSE_SCOPE
