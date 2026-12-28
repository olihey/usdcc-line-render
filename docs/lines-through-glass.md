# Lines behind clear surfaces

The design of [lines behind clear surfaces](../README.md#lines-behind-clear-surfaces). Step 1 is built,
[steps 2 to 4](#in-steps) are not. It is phase 4 of
[the research report](../reports/USD%20Hydra%20line%20render%20delegate.md#transparency-is-tractable-refraction-through-curved-glass-is-research),
its mode (b): what is behind a pane of glass, in a case or under a sheet of tracing paper has its lines, and they are
paler the less the surfaces before them let through. Nothing is bent, so this is exact for a thin sheet and a way of
drawing for a solid of glass.

## What a user sees

With `line:through:show`, a surface that lets light through no longer hides the lines behind it. They are drawn as
the visible ones, with an opacity that is multiplied by what all clear surfaces on the way let through: behind a pane
that holds back half, a line is half as strong, and behind two such panes a quarter.

Without the setting, and without a [style that asks for it](#settings), every surface hides as before and the picture
is the same to the byte.

### Settings

They work as those for hidden lines do: on a `RenderSettings` prim, or set by a host.

| Setting | Default | |
|---|---|---|
| `line:through:show` | false | Draws lines behind clear surfaces too |
| `line:through:width` | 0 | Pixels. 0 is as wide as the visible line |
| `line:through:fade` | 1 | How much paler such a line gets. 1: by what the surfaces hold back. 0: not at all |
| `line:through:color`, `:opacity`, `:dashes`, `:medium` and others | | As the visible line's |

An object can have its own look behind clear surfaces, as it can for hidden lines. A style with `line:show = false`
keeps it out, and it is hidden there then:

```usda
def Xform "Engine"
{
    rel line:style = </Styles/Pen>
    rel line:through:style = </Styles/PenBehindGlass>
}
```

What a style leaves out comes from `line:through:*` and then from the visible line of the same type. Such a style
shows the lines of its object behind clear surfaces, whatever `line:through:show` says.

### What counts as clear

A part of a mesh, if its material says so. What it lets through is a number from 0 to 1:

| Surface | Lets through |
|---|---|
| `UsdPreviewSurface` | `1 - opacity`. With an `opacityThreshold` above 0: all, if `opacity` is below it, and nothing if not |
| `standard_surface` | `1 - opacity`, and of the rest `transmission`, times how bright `transmission_color` is, times `1 - metalness` |
| OpenPBR | The same with `geometry_opacity`, `transmission_weight`, `transmission_color` and `base_metalness` |
| Any other | Nothing |

Only numbers count. Where a texture or another node gives one of these values, the surface lets nothing through.
A value that is connected to an input of the material itself is read there.

`primvars:line:transmission`, a constant `float` on the mesh, decides instead of the materials for all of it: for
a mesh without one, with one the renderer can't read, or to hide what a material would show (`0`).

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
6. **The style** of a part is the visible one, one of the eight levels, or the hidden one. `StyleTable` has the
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
| Materials | `lookOf()` reads a mirror and what a surface lets through from the same network |

Depth and ids at such a line are its own, and not those of the glass: a click picks what is behind the pane.

## Limits

- **No textures.** A leaf on a card with a cut-out map hides all that is behind the card. That is step 2.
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
- **Without `line:hideOccluded`** every line is visible, and none is paler.
- **A host that compares depths** puts these lines behind the glass, if its picture has the glass's depth there.
- **Time.** With nothing clear, or without the setting, there is none. Else each visible part of a line is looked at once more: `rounding` sends up to twice
  the rays, three times for the outline of a clear surface, and `clip` goes through the triangles before the part
  again. This is not measured on a large stage yet.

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
- With `line:through:show` off again, the picture is the one from before.

By hand: [tests/scenes/glass.usda](../tests/scenes/glass.usda), a case of glass, a tinted pane and a ball of glass,
looks as it should. With its second `RenderSettings` prim, which leaves the setting out, the picture is the same as
before the change, to the byte, and so are those of `bricks.usda` and `styles.usda`.

## In steps

Each can be reviewed and used without the next.

1. Clear surfaces by the numbers of their materials and by `primvars:line:transmission`, with settings, styles, both
   kinds of visibility and SVG files.
2. Textures: `opacity` and the others from a `UsdUVTexture` or a MaterialX image, and with them cut-outs. A line is
   looked at more closely only where a textured surface is before it, and the border of a cut-out is found by halving.
   The renderer reads no textures and no texture coordinates so far.
3. Counting surfaces, the report's mode (a): a style by how many are before a line, hidden lines included, with a
   solid counted once. A tint by `transmission_color`, Fresnel and `displayOpacity`.
4. The lines behind clear surfaces as an AOV of their own, as those in mirrors are, clear surfaces in mirrors, and the
   list of surfaces before each piece of a line as data for other tools.

## Open questions

1. Should a solid of glass count once? Two panes and a block look the same to this step, and a user who thinks in
   objects may expect the block's own number. It needs closed meshes and pairs of front and back.
2. Should the levels be a setting? Eight is a guess: enough that steps do not show, few enough for an SVG file.
3. Should `line:through:show` be on by default? As for mirrors, the design says no: old stages would look different.
4. Should hidden lines be paler behind glass too?
