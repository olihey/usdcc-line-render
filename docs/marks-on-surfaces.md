# Marks on surfaces

The plan for marks of a pen on solid surfaces: engraved lines, hatching and dots that show light and form, as they do on
[smoke](../README.md#marks-on-smoke) already. All of its [steps](#in-steps) are built: engraving, hatching and dots work, and the
[README](../README.md#marks-on-surfaces) says how to use it. The plan rests on a trial, whose numbers it quotes.

![Four pictures of the trial: hatching with the marks of smoke, then lines, dots and pale lines that are fixed to the object](marks_trial.jpg)

Marks are fixed to the object and not to the picture. A line is where a plane cuts through the object, and a dot is a place on
its surface, so they stay where they are when the camera moves. How many of them there are goes by their size in the picture.

The first version has:

- Engraving, hatching and dots on meshes, in any medium, in pictures and in SVG files, on all platforms.
- Settings for each object. Without them the picture is the same to the byte.
- A tone from one light, its shadows, how open a place is, and the color of the material.

It does not have marks in mirrors, behind clear surfaces or on hidden parts, lights of the stage, strokes of paint that fill a
surface. Lines that [follow the curvature](#lines-along-the-curvature) came after it.

## What a user sees

```usda
def Xform "Statue"
{
    token npr:marks = "engraving"
    token npr:marks:pattern = "crossed"
    rel npr:marks:style = </Styles/Burin>

    def Mesh "Base"
    {
        token npr:marks = "none"
    }
}

def Mesh "Sky"
{
    bool npr:marks:shades = false
}
```

What a prim says goes for all meshes below it, unless one says otherwise, as for volumes. The statue is engraved and its base is
not. The sky has no marks, as nobody asked for any, and it throws no shadow on the statue either.

### Settings

In the schema `LineMarksAPI`, for any prim:

| Attribute | Default | |
|---|---|---|
| `npr:marks` | `none` | `none`, `engraving`, `hatching` or `dots` |
| `npr:marks:style` | | A relationship to the `LineStyle` of the pen. Its width is that of a mark at its widest. Without a style it is dark ink, as wide as suits the spacing |
| `npr:marks:pattern` | `plain` | `crossed` for a second layer in the shadow, of engraving and hatching |
| `npr:marks:tone` | `shadow` | With `light` marks are widest in the light: for a pale pen on a dark ground, as on a scratchboard |
| `npr:marks:spacing` | 9 | Pixels at the [reference height](../README.md#picture-size) from one line to the next. Where it is darkest strokes are 0.62 times as far apart, and dots half as far |
| `npr:marks:axis` | (0.28, 0.9, 0.33) | The direction across the planes that cut the lines, in the space of the object |
| `npr:marks:along` | `planes` | `curvature` for lines and strokes that [follow the form](#lines-along-the-curvature) |
| `npr:marks:material` | 0.5 | How much a dark material makes the tone darker, from 0 for not at all to 1 |
| `npr:marks:fill` | 0 | How much of all tones is [filled](#large-areas-of-black) with ink, from the darkest on |
| `npr:marks:gap` | 0 | Pixels of [paper](#a-line-of-paper-between-dark-forms) around what is filled where it covers something else that is |
| `npr:marks:shades` | true | Whether the object throws shadows on what has marks |

One on `RenderSettings`, in `LineSettingsAPI`:

| Attribute | Default | |
|---|---|---|
| `npr:marks:light` | | The direction towards the light, in the world. Without it the light comes from the upper left of the picture, as for paint and smoke |

- The names are those of smoke where they mean the same. `npr:volume:marks` stays as it is, and a volume does not read `npr:marks`.
- For a moving camera, set `npr:marks:light`. A light that goes with the camera changes the tone of a place, and marks would swell
  and shrink with it.
- The full-frame style [`hatching`](../README.md#full-frame-styles) stays, too. It is a filter over a shaded picture and needs usdcc Render
  and Metal. Marks are strokes, need neither, and go to SVG files.
- Marks lie under all lines and have the depth and the ids of their object, so a click on one picks it.

## What the trial showed

| | |
|---|---|
| `findMarks()` of the smoke works on solids as it is | Its lines kink where one object covers another, and they slide over a surface. So surfaces get marks of their own, and smoke keeps these |
| Lines from planes in the object stay in place | Over a camera move of 36 pictures, 14 % of places on the objects changed between ink and paper from one to the next, and 29 % with the marks of smoke. Some of both is the rounding to pixels |
| A line for every power of two of the spacing | Lines come and go one by one while the camera gets closer, at the same density in the picture |
| Media | Charcoal worked without a change |
| SVG | 1,328 marks of a small scene came out as filled paths |
| A small scene, 1200 by 800 | About 0.25 s for the light and 0.3 s for lines. Twice as wide and high, it is 1.4 s for each |
| Dots | About 3 s for the first picture, to spread them, and 0.05 s for each one after it. They are the same for every camera |
| 283 meshes with 2.4 million points, 1600 wide | 3 s for the light, 5 s for lines, 9 s for dots |

What went wrong is as useful:

- The dome of a sky got marks, and put everything into shadow. Hence `npr:marks` is asked for, and `npr:marks:shades` is there.
- Around a place where a plane only touches a round shape, lines are rings, like a target. See [below](#rings).
- The materials did nothing, so a black object was as pale as a white one.

## How it works

### Where it goes

In `src/core`, without Hydra, between the lines and the smoke. Smoke then hides marks as it hides lines:

1. `surfaceTone` looks at each pixel once with `Scene::firstSeen()` and keeps the instance, the triangle, the place in
   the object, the depth and which way it faces.
2. `surfaceMarks` finds where lines or dots are, and asks `surfaceTone` how dark it is there. That makes strokes with a width at each
   point, which it adds with `StyleTable::addArea()`.
3. The media, the rasterizer and the SVG writer do the rest, as for any stroke.

Both do nothing if no instance in the picture asks for marks. `renderSvg()` calls them too, with pixels that are half as large.

The two are apart as the tone is of use for more than marks: large areas of black and lines at the border of a shadow
need the same.

### The tone

From 0 in the light to 1 in the shadow:

- The light, by how much the surface faces it, or none where something is in the way.
- How open the place is: 24 rays all around it that go 0.18 of the size of all that throws shadows. A sky that throws none
  does not count, but a ground that goes on for miles makes that long, and then a wood is dark all over.
- Times the brightness of the material as the eye sees it, by `npr:marks:material`. That is the lightness of the CIE, where a color of
  0.8 is as light as paper: white paint has it, and so do `standard_surface` and OpenPBR if nobody says another one.

What says `npr:marks:shades = false` throws no shadow, nor does what is clear. The scene knows what is clear only if something asks:
lines behind clear surfaces, or marks. If it is marks alone, the lines are found as if all were solid.

Something round stands for a smooth shape, however coarse it is: over edges of less than 40 degrees the light goes on evenly.
The border of its own shadow still has the corners of its faces.

The color is that of `UsdPreviewSurface`, `standard_surface`, OpenPBR or `surface_unlit`, or of a mix of them. `material.cpp` reads it with
what it finds for mirrors and clear surfaces, only if a frame needs it. Each part of a mesh has its own material. A texture counts with its
mean: marks are too far apart to show more than its large areas. It is taken in light and not in sRGB, without the holes of a leaf, and
from up to 512 by 512 pixels. A mesh without a material that can be read is white, so that it looks as in the trial. That goes for
toon materials that find their own light with nodes, as those of the large scene of the trial do.

### Lines

- A place has a number: how far it is along the axis, in the object's axes and the scene's unit of length. A line is where that
  is a multiple of a step.
- The step is a power of two of a fixed length, and each pixel has the one that suits the spacing there. A line that
  belongs to a coarser step goes on, and others fade out, so nothing jumps.
- The width is the room between the lines times the tone to the power of 1.25. So a surface seen from the side is not darker than its
  tone.
- Pieces that are shorter than four times the spacing are left out, or they would be crumbs where the light fades.
- Lines end where the number jumps, at an outline or a fold.

The trial followed each level through all of the object's pixels, so many levels were slow. Now one pass goes over the
squares between four pixels, finds all levels that pass through each, and joins the pieces. That costs a pass over the pixels and the
length of the lines, however many levels there are.

The other way is to cut the triangles by the planes and to send the pieces through the visibility of the lines. It is
exact at any size, and mirrors and clear surfaces would come for free. But a tree has millions of triangles that are smaller
than a pixel, and the tone would have to be found for each piece all the same. With pixels the cost has a bound. The way is
open for later, as the numbers and the steps are the same.

### Rings

Where the surface lies almost in a plane of the axis, strokes take a second axis, and between the two they cross for a bit, as an
engraver changes direction: from 24 degrees between the axis and the way that the surface looks, and wholly from 14. That goes by the
normal in the object at rest, so it does not change with the camera.

Engraved lines keep their rings. With the second axis a ball had a disc of straight lines with a clear border, which looks more like a
mistake than the rings do. A wider change had no border, but the crossed lines made a pattern of their own over much of the ball,
and a flat ground had lines in two directions. Strokes are loose enough to hide the change, and on rings they looked like a target.

### Hatching

Engraved lines in pieces. A second number, along the line, says where a stroke ends, with a shift for each line that comes from its
number. So strokes stay in place, too.

- The second number is how far a place is along the one of the two other axes that the line follows more. Strokes end at multiples of a power
  of two of it, made up to 1.4 times as long or as short for each line. As the camera gets closer, a stroke becomes thin in its middle and falls in two.
- A stroke has the mean tone of its place, and gets thin at both ends and where the shadow under it ends. It ends at an edge of more
  than 41 degrees, or it would have the mean of two walls.
- Where it is lighter there are fewer strokes: their lines go as those do that are too close to each other. The number goes with the tone to
  the power of 0.75, and the width with the rest, so there is as much ink as the tone asks for.
- The darkest places have about 55 % ink. The lines are 0.62 times as far apart as engraved ones, as many fine strokes look better than few wide ones.
- The part of a stroke that is outside of the picture counts for its tone. So marks are found for half a stroke more on all sides, and a
  tile has the strokes of the whole.

### Dots

The trial spread them over each mesh once. That took 3 s for the first picture, and a ground that goes on for miles would need
endless dots. So no mesh has any now:

- There is one pattern of dots on a plane without an end, in the object's axes and the scene's unit of length. It lies on a surface along
  the axis that the surface looks along the most. So each pixel can tell which dots are in it, without its triangles or its neighbors,
  and it does not matter how large the object is. An object's scale is part of its axes, so it does not stretch the pattern.
- The dots come in an order: each has a distance, and those with at least that much are never closer to each other than that. There
  are always 0.41 of them for a square with that side. A place shows those that suit its tone and its size in the picture, so when the
  camera gets closer, dots come in between and the others stay.
- The pattern is worked out in blocks where someone looks, and is the same in every run. Blocks are kept from one picture to the next.
- Slopes are the price. At 45 degrees between two axes the pattern is 1.4 times as long in one direction, and at most 1.7 times. The dots
  there are as many in the picture as elsewhere, but not as even. Two patterns that meet know nothing of each other, so two dots may touch.
- What is covered goes with the tone, to the power of 1.25 as for lines. Both the number and the size of the dots grow with it. New dots
  start small, so nothing jumps.
- The darkest places have 40 % ink, and lines 86. More dots would grow together.
- A dot that would lie over the border of its object is made smaller. In an SVG file each is a circle.

### Large areas of black

With `npr:marks:fill` all that is darker than 1 less that number is filled:

1. The tone is smoothed over 6 pixels of a setting, along the rows and then the columns of pixels. That stops where a surface ends or has an
   edge, so the corner of a house stays sharp.
2. Objects with the same pen have one picture of numbers, so there is no seam where two of them meet.
3. Areas and holes that are smaller than a square with 1.2 times the spacing to each side are left out.
4. What is left is filled with strokes side by side along its border, as the shapes of smoke are. So any medium can fill it, and an SVG file has it, too.

Lines get wider from 0.3 below that tone on, and beside an area all strokes are there, so they run into it. Well inside of it there are none.

The tone is needed for a whole area and not only beside lines. It is found for every second pixel to each side first. The others have the mean
of those around them if these are all well on one side of the border, and else their own. That takes half as long again as no area does, and looks
the same: 0.08 s in place of 0.06 for the small scene, and 0.6 in place of 0.4 for the large one.

In usdcc's viewport a turn of the camera in the large scene takes 0.22 s for each frame with lines alone, 0.38 s with engraved lines and 0.66 s with
filled areas as well, with 1172 by 1386 pixels.

### A line of paper between dark forms

Dark objects that lie before each other grow into one shape. With `npr:marks:gap` the one in front keeps a line of paper around it, as woodcuts
have it:

1. Its last pixels are those where the surface does not go on to the next pixel and is in front of what is there, both of them filled.
2. Where two objects touch, as a ball and the ground, neither is in front. Then it is the one that is seen less from the side: that is the
   thing, and the other is what it stands on. A round one is judged 12 pixels inside of its end, as all that is round is steep at its end.
3. From what lies behind, all is taken away that is nearer to such a pixel than half of the outline and the gap. The gap so begins where the outline ends.
   The ink goes on under an outline as far as that wobbles, or a hair of paper would show between them.
4. Crumbs that this leaves are paper, too, and so are lines beside an area that are less than twice as long as they are wide.

The large scene takes 0.70 s in place of 0.64 with it, measured one after the other.

The one in front decides, so a figure can have a gap and the trees behind it none. A body has no gap in itself unless a part of it covers another one.

### Lines along the curvature

With `npr:marks:along = "curvature"` each corner of a triangle has a number, and a line is where that is a multiple of the step. It takes
the place of the distance along the axis, and all that comes after is the same: the steps, how lines fade, and how wide they are.
`src/core/curvature.cpp` finds the numbers, for each part of a mesh that hangs together and up to its sharp edges:

1. How each point is bent, from how the normals change along the sides of the triangles around it. The direction in which it is bent the
   most is that of the lines. It is sure where the two curvatures differ a lot, and not at all on a flat piece, a ball or a saddle.
2. Directions are evened out over 0.12 of the size of the part, and the sure ones decide for the others.
3. A line has two ends and no direction, but numbers grow to one side of it. Which side that is goes on from the surest place to its
   neighbours, or it is the one of the axis. Both are tried and the better one stays. The first has no seams, but fails on a
   [ring](#lines-around-a-ring). The second has two places there where lines meet at an angle.
4. The numbers whose slope is nearest to these directions, with a length of 1, so that lines are as far apart as planes would be.

Crossed lines go the other way, by numbers of their own. Steps 2 to 4 are each a large system of equations, solved by conjugate
gradients whose steps come from ever coarser versions of it. Simpler ways, which go from neighbour to neighbour, get less far the finer a mesh
is, and then the lines go by its triangles.

A part that is bent about as much in all directions is a ball, and has the lines of the planes. If a part three times as large is close to it,
the planes go by the lines of that one, so those of an eye go on from its lids.

**Strokes** are cut out of the lines by the numbers of the lines that cross them. On a flat part they are those of [hatching](#hatching) along the planes.

Numbers go by where a mesh is at rest, and are kept for as long as it is drawn. Those of a subdivision surface come from its cage
and are refined as its points are. So they are the same at all levels, and the head of a monkey takes 0.01 s and not 15. Cylinders, cones and
capsules have exact rings.

All meshes of a picture that have none yet are done at once. That takes about 12 µs for each point of a mesh, so a part with more than 300,000 points
has the lines of the planes. The large scene has 283 meshes, and its first picture takes 1.3 s more on a busy computer. Later ones
take as long as with planes, and so do those of a mesh that moves.

#### Lines around a ring

On a ring numbers would grow all the way round, and then do not fit where they began. They may be off by a period there, if that is a power of
two: then every line of a finer step goes on. For a part with holes, whose lines fit badly without that:

1. A tree of its points and one of its triangles leave one side for each way around that no other has, and so changes along the sides that are 0
   around each triangle and 1 around one hole.
2. Evened out, those say how much the numbers should change on each way. The largest of these is the period, and the others are rounded to a
   multiple of it.
3. The numbers are stretched until the period is a power of two. So lines there are at most 1.4 times as close or as far apart, which only moves
   the place where others come in between.

The numbers of a cage are refined twice, with the jump at two places, and each corner takes those that have none there. Parts with more than 12
ways around keep what they have without.

In steps:

1. Engraved lines, the setting, and what is above. Done.
2. Less time and a limit for very large meshes, small parts that follow what is around them, such as the balls of eyes, and a ring without seams. Done.
3. Hatching, a figure that moves, the row in the panel, and pictures for the README. Done.

### What changes its shape

A mesh that bends moves through the planes, and lines would swim over a figure that walks. The numbers therefore come from its
points at rest:

1. The primvar `Pref` or `rest` of the mesh, if it has one.
2. For a mesh that a skeleton or blend shapes move, the points that this starts from.
3. Else its points as they are first in the file, so every frame has the same. If its faces change with time there is no such place:
   it goes by its points as they are, with one warning.

A primvar with another number of points is left out. All of this is read only for a mesh with marks.

They are refined with a subdivision surface as its points are, as a surface of their own. Each triangle then says how a place on it
goes over into one at rest, and so do the steps from a pixel to the next, by which lines and dots know how far apart they are in the
picture. So a part that is stretched has as much ink as before, with other marks in between. Dots go by the same numbers.

Two parts that touch, such as lips, may be apart at rest. Lines end there, as they would run along the seam otherwise.

### In a viewport

The tone took four fifths of the time, with 25 rays for each pixel. But where lines are is known without it. So they are found
first, those too short or too thin for a mark are left out, and the tone is found only for the pixels beside the others: a quarter of
the picture for the small scene, and at most two fifths. That changes no pixel. With `Settings::preview` there are 8 rays in place of
the 24 that say how open a place is.

| | Before | Final | Preview |
|---|---|---|---|
| The small scene, 1200 by 800 | 0.13 s | 0.06 s | 0.03 s |
| The large one, 1600 by 588 | 0.74 s | 0.44 s | 0.4 s |

The aim was a tenth of a second for the small scene in a preview, which is reached, and no more than twice the time without marks for
the large one in a final picture. That takes 0.19 s without them, so it is 2.3 times as long. In a preview half of its time goes
into its lines and not into marks. Fewer rays in a final picture would save more, but leave grain in the tone.

Dots take as long as lines in both, with 7,400 of them in the small scene and 31,600 in the large one. The first picture takes 0.05 s
more, for the pattern.

Hatching takes about 0.05 s more than lines for the small scene, and is about a fifth slower for the large one.

The brightness of materials takes no time that can be measured, but for textures: twelve of them with 4096 by 4096 pixels take 0.5 s more
in the first picture, and are not read again.

## In steps

Each is a pull request of its own that can be used by itself, but for the first.

1. **The tone.** Built: [surfaceTone](../src/core/surfaceTone.h) with the light and the shadows, and `Placement::shades` for
   what throws none, which step 2 made `Instance::shades`. It is tested in `src/core` alone.
   It takes 0.1 s for a small scene at 1200 by 800, and 0.65 s for the large one of the trial, whose surfaces were not refined
   for this.
2. **Engraving.** Built: [surfaceMarks](../src/core/surfaceMarks.h) with the lines in one pass, `LineMarksAPI` with what a prim hands down,
   `npr:marks:light`, pictures and SVG files. When the camera turns by one degree, 5 % of the places on the objects change between ink
   and paper.
3. **Quick enough.** Built: the tone only [beside lines](#in-a-viewport), and with fewer rays in a preview.
4. **Dots.** Built: [dotPattern](../src/core/dotPattern.h), and `surfaceMarks` puts it on the surfaces. When the camera turns by one
   degree, 3 % of the places on the objects change between ink and paper.
5. **Materials.** Built: `Scene::setColorMaterial()` has how bright each one is, and `surfaceTone` makes the tone darker by it.
6. **Meshes that change their shape.** Built: `MeshInput::rest` has [where the points are at rest](#what-changes-its-shape). When a
   shape bends by four degrees for each unit of its length, 4 % of its places change between ink and paper with lines, and 2 % with
   dots. By its points as they are it was 13 % and 9 % at least.
7. **Rings and hatching.** Built: [strokes](#hatching) along the lines, with a second axis [where those would be rings](#rings).
   When the camera turns by one degree, 4 % of the places on the objects change between ink and paper.
8. **Looks.** Built: [styles/marks.usda](../styles/marks.usda) with `Engraved`, `Woodcut`, `PenHatched`, `CharcoalHatched`, `Stippled` and
   `Scratchboard`, and the attributes in the [Line Styles panel](../README.md#styles-in-usdcc).

The code of the trial does not go in. It takes its settings from an environment variable, and the lines are rewritten in step 2.

### Tests

- Without `npr:marks` pictures and files are the same to the byte.
- A sheet of an even tone has that much ink, at three spacings and seen straight and from the side.
- No mark lies outside of its object, or over one that is before it.
- When the camera moves, the same places are followed as in the trial, and no more of them change than there.
- A tile of a picture has the marks of the whole. So does every run.
- What a prim hands down, `none` below it, and a change of each attribute while the renderer runs.
- Instances, a mirrored transform, a mesh without triangles, a camera inside of an object. What has a scale of zero along an axis
  is not met by rays, so it has no marks, as it hides no lines.
- A figure that bends keeps its marks in place.
- Smoke before marks hides them.

### After the first version

- **Lines that follow the curvature**, as in Hertzmann and Zorin's [Illustrating Smooth Surfaces](https://mrl.cs.nyu.edu/publications/illustrating-smooth/).
  In a trial they were clearly better on limbs, cloth and the head of a monkey, and a little on a face. Built, see [above](#lines-along-the-curvature).
- **Large areas of black.** Built, see [above](#large-areas-of-black), with a [line of paper](#a-line-of-paper-between-dark-forms) where a dark form
  lies before another one.
- **Strokes of paint** that fill a surface, spread as the dots are.
- **Dots that stay even** on a ground seen from low down. They would have to go by the camera, and then they move.
- Marks in mirrors and behind clear surfaces, lights of the stage, and textures in full.

## Decided

1. **The light.** One direction, from the upper left unless `npr:marks:light` says otherwise. The first distant light of the stage
   is what a user would expect in a lit stage, but paint and smoke do not go by that either.
2. **Asking for marks.** Only on prims, so a whole picture has them by `npr:marks` on its root prim. A setting on
   `RenderSettings` would be quicker to try from a host, and would put marks on the sky as well.
3. **The name.** `npr:marks`, beside `npr:volume:marks`. One name for both would be neater, but would change files that are there.
4. **Material.** 0.5, so dark objects are darker than others and still show their form. With 0 all objects look like plaster, which
   suits technical drawings.
