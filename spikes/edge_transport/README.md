# Spike: does line data reach Hydra?

Run on OpenUSD 26.11.1, macOS arm64, 26 December 2026.

The names here are those of the time: the renderer is usdcc NPR now and attributes start with `npr:`, not `line:`.

The question was how forced edges, line sets and line styles authored in a USD stage get to
a render delegate. It was answered in two parts.

- **Transport.** `dump` pushes `test_stage.usda` through the scene index chain that
  `UsdImagingGLEngine` builds (`UsdImagingCreateSceneIndices`) and prints every prim of the
  final scene index. It was run twice: stock usdImaging, then with the adapter plugin in
  `lineAttributesAdapter.cpp` loaded.
- **Hand-off.** `handoff` drives a render delegate that draws nothing
  (`lineSpikeDelegate.cpp`) from the same stage, then makes nine edits to the stage and
  syncs after each. The delegate prints what its prims receive.

## Build and run

```bash
cmake -S spikes/edge_transport -B <build> -G Ninja -DCMAKE_PREFIX_PATH=<usd-26.11-install>
```

```bash
cmake --build <build>
```

```bash
<build>/dump spikes/edge_transport/test_stage.usda
```

```bash
<build>/dump spikes/edge_transport/test_stage.usda <build>/plugin
```

```bash
<build>/handoff spikes/edge_transport/test_stage.usda <build>/plugin
```

Set `LINE_SPIKE_NO_DIRTY_MAP=1` to run `handoff` without the dirty mapping described below.

## Transport results

| Case | Stock usdImaging | With the adapter plugin |
|---|---|---|
| Edge `GeomSubset` (`elementType = "edge"`) | Arrives as a `geomSubset` prim with `indices` intact, but `type` is empty and usdImaging prints `Unsupported GeomSubset type: edge` whenever `type` is read | Same prim, plus `line.subset.elementType = edge` |
| Subset `familyName` | Dropped for every subset, face subsets included | `line.subset.familyName` |
| Primvar authored on a subset | Arrives, on edge and face subsets alike | Unchanged |
| Constant primvar on the mesh | Arrives, and is inherited by the child subsets | Unchanged |
| `primvars:line:forcedEdges` with `elementSize = 2` | Arrives with `elementSize` | Unchanged |
| Vertex primvar `primvars:line:width` | Arrives | Unchanged |
| Plain `line:*` attribute on a mesh, subset or material | Dropped | `line.<name>` with its value type |
| Prim of an unregistered type (`LineSet`, `LineStyle`) | Arrives with an empty Hydra type; the USD type name is in `__usdPrimInfo.typeName`; its attributes and relationships are dropped | `line.<name>` for each attribute; relationships as path arrays |
| `CollectionAPI` on such a prim, or on a `Scope` | Arrives as `collections.<name>.membershipExpression` | Unchanged |
| `line:*` attribute on `RenderSettings` or `RenderProduct` | Arrives in `namespacedSettings` | Also in `line.<name>` |
| `line:*` relationship on `RenderSettings` | Dropped | `line.lineSets` as a path array |

## What this settles

- **No registered USD schema is needed for transport.** usdImaging gives a prim of an unknown
  type its base data sources, and a keyless API schema adapter (`"apiSchemaName": ""` in
  `plugInfo.json`) runs for every prim. One adapter of about 100 lines carries the whole
  `line:` namespace, relationships included.
- **Edge subsets are usable once the adapter supplies the element type and family name.**
  The indices already come through; only the classification is missing. The first caveat
  below is the reason not to make them the primary encoding yet.
- **Primvars on a subset work today**, so a subset could carry its own width or color without
  any plugin.
- **Without the plugin, three things still work:** the primvar fallback for forced edges,
  painted vertex primvars, and `line:*` attributes (not relationships) on render settings.
  That is the zero-plugin floor for hosts where the adapter is not installed.

## Hand-off results

The plugin holds three things: the usdImaging adapter, a classic `HdRenderDelegate`, and a
scene index plugin loaded only with that renderer (`"loadWithRenderer"` in `plugInfo.json`).

