// The points of meshes and curves.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/vt/types.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/sceneDelegate.h>

PXR_NAMESPACE_OPEN_SCOPE

// The points of a prim. A skeleton or blend shapes leave none on it, only the computation of them, which this runs.
VtVec3fArray HdUsdccNprReadPoints(HdSceneDelegate* sceneDelegate, SdfPath const& id);

// Where the points of a mesh or of curves are at rest: what a primvar says, what its skeleton or its blend shapes start
// from, or else where they are first. Empty if none of these has as many. `isMissed` then says that they do change.
VtVec3fArray HdUsdccNprReadRest(HdRenderIndex const& index, SdfPath const& id, VtVec3fArray const& points, bool* isMissed);

PXR_NAMESPACE_CLOSE_SCOPE
