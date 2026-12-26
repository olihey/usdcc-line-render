# usdcc Line

A Hydra render delegate for OpenUSD that draws the lines of a stage and nothing else: technical
drawings, building instructions, comics. Surfaces hide lines but are never drawn. The image is
transparent everywhere else, so it can lie over the picture of another renderer.

This is the skeleton: every stage of the pipeline is there in its simplest form. The design and the
roadmap are in [the research report](reports/USD%20Hydra%20line%20render%20delegate.md).

## What works

- Lines from meshes, and from cubes, spheres, cones, cylinders, capsules and planes: borders,
  creases, subdivision creases, contours, and the edges between face subsets.
- Authored edges on a mesh, each a constant `int[]` of point pairs with `elementSize = 2`:
  - `primvars:line:forcedEdges`: always drawn, also between points that no face joins.
  - `primvars:line:conditionalEdges`: drawn only as a contour.
  - `primvars:line:suppressedEdges`: never drawn, whatever else applies.
- Hidden line removal with Embree, and anti-aliased lines from a deterministic CPU rasterizer.
- Point instancers, nested ones included.
- The AOVs `color` (premultiplied), `depth`, `primId`, `instanceId` and `elementId`. Picking in a
  viewport works on the lines, not on the empty faces between them.
- Renders on a thread of its own, and starts again after an edit.

## Settings

| Setting | Default | |
|---|---|---|
| `line:width` | 1.5 | Pixels |
| `line:color` | (0, 0, 0) | Linear |
| `line:creaseAngle` | 30 | Degrees between two faces' normals |
| `line:hideOccluded` | true | Hidden line removal |
| `line:visibility` | `rounding` | `rounding`, or `clip`: slower, and the same at any resolution |

## What is missing

- One look for every line: no `LineSet` or `LineStyle`, patterns, gradients, priorities or styles for
  hidden lines yet. How they travel through Hydra is proven in
  [spikes/edge_transport](spikes/edge_transport/README.md).
- Subdivision surfaces are drawn as their control cage, and round shapes with few sides.
- No curves, points, clipping planes, motion blur or displacement.
- No lines where two objects run through each other.
- `rounding` looks at a line every 3 pixels, and can miss what is shorter. `clip` does not. The
  [corpus of difficult scenes](tests/corpus/README.md) compares the two.
- Transparency and reflections.

## Build

Needs CMake 3.24, OpenUSD 26.11 or later with imaging, and Embree 4. `ULR_PXR_ROOT` is the folder
that holds `pxrConfig.cmake`.

```bash
cmake -S . -B build -G Ninja -DULR_PXR_ROOT=$HOME/deps/usd-26.11
```

```bash
cmake --build build
```

```bash
ctest --test-dir build -j 4 --output-on-failure
```

[CI](.github/workflows/release.yml) builds and tests every pull request on macOS arm64, and on Windows
and Linux on x64 and arm64, against the OpenUSD that [usdcc](https://github.com/olihey/usdcc) pins. Off
macOS the tests run without a graphics device, and picking is not tested.

## Release

usdcc offers the delegate as an optional pack, pinned to a commit in its
`deps/usd-plugins/usdcc-line-render.json`. Publishing a GitHub release here, such as `26.12.1`, builds
and tests it on all platforms, and then opens a pull request in usdcc that moves the pin. That needs
the secret `USDCC_BUMP_TOKEN` in this repository: a fine-grained token with read and write access to
contents and pull requests of `olihey/usdcc`.

## Run

The build tree is a plugin folder already. Put it on `PXR_PLUGINPATH_NAME` and choose the renderer
"usdcc Line" in the host. Without a window, from the repository's root:

```bash
PXR_PLUGINPATH_NAME=$PWD/build/plugin/usd PYTHONPATH=$HOME/deps/usd-26.11/lib/python3.13/site-packages $HOME/deps/usd-26.11/bin/usdrecord -r "usdcc Line" --camera /World/Camera --imageWidth 900 tests/scenes/bricks.usda bricks.png
```

## Layout

- `src/core`: the line pipeline, without Hydra. `mesh` finds the edges, `scene` holds the ray tracing
  structure, `visibility` turns edges into visible segments, `shadows` is its variant without rays, `rasterizer` draws them.
- `src/hydra`: the render delegate around it.
- `tests`: renders small scenes through `UsdImagingGLEngine`, as a host does.
- `tools/ci`: what the release workflow runs.
- `tests/corpus`: CAD and LEGO scenes that are hard to hide lines in, checked against an exact answer.

## License

BSD 3-Clause, see [LICENSE](LICENSE).
