# Lines behind clear surfaces

The design of [lines behind clear surfaces](../README.md#lines-behind-clear-surfaces). Steps 1 and 2
are built, [steps 3 and 4](#in-steps) are not. It is phase 4 of
[the research report](../reports/USD%20Hydra%20line%20render%20delegate.md#transparency-is-tractable-refraction-through-curved-glass-is-research),
its mode (b): what is behind a pane of glass, in a case or under a sheet of tracing paper has its lines, and they are
paler the less the surfaces before them let through. Nothing is bent, so this is exact for a thin sheet and a way of
drawing for a solid of glass.

## What a user sees

With `npr:through:show`, a surface that lets light through no longer hides the lines behind it. They are drawn as
the visible ones, with an opacity that is multiplied by what all clear surfaces on the way let through: behind a pane
that holds back half, a line is half as strong, and behind two such panes a quarter.

Without the setting, and without a [style that asks for it](#settings), every surface hides as before and the picture
is the same to the byte.

### Settings

They work as those for hidden lines do: on a `RenderSettings` prim, or set by a host.

| Setting | Default | |
|---|---|---|
| `npr:through:show` | false | Draws lines behind clear surfaces too |
| `npr:through:width` | 0 | Pixels. 0 is as wide as the visible line |
| `npr:through:fade` | 1 | How much paler such a line gets. 1: by what the surfaces hold back. 0: not at all |
| `npr:through:color`, `:opacity`, `:dashes`, `:medium` and others | | As the visible line's |

An object can have its own look behind clear surfaces, as it can for hidden lines. A style with `npr:show = false`
keeps it out, and it is hidden there then:

```usda
def Xform "Engine"
{
    rel npr:style = </Styles/Pen>
    rel npr:through:style = </Styles/PenBehindGlass>
}
```

What a style leaves out comes from `npr:through:*` and then from the visible line of the same type. Such a style
shows the lines of its object behind clear surfaces, whatever `npr:through:show` says.

### What counts as clear

A part of a mesh, if its material says so. What it lets through is a number from 0 to 1:

| Surface | Lets through |
|---|---|
| `UsdPreviewSurface` | `1 - opacity`. With an `opacityThreshold` above 0: all, if `opacity` is below it, and nothing if not |
| `standard_surface` | `1 - opacity`, and of the rest `transmission`, times how bright `transmission_color` is, times `1 - metalness` |
| OpenPBR | The same with `geometry_opacity`, `transmission_weight`, `transmission_color` and `base_metalness` |
| MaterialX `mix` of two surfaces | `1 - mix` of what `bg` lets through and `mix` of what `fg` does. Each is one of these, or a mix again |
| Any other | Nothing, also as one of the two in a mix |

A value that is connected to an input of the material itself is read there. One that comes from a texture is
[a map](#textures), and so is the `mix` of two surfaces: a brick of glass with a print on it is clear where the print
is not. Where another node gives one of these values, the surface lets nothing through.

`primvars:npr:transmission`, a constant `float` on the mesh, decides instead of the materials for all of it: for
a mesh without one, with one the renderer can't read, or to hide what a material would show (`0`).

### Textures

| | |
|---|---|
| Read | `UsdUVTexture` with `UsdPrimvarReader_float2` and `UsdTransform2d`. MaterialX `image` and `tiledimage` with `geompropvalue`, `texcoord` and `place2d` |
| Between an image and the surface | MaterialX nodes that pick a channel, convert, invert or multiply |
| Several textures | One map, if they lie on the mesh in the same way |
| Cut-out | With an `opacityThreshold` above 0, or if nearly all values are either 1 or one lower number and those between are at a border. Then each place is there or it is a hole |
| Glass | No cut-out, however clear: only where the opacity is 0 a surface is not there. So a `transmission` of 1 keeps the lines of its mesh, and has no outline |
| A mesh without the primvar | All of it is at one place of the texture: the `default` of a `geompropvalue`, the `fallback` of a `UsdPrimvarReader_float2`, or (0, 0). In a hole of a cut-out it is as glass that holds back nothing |
| Any other map | Counts in eighths from place to place |
| Anything else | Hides, with one warning for a material that says why, and only if a frame asks for lines behind clear surfaces |

A hole in a cut-out is no special case: it is as glass that holds back nothing. So it needs `npr:through:show` too, and
old stages look as before.

With it, a cut-out is drawn as what is left of it. Its outline is a line of the type `border`, with that type's style.
The lines of the mesh end where the surface does:

| Line | Is there |
|---|---|
| An edge of the mesh: border, crease, outline | Where one of its two faces is |
| Where two surfaces run through each other | Where both are |
| An edge that someone asked for (`kEdgeForced`) | Everywhere |

Glass with a pattern keeps all of its lines and gets no others.

### Levels

What the surfaces let through is rounded to eighths, and each eighth is a style of its own. So a stroke does not
change its opacity along its way, and an SVG file has few groups. Less than a sixteenth is nothing: the line is
hidden there, and drawn as a hidden line if those are shown. A surface that holds back nothing (`1`) still counts, so
that what is behind it can have its own width or color.

Each surface on the way counts. A solid of glass has two, so what is behind it is as pale as behind two panes, and
what is in it as behind one.

## How it works

`findSegments()` (src/core/visibility.cpp) first does what it did before, with one change: clear surfaces hide
nothing. Then each part of a line that is visible so is split once more, by the clear surfaces before it.

1. **Which surfaces are clear** is settled in `Scene::commit()`: per part of a mesh (a face subset with a material), from
   `Scene::setClearMaterial()` and `Placement::transmission`. In a frame that draws no lines behind clear surfaces,
   nothing is clear, and all of the following is skipped.
2. **`rounding`** sends a second ray at every sample of a visible part. The filter function that leaves out a line's
   own faces passes through clear triangles, and for this ray notes them. Where the level changes between two
   samples, the place is found by halving, as the ends of hidden parts are.
3. **`clip`** asks `Shadows::covers()` for the intervals of a line that each clear triangle lies before, with the
   cuts it already has for hiding, and sweeps over them.
4. **A pane is counted once where two of its triangles meet.** A ray along a seam hits both, and so does a line that lies
   behind one. Two crossings are one if they are on the same object and each lies in the plane of the other, as far
   as rounding can tell.
5. **The outline of a curved clear surface** has triangles of its own surface before it here and there, as straight
   pieces stand for the curve. So it is looked at a little to both sides in the picture, and the clearer side is the
   answer: off the surface there is nothing before it.
6. **A textured surface** has a `ClearMap` (src/core/clearMap.cpp) and texture coordinates for each corner of its
   triangles. A ray asks for the value where it hits a triangle. With `clip`, the shadow of a line on a flat triangle
   is a straight way in the map too: `cross()` gives the pieces of it that have one value each. They are calculated
   from cell to cell, as between four values a way is a parabola, so nothing is too short to be found.
7. **How fine a map is** depends on the frame. It has sizes that are half as large each, and an instance uses the one
   where a value is about a pixel. For a cut-out a smaller one has how much of each value's area is cut out, so that a
   leaf far away is as large as one that is close.
8. **The outline of a cut-out** is found by `ClearMap::trace()`, cell by cell on each triangle: between four values the
   border is a hyperbola, and so many straight pieces stand for it as its size on screen needs. `findCutLines()`
   (src/core/cutOut.cpp) puts them on the mesh and gives those that meet at an edge the same point, so that they become
   one stroke. An edge between a face that is there and one that is not is such a border too. They depend on the camera
   only by the level of the map, and are kept as long as a mesh needs that level. They have a group of their own, after
   those of the meetings.
9. **The lines of the mesh** are cut in `findParts()`, after what hides them, by the same `cross()`. For a side of a
   triangle it looks a little inside of it: at the side itself a texture that repeats is halfway between its first and
   its last value.
10. **The style** of a part is the visible one, one of the eight levels, or the hidden one. `StyleTable` has the
   levels as sets of styles after hidden, visible, under and reflection.

Lines behind clear surfaces are drawn after hidden lines and those in mirrors, the palest first, and before all others.
Where lines lie on each other in an [SVG file](../README.md#svg-files), a visible one covers them, and they cover those
in mirrors. They are in groups such as `through-outline`, one for each look.

What else changed:

| Where | What |
|---|---|
| `Scene::firstHit()` | With depth of field, a line behind glass is as blurred as its own place, so this ray passes clear surfaces too |
| `closeGaps()`, `coverOutlines()` | A piece of an outline that turns out visible, or stands in for another one, takes the level at its own place |
| Intersections | Also found if only lines behind clear surfaces show them |
| Materials | `lookOf()` reads a mirror and what a surface lets through from the same network. `HdUsdccNprFollow()` (src/hydra/texture.cpp) follows a value to its textures. `mixOf()` puts two surfaces together: what shows through goes evenly with the textures of both and with that of the mix, so one map has it. A mix is a mirror if both are |
| Files | Read by Hio on the thread that draws, when a frame asks for these lines for the first time, and kept until no material has them |
| Meshes | Read only the texture coordinates that some material asks for. If a new one does, they are read again |
| Subdivision surfaces | Texture coordinates are carried to the smaller faces |

Depth and ids at such a line are its own, and not those of the glass: a click picks what is behind the pane.

## Limits

- **An outline is as good as its texture.** Where a value is as large as many pixels, it has the bends that a renderer
  shows there too.
- **It may move by a fraction of a pixel** when an object gets closer and another size of the texture is used.
- **A mesh with very many values** on it, 270 million at the size it is seen in, is looked at with a smaller size of the
  texture.
- **Textures that are not read**: `<UDIM>` tiles, images that change with time, patterns that are calculated,
  coordinates that other nodes make or change, and maps on spheres, cones and other round shapes.
- **Surfaces that are not read**: all but the three and their `mix`. MaterialX can add, multiply and layer surfaces
  too, and those hide. A mix has up to eight textures, which all lie on the mesh in the same way, and none of its
  surfaces has an `opacityThreshold`.
- **A mesh without the coordinates** that is all in a hole of a cut-out keeps its lines. A renderer does not show it.
- **Texture coordinates on a subdivision surface** are halved from edge to edge. They are not smooth within a face, as
  `faceVaryingLinearInterpolation` may ask for.
- **A cut-out mirror** mirrors where it is cut out too. The copies that motion multiples draw of a cut-out are whole
  cards.
- **A texture's size** follows from the closest place of an instance. A large floor with a pattern has it as fine in the
  distance as in front.
- **Nothing is bent.** Behind a solid of glass the lines are where they would be without it. A renderer that traces
  rays has them elsewhere.
- **Frosted glass shows sharp lines.** The roughness is not read.
- **No Fresnel.** Glass seen at a flat angle lets through as much as seen from the front. Absorption inside a solid
  (`transmission_depth`), thin walls and `displayOpacity` are not read either.
- **Eight levels.** A line behind a surface that lets through less than a sixteenth is hidden.
- **In mirrors** clear surfaces hide nothing, and the lines behind them are not paler.
- **Hidden lines stay as they are** behind clear surfaces, and nothing is [under](../README.md#line-and-wash) the
  lines there.
- **The primvar goes for a whole mesh.** A part of a mesh can be clear by the material of a face subset.
- **A stroke ends at the border of a pane**, as it does where something hides the rest of a line, and another one
  goes on behind the pane.
- **Without `npr:hideOccluded`** every line is visible, and none is paler.
- **A host that compares depths** puts these lines behind the glass, if its picture has the glass's depth there.
- **Time.** With nothing clear, or without the setting, there is none. Else each visible part of a line is looked at
  once more: `rounding` sends up to twice the rays, three times for the outline of a clear surface, and `clip` goes through the triangles before the part
  again. See [below](#time-and-memory).

## Tests

`tests/through_test.cpp` has these, with `rounding` and `clip`, and from a camera with and without perspective:

- **A box half behind a pane.** Each place of its lines is at the level the pane says, to 0.3 pixels at the pane's
  border, and all of them together are the lines without the pane: to 0.02 pixels with `clip`, to 0.1 with `rounding`.
- A pane that lets through too little hides as an opaque one, and so does any pane without the setting: the same
  segments. What is not clear still hides, before the pane and behind it.
- **Two panes** that cover each other in part: behind one, the other, both or none.
- **Seams.** Lines right behind where the triangles of a pane meet, and across them, are behind one pane, in one piece.
  Without the check for the same pane they come out as behind two.
- **A box of glass**: its far edges through one side, what is in it through one, what is behind it through two.
- **A ball of glass**: its outline is whole and nothing is before it; a bar behind it is seen through two sides.
- Styles of objects: one that wants none, one that asks without the setting, and that others stay hidden then.
- A mirror shows what is behind a pane as without it.
- The table of styles: opacity by level, `fade`, and the order they are drawn in.
- In pictures: the opacity of a line under a pane for 22 materials, the primvar, a face subset, a change of a material's
  own input, each setting, a style on a prim and on one above it, ids, depth, picking and an SVG file.
- With `npr:through:show` off again, the picture is the one from before.

`tests/cutout_test.cpp` has these for textures:

- **A way through a map** has what its places have: 400 random maps and ways, with all kinds of wrapping, compared at 500
  places each.
- **A map is the same as geometry.** What is behind a card with a square hole in its texture is what is behind four
  sheets around a real hole, to 0.1 pixels with `clip` and 0.3 with `rounding`: with and without perspective, from the
  front and from the side.
- A round hole, two cards with a hole each, a map from black to white, a hole in glass, a hole behind which a mirror is.
- A slit of a pixel is found by `clip`, and a texture with noise finer than a pixel is as one without.
- Coordinates on polygons with a bay, left-handed ones, and on subdivision surfaces at several levels.
- **The border of a cut-out** on 300 random maps and triangles: ways that go over it do so where it was found, to 0.05
  values.
- **A card's own lines** are those of the same shape made of sheets: a square hole, a band from side to side, half a card.
  A round leaf is one stroke that goes round, on one square or on 64, to 0.2 pixels.
- The end of a texture that does not repeat, squares of a mesh that are there next to others that are not, a floor that
  goes through a leaf, a bowl that a texture makes of a ball, and the outline in a mirror.
- The outline in a picture, with its ids and its style, and as a curve in the group `border` of an SVG file.
- In pictures: 22 materials for UsdPreviewSurface and 16 for MaterialX that show which way a texture lies, seven kinds of
  coordinates, face subsets, instances, and a change of the file, the coordinates, the threshold and the setting.
- **A mix of two surfaces** in 15 materials: by a number, by a texture, with a texture in one of the two as well, a mix
  in a mix, and with a surface or a mix that is not known. Clear glass with a print has as many strokes as glass that
  holds back half, and a cut-out with the same print has more.
- **A mesh without the coordinates** is all in a hole or all where the texture is, by what the node falls back to, and
  has the map again when it gets the primvar. One with too few coordinates still hides.

Storm shows the same holes in all of these materials that both read. It differs where something is missing: it shows
all through a surface whose texture, tiles or coordinates it can't find, and here such a surface hides.

By hand: [tests/scenes/leaves.usda](../tests/scenes/leaves.usda) without its fence, at 1200 pixels, against Storm. Each
place where Storm's leaves end has a line within half a pixel. The line itself reaches 1.8 pixels from there at the tips
of the leaf's teeth, where it has a corner. Without the setting, `leaves.usda`, all other scenes and the corpus are the
same as before the change, to the byte.

[tests/scenes/glass.usda](../tests/scenes/glass.usda), a case of glass, a tinted pane and a ball of glass,
looks as it should. With its second `RenderSettings` prim, which leaves the setting out, the picture is the same as
before the change, to the byte, and so are those of `bricks.usda` and `styles.usda`.

## Time and memory

Leaves on square cards with a texture of 256 pixels, all over each other in a ball, at 1200 × 800 on a Mac with an M-series
processor. The camera moves a little for each frame. In milliseconds, the first frame and the best of five more:

| Stage | Before, `rounding` | Without the setting | With it | With it, `clip` |
|---|---|---|---|---|
| 5,000 cards in one mesh | 40, 12 | 38, 16 | 318, 69 | 687, 482 |
| 20,000 cards in one mesh | 79, 27 | 68, 24 | 447, 131 | 1856, 1272 |
| 5,000 meshes | 261, 22 | 190, 15 | 276, 54 | 421, 243 |

Most of the difference is that there is more to draw: 78,000 pieces of lines and not 9,500 for the 20,000 cards. The
process needs up to 160 MB more with the setting, and no more without it.

## In steps

Each can be reviewed and used without the next.

1. Clear surfaces by the numbers of their materials and by `primvars:npr:transmission`, with settings, styles, both
   kinds of visibility and SVG files.
2. Textures: `opacity` and the others from a `UsdUVTexture` or a MaterialX image, and with them cut-outs: what is behind
   their holes, their outlines, and the lines of a card only where it is there.
3. Counting surfaces, the report's mode (a): a style by how many are before a line, hidden lines included, with a
   solid counted once. A tint by `transmission_color`, Fresnel and `displayOpacity`.
4. The lines behind clear surfaces as an AOV of their own, as those in mirrors are, clear surfaces in mirrors, and the
   list of surfaces before each piece of a line as data for other tools.

## Open questions

1. Should a solid of glass count once? Two panes and a block look the same to this step, and a user who thinks in
   objects may expect the block's own number. It needs closed meshes and pairs of front and back.
2. Should the levels be a setting? Eight is a guess: enough that steps do not show, few enough for an SVG file.
3. Should `npr:through:show` be on by default? As for mirrors, the design says no: old stages would look different.
4. Should hidden lines be paler behind glass too?
