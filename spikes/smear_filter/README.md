# Spike: a smear frame for every renderer

Run on OpenUSD 26.11, macOS arm64, 27 December 2026. The filter itself is in [src/smear](../../src/smear) since then, and
the test stage here asks that one, with `line:motion`. The spike reads primvars and leaves the stage as it is now.

A smear frame changes the shape of what moves: its rear lags behind and its front runs ahead. If only the line
renderer does that, its lines are around a shape that no other renderer has drawn. Can the shape be changed
before any renderer sees it, so that one that shades surfaces and one that draws lines get the same? Yes: a
Hydra scene index filter does it, for Storm, Embree, usdcc Render and usdcc Line alike, and for meshes that a
skeleton poses.

## How it works

`smearSceneIndexPlugin.cpp` is a plugin with one scene index filter, registered for every renderer. OpenUSD puts
it between the stage and the render delegate, whichever that is.

1. **Who is smeared.** A mesh that has the constant primvar `smear:length`. Constant primvars go down the
   hierarchy, so one on a figure's root asks for all its meshes. Every other prim passes through untouched.
2. **Where a point was.** The filter asks the scene before it for the mesh's points and its place in the world at
   the frames around the one a renderer wants. A scene index answers that for any time, not only for the frame.
3. **Skeletons.** The points of a skinned mesh are not in the scene: a computation makes them, which a render
   delegate runs. OpenUSD's `HdSiExtComputationPrimvarPruningSceneIndex` runs it before, at any time asked for,
   and the mesh then has points like any other. The filter uses it for the meshes it smears and for no others.
4. **The smear** is the one of the [speed lines spike](../speed_lines/README.md). Without joints, a point that
   faces back along its way lags behind on that way, and one that faces forward runs ahead. With
   `smear:joints`, what follows a named joint goes as one piece: its rear lags and its front leads, so a hand is
   long and stays a hand. Which way the piece goes, how fast, and where its rear and its front are is taken from
   all the meshes of the skeleton that smear that joint. A glove and the fingers in it are two meshes, and so
   they lag by the same.
5. **What the renderer gets** is the same mesh with other points. Faces, subdivision, materials and textures stay,
   so a subdivision surface is smeared as a cage and each renderer makes it smooth itself.

| Primvar, constant | | |
|---|---|---|
| `smear:length` | float | Frames that the rear lags behind. 0 is no smear. May change with the frame |
| `smear:lead` | float | Frames that the front runs ahead |
| `smear:threshold` | float | Units of the scene a frame. What is slower stays as it is |
| `smear:joints` | string[] | Joints of the skeleton. What follows them is smeared, and nothing else |

## What it showed

**The test stage**, frame 12: a ball and a crate that ask for a smear, and a box that does not.

| Renderer | Without the filter | With it |
|---|---|---|
| Storm | as authored | ball and crate long |
| Embree | | the same shape |
| usdcc Render | | the same shape |
| usdcc Line | | the same shape: its lines lie on the surfaces of the other three |

At frame 19, where the length is 0, the pictures of Storm and usdcc Line are the same files as without the
filter.

**The concert**, frame 4756 of the Candy Rock Star stage, which is not in this repository. A layer over it asks
for a smear of two frames on the character, of what follows the two hand joints. usdcc Render shows both hands
long, with gloves and fingers, and the lines of usdcc Line lie on them. Lines of the smear over a picture
without it are clearly beside the hands, which is what a smear in the line renderer alone would give. Its pictures show "© Unity Technologies Japan/UCL".

The filter itself is cheap there: 46 frames of lines took 29 s with it and 28 s without, at 1280 by 720, so
about 0.02 s a frame for the 26 meshes of the character.

**usdcc** 26.12.10, with the folders of usdcc Line and of the filter on `PXR_PLUGINPATH_NAME` next to its own
usdcc Render. Nothing in usdcc was changed.