| What the delegate needs | How it arrives | Result |
|---|---|---|
| Line sets and line styles | The adapter gives `LineSet` and `LineStyle` prims the Hydra types `lineSet` and `lineStyle`; the delegate lists both as sprim types | Hydra creates, syncs and destroys them as sprims |
| A line set's attributes, style relationship and collection | The sprim reads the `line` and `collections` containers from the terminal scene index in `Sync` | All values arrive, the collection as a membership expression |
| Render settings | `HdRenderSettings` bprim; `GetNamespacedSettings()` for attributes, the `line` container for the line set order | Arrive |
| Per-material line data | Material sprim reads its `line` container | Arrives |
| Forced edges as a primvar | Classic `GetPrimvarDescriptors` and `Get`, with `elementSize` 2 | Arrives |
| Forced edges as edge subsets | The mesh reads its child `geomSubset` prims from the terminal scene index | Indices, element type and family name arrive |
| Plain `line:*` attributes on a mesh | The mesh reads its `line` container from the terminal scene index | Arrive |

Which edits reach the delegate:

| Edit to the stage | Without dirty mapping | With dirty mapping |
|---|---|---|
| Line set attribute | Sprim synced | Sprim synced |
| Line style attribute | Sprim synced | Sprim synced |
| Plain `line:*` attribute on a mesh | **Not synced** | Mesh synced |
| Edge subset indices | Mesh synced, topology dirty | Same |
| `primvars:line:forcedEdges` | Mesh synced, primvar dirty | Same |
| Plain `line:*` attribute on a material | **Not synced** | Material synced |
| Render settings attribute and line set order | Synced, once dependency forwarding is added | Same |
| New `LineSet` prim defined | Sprim created and synced | Same |
| `LineSet` prim removed | Sprim destroyed | Same |

## What the hand-off settles

- **A classic render delegate can consume all of it.** Line sets and styles are ordinary
  sprims; nothing needs a Hydra 2.0 renderer.
- **Custom sprim types sync on any change.** Hydra has no translation for a type it doesn't
  know and marks the whole prim dirty.
- **Known prim types need a dirty mapping.** For a mesh or a material, Hydra translates only
  the locators it knows, so a change under `line` is dropped. The scene index plugin adds a
  known locator (`primvars`, `material`) to such a change, and the prim syncs.
- **Render settings need dependency forwarding.** Their Hydra form is derived through
  declared dependencies, and neither `UsdImagingCreateSceneIndices` nor the render index
  forwards them. The scene index plugin has to append `HdDependencyForwardingSceneIndex`.
- **Adapter data sources must be lazy.** The first version of the adapter copied relationship
  targets when the container was built; after an edit the delegate still read the old line
  set order, because a scene index downstream keeps the prim's container. Reading the stage
  on each call fixed it.

## Caveats

- **Edge subsets look like face subsets to every classic delegate.** The emulation builds
  `HdMeshTopology::GetGeomSubsets()` from each child subset that resolves to a material,
  whatever its type, and hard-codes the type to face. A subset inherits its mesh's material
  binding, so an edge subset on any mesh with a material shows up as a face subset whose
  "face indices" are really point indices. This affects other renderers on the same stage;
  what Storm draws from it was not tested.
- The `Unsupported GeomSubset type: edge` warning comes from stock usdImaging and fires for
  any renderer, each time something reads a subset's `type`. A stage with many edge subsets
  will fill the console. Only a change in OpenUSD removes it.
- A constant primvar on the mesh is inherited by its subsets, so a subset can't tell an
  inherited `line:*` primvar from its own without comparing.
- The adapter is not scoped to a renderer: once it is on the plugin path it runs for every
  prim under every render delegate in that host.

## Not tested

- Any host: all of this ran in two standalone tools, not in usdview, Houdini, Maya or usdcc.
- What the edge subset hazard does to Storm's picture.
- Evaluating a line set's membership expression against the scene.
- Instancing, time-sampled values, and stages with more than one mesh.
- The cost of the adapter on a large stage.
