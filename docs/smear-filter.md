# Smear frames for every renderer

The plan for smear frames: what moves fast is drawn long, as drawn films do it. All four [steps](#in-steps) of it are
built, in [src/smear](../src/smear). The plan rests on the spike in
[spikes/smear_filter](../spikes/smear_filter/README.md), which has the pictures and the numbers that this plan
quotes.

A smear changes the shape of a surface, so lines alone cannot have it: lines of a long hand over a picture of a
short one lie beside it. The smear therefore sits in front of all renderers, as a Hydra scene index filter that
hands every one of them the same long mesh. usdcc Render, Storm, Embree and usdcc Line then agree by themselves.

## What a user sees

`line:motion` gets a fourth value. On a prim it goes for that prim and all below it, and it may change with the
frame, as now:

```usda
def Xform "Dancer"
{
    token line:motion.timeSamples = { 4720: "smear", 4765: "none" }
    token[] line:motion:joints = ["LeftHand", "RightHand"]
    float line:motion:length = 2
}
```

- `smear`: the rear of what moves lags behind, and its front runs a little ahead, along the way it came. Every
  renderer that is asked for the stage draws it so, the surface and the lines.
- With `line:motion:joints`, what follows one of the named joints goes as one piece, whichever meshes it is in. A hand
  is long and stays a hand, with its glove on. Nothing else of the figure changes.
- Without joints, each mesh is smeared by where its faces look: those that look back lag, those that look ahead
  lead. That suits a ball or a crate, and tears a body that bends.

### Settings

| Attribute of a prim | Default | |
|---|---|---|
| `line:motion` | | `smear` beside `none`, `lines` and `multiples` |
| `line:motion:joints` | | As for `multiples`: names of joints, each one part of a joint's path |
| `line:motion:length` | 3 | Frames that the rear lags behind. For a smear it is read from the prim that says `smear`. Lines and multiples go on taking it from the settings of the picture |
| `line:motion:lead` | 0.5 | Frames that the front runs ahead |
| `line:motion:smearThreshold` | 0 | Units of the scene a frame. What is slower is not smeared, and the smear grows from there |

A smear is asked for on prims only. As a setting of the picture, on a `RenderSettings` prim or from a host,
`smear` counts as `none`: the filter sees the stage and not what a host tells one renderer.

### One effect for a prim

A prim has one `line:motion`, so it has lines, multiples or a smear, and never two of them. That is the whole
rule, and it needs no check. The spike showed why: usdcc Line reads the points of earlier frames through the
filter, and gets the smeared points of those frames. On a hand that turns and changes its speed the motion lines
came out as short hooks, and the multiples as long hands inside the long hand.

- usdcc Line draws no motion lines and no multiples for a prim that says `smear`. It does not ask for its
  earlier frames either, so the filter costs it no more than it costs any renderer.
- A part can differ from its figure: `lines` on the dancer and `smear` on a hand below it give lines behind the
  body and a long hand without lines.
- Without the filter, `smear` is `none` everywhere: usdcc Line draws the mesh as it is, and so do the others.

## Where it lives

In this repository, as a library of its own beside `hdUlr`, with its own plugin folder. It registers for every
renderer, which Hydra spells as an empty renderer name.

- It has to be loaded wherever a picture of the stage is made. A node that renders surfaces without it and
  another that renders lines with it give pictures that do not fit. With the line renderer it comes in one pack,
  and its own folder lets a machine that only renders surfaces have it alone.
- The tests that matter need both: lines that lie on the smeared surface, and no motion lines where a smear is.
- It reads `line:motion` from the stage itself, with a small adapter of its own, and does not link `hdUlr`. The
  two share the names of the attributes and nothing else. The adapter of `hdUlr` brings `line:motion` to Hydra too,
  but it is in the library that a machine may not have, it leaves out the numbers of a smear, and what it brings is
  handed down the hierarchy by a filter for usdcc Line alone, in phase 0. So the filter has a container of its own,
  `lineSmear`, and looks for the nearest prim above by itself.
- The schema `LineMotionAPI` in the plugin `usdccLine` declares the attributes. The filter does not need it.
- usdcc needs no change. Version 26.12.11 has it from the pack of the line renderer or from the plugin folders of its
  settings, see [step 4](#in-steps).

The other homes, and why not: inside `hdUlr` it could not be installed without the line renderer. In a repository
of its own it would be free of the name `line:`, at the price of a second release and of tests that cannot see
the lines. In usdcc itself, `usdrecord` and other hosts would not have it.

## How it works

### In the chain

Hydra builds the filters of a renderer after the stage has been turned into prims: transforms are whole by then,
and meshes that a skeleton moves know their computation. Filters are added for a renderer in phases, and those of
usdcc Line are in phase 0. The filter is in phase -1, so each renderer's own filters see the long mesh. The
spike is in phase 0 too, where the order is not said.

1. For each mesh it finds its `line:motion`, from the prim itself or the nearest one above that has it, and the
   prim that said so: its figure.
2. A mesh that says `smear` gets other points. All other prims pass through as they are.
3. Points that a skeleton or blend shapes compute are computed in the filter, for smeared meshes only, so that it
   can ask for them at other frames. The spike uses Hydra's own filter for that.

### The points

For a frame, the filter asks where each point is from `length` frames before to `lead` frames after: the points
of the mesh at that time, by its transform at that time. A curve through those places is the way of the point.

- With joints, a piece is all points of the figure that follow one joint by half or more. Which way it goes and
  how fast is the mean over those points. Where a point lies along that way, between the rear and the front of
  the piece, says how far it goes back on its own way: `length` at the rear, `lead` ahead at the front, less
  where the joint holds it less. The spike took a piece from all meshes of one skeleton. The figure is the better
  border: it is what the user named.
- What follows a joint by less than half is not asked for the way of the piece, and goes along by how much it follows.
  The spike left out a mesh that has no point with half or more. Then a sleeve that only ends at the hand parted from it.
- A point that follows several of the named joints goes by all of them, and never more than one whole way. So a finger
  that is named beside its hand does not go twice as far.
- Without joints, a point goes back by how much its normal looks against the way of its mesh.
- Slower than the threshold there is no smear, and it grows from there, so it does not snap on.

### What it hands on

- `points`, for the frame and for every time in the shutter that a renderer asks for. A renderer's own motion
  blur then blurs the smear. The times it names are those of the points and those of the transform, as a mesh
  that only its transform moves bends in the shutter now.
- `extent`, grown to the smeared points, where the file has one. The room that the file leaves stays.
- No `normals` on a smeared mesh: every renderer works them out from the faces. Those of the file belong to the
  short shape. A mesh without subdivision that has smooth ones shows its faces while it is long.
- No `velocities` and `accelerations`: they say where the short shape goes.
- All of them as in the file at a frame where nothing moves.
- Each name once. Hydra's filter that computes the points names those of a posed mesh twice, and Storm then writes a
  shader that does not compile and leaves the mesh out.
- Faces, creases and all other primvars as they are. A subdivision surface is smeared as its cage.

### What the points depend on

This is where the spike cut the corner: on any change it called the points of all smeared meshes new. The real
filter says exactly when they are.

The points of a mesh at a frame depend on:

| | On which prim |
|---|---|
| Its points, also those a skeleton or blend shapes compute | The mesh |
| Its transform, with all above it | The mesh |
| Its `line:motion` and what belongs to it | The mesh, and its figure |
| Its faces, without joints: they and the points say where the surface looks | The mesh |
| Its joints and how much each point follows them | The mesh |
| The points and transforms of every mesh that shares a piece with it | Those meshes |
| All of that at the frames before and after | The same prims |

- The filter does not read the normals of a file. Step 1 calls the points new with them all the same.
- A change on the mesh itself is passed on by the filter: when one of those arrives, it says that `points` and
  `extent` are new too.
- For pieces the filter keeps, for each figure and joint, the meshes that are in the piece. A change of points or
  transform on one of them makes the points of all of them new, and throws away what was worked out for the
  piece. Hydra has a way to state such dependencies, and Storm passes them on. Embree, usdcc Render and usdcc Line
  do not, so the filter does it by itself.
- Other frames need nothing more with a stage from USD. What gives a mesh different points at another frame is
  an attribute with time samples, and all of those are called new whenever the frame changes, and when one of
  their keys is edited. Going to a frame where the smear is off and back gave the same files in usdcc's viewport,
  for Storm and for usdcc Line.
- A skeleton tells its meshes when it moves, on the mesh. The filter shows that as a change of `points`.
- A host that feeds Hydra without USD, and calls a value new only when it differs at this frame, is not covered.

### Cost

In the spike the filter took about 0.02 s a frame for the 26 meshes of a character, of 0.6 s for the lines.

- What is worked out for a mesh and a time is kept until something it depends on is new. Renderers ask from many
  threads.
- A piece is worked out once for a time, by whoever asks first. The spike holds one lock for all pieces. Each
  piece gets its own, so a crowd does not wait in one line.

## Limits

- Meshes only. A sphere or a cube prim is not smeared: each renderer turns those into meshes in its own way.
- Native instances and point instancers are not smeared: their meshes are shared, and a smear belongs to one of
  them at one place.
- The camera is not looked at. The threshold is in units of the scene, and something far away is smeared as much
  as something near.
- The smear is as long as the way was, so it is longer at 12 frames a second than at 24.
- Between two keys of a skeleton, points go straight.
- Things that move together without a figure or a joint in common are smeared each by itself.

## Tests

- The points: a box that moves evenly has its rear `length` frames back and its front `lead` frames ahead. A
  frame where it stands still, or where `line:motion` is `none`, has the points of the file.
- A piece: two meshes that follow one joint have points at the same place after the smear where they had them
  before. That is the glove.
- Changes: after going to another frame and back, and after a key is edited, the points are those of a new
  start.
- usdcc Line: the picture of a smeared scene differs from the plain one, a frame without a smear is the same
  file as without the filter, and a prim that says `smear` has no motion lines and no multiples in the stats.
- Not a test yet, and looked at by hand in step 4: with Embree, where a build has it, the outline of its picture and the
  lines of usdcc Line cover each other. Storm needs a graphics card, which the build machines do not have.

## In steps

1. **Built.** The library with its adapter, `line:motion = "smear"` without joints, and changes passed on exactly.
   The line renderer treats `smear` as `none` for its own lines.
2. **Built.** Pieces by joint and figure, kept per time.
3. **Built.** `extent`, normals and velocities.
4. **Tried**, on macOS on 28 December 2026 with usdcc 26.12.11 and a pack built by hand with the flags of its pin.
   Nothing in usdcc was changed.

   | Where | With the test stage |
   |---|---|
   | The pack, in `usdcc_node render` | Long in Storm, Embree and usdcc Line, lines on the surfaces. The frame that stands still is the same file as without the filter in Storm and usdcc Line, and differs by Embree's own noise in Embree |
   | The filter alone, from the plugin folders of the settings | The same file as from the pack |
   | The viewport, Storm with usdcc Line as a layer | Long. Another frame and back, playing and back, and `line:motion` or its length edited and back all end in the same picture |
   | A peer that renders for the app | Long with the filter, and short without it. Nothing says so |

   The release of this repository checks that the library is in the pack and loads. The pull request that moves the pin
   in usdcc adds it to what usdcc checks. The released pack does not have it before that.

## Decided

By the owner, on 27 December 2026:

- **The name** is `line:motion = "smear"`. It gives one switch that cannot hold two effects. The price is a
  setting under `line:` that changes surfaces. A name of its own, such as `motion:effect`, would have needed a rule
  for a prim that asks for both.
- **It lives here**, as a library of its own. This project draws lines and leaves surfaces to usdcc, and that
  stays so: the filter draws nothing. It changes what every renderer draws, so that the lines fit.

## Open questions

- **The threshold.** Units of the scene are not what a user thinks in. The speed in lengths of the piece a frame
  has no unit and would suit a hand and a train alike. Not tried.
- **A whole figure as one piece** when it has no joints, such as a car of many meshes. The spike smears each mesh.
- **A missing filter** on one of several machines cannot be seen in the pictures until they are laid over each
  other. usdcc could say which packs a stage needs.