| Where | Storm | usdcc Render | usdcc Line |
|---|---|---|---|
| `usdcc_node render`, test stage, frame 12 | long | long | long, on the surfaces |
| The viewport of the app, frame 12 | long | long | long |
| The viewport, to frame 19 and back to 12 | off, then long again | off, then long again | off, then long again |
| `usdcc_node render`, concert, frame 4756 | | hands long | the same file as from `usdrecord` |

So usdcc builds its renderers through Hydra's list of filters, as `usdrecord` does, and a filter that is
registered for every renderer needs nothing from usdcc but its folder.

## What it does not do, and what it found

- **A piece is of one skeleton.** The first version smeared each mesh by itself, and at some frames the glove
  slid off the fingers by half a hand: how far a point lags depends on where it lies between the rear and the
  front, and each mesh had its own. Things that move together and have no skeleton in common still part.
- **The pieces are worked out one at a time**, behind a lock, whichever thread asks first. That is fine for one
  character and would have to be looked at for a crowd.
- **Nothing says when the points change.** They depend on what moves the mesh at other frames too. The spike
  says they have changed whenever anything in the scene has. A real filter has to name what they depend on.
- **Speed is in units of the scene**, not in pixels as for motion lines: the filter is the same for every
  renderer and knows no camera.
- **A number goes smoothly from key to key.** `smear:length` keyed 2, 0, 2 is half on between the keys. Off for
  some frames takes a key at each end, or a setting that is a word, as `line:motion` is.
- **Meshes only.** A sphere or a cube prim passes through. usdcc Line turns them into meshes in a filter of its
  own, and this one would have to come after such a filter.
- **Normals that a file has stay as they are.** The concert has none, so every renderer worked them out from
  the smeared points.
- **Instances** and point instancers are not looked at.
- **Motion blur** of a renderer sees the smeared points at the times it asks for, each smeared for that time.
  That was not tried.
- **Motion lines and multiples on a smeared mesh do not go together.** usdcc Line reads the points of earlier
  frames through the filter too, so it gets the smeared points of those frames. On the test stage, where
  things go straight and evenly, that looks right: lines leave the long rear end, and each multiple is a long
  copy. On the concert's hand the lines come out as short hooks that do not follow the hand: how far a point
  lags changes from frame to frame with the way and the speed of its piece, so its track is no longer the path
  of the hand. The multiples are long hands inside the long hand and say nothing more. Where the smear is off,
  both are the same files as without the filter. Reading the earlier frames costs the filter more: 21 frames
  took 17.8 s instead of 16.3 s with lines, and 25.5 s instead of 21.4 s with three multiples. A real filter
  either leaves one of the two off for a prim, or gives the line renderer the points as they were.
- **In usdcc** only the plugin path of the environment was tried, not the plugin folders of its settings, and
  not playing, peers or a render queue. usdcc Line is not part of usdcc yet, so it was on that path too.
- An old build of usdcc Render, of 20 December, drew no skinned meshes at all through `usdrecord`, and drew them
  with the filter, which hands it finished points. The build of 27 December draws them either way.

## Where the setting lives

Primvars made the spike short, as Hydra hands them down by itself. For the renderer they are a poor fit: every
renderer gets them as data of the mesh. The real filter is asked with `line:motion = "smear"` on a prim, and reads
it with an adapter of its own. [The plan](../../docs/smear-filter.md) has the rest: where the filter lives, what
its points depend on, and the steps to build it.

## Build and run

```bash
cmake -S spikes/smear_filter -B build-smear -G Ninja -DCMAKE_PREFIX_PATH=$HOME/deps/usd-26.11
```

```bash
cmake --build build-smear
```

The plugin is in `build-smear/plugin/usd`. The test stage needs the filter of the repository's own build instead:

```bash
PXR_PLUGINPATH_NAME=$PWD/build/plugin/usd PYTHONPATH=$HOME/deps/usd-26.11/lib/python3.13/site-packages $HOME/deps/usd-26.11/bin/usdrecord -r Storm --frames 12:12 --camera /World/Camera spikes/smear_filter/test_stage.usda storm.png
```

With `-r "usdcc Line"` the same command draws the lines of the same shapes.
