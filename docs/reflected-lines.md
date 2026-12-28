# Lines in flat mirrors

The design of [lines in mirrors](../README.md#lines-in-mirrors). Steps 1 and 2 are built, [step 3](#in-steps) is not.
It is the first of the three steps for reflections in
[the research report](../reports/USD%20Hydra%20line%20render%20delegate.md#transparency-is-tractable-refraction-through-curved-glass-is-research):
a polished floor, a mirror or a calm sheet of water shows the lines of what it reflects. Curved mirrors and
refraction are not part of it.

## What a user sees

With `line:reflection:show`, lines appear in every flat mirror of the scene, where a renderer that traces rays has the
reflection. They are paler than the real ones, end at the border of the mirror, and go behind whatever stands in front
of it.

### Settings

They work as those for hidden lines do: on a `RenderSettings` prim, or set by a host.

| Setting | Default | |
|---|---|---|
| `line:reflection:show` | false | Draws lines in mirrors too |
| `line:reflection:width` | 0 | Pixels. 0 is as wide as the visible line |
| `line:reflection:opacity` | 0.5 | In the AOV of these lines alone they are whole unless something gives an opacity |
| `line:reflection:color`, `:dashes`, `:medium` and others | | As the visible line's |
| `line:reflection:fresnel` | false | Step 3. Multiplies the opacity by how much the mirror reflects at that angle |
| `line:reflection:mirrors` | 8 | The most mirrors in a scene that count: the largest ones |

An object can have its own look in mirrors, as it can for hidden lines. A style with `line:show = false` keeps it out:

```usda
def Xform "Dancer"
{
    rel line:style = </Styles/Pen>
    rel line:reflection:style = </Styles/PenInFloor>
}
```

What a style leaves out comes from `line:reflection:*` and then from the visible line of the same type.

### What counts as a mirror

A flat part of a mesh, if its material says so. All three must hold, with numbers and not a texture behind them:

- The roughness is at most 0.05. More makes a reflection too soft for a line to be right in it.
- It reflects at least 5 % of the light that falls straight on it. So a polished floor counts, and plain plastic or
  glass with its 4 % does not.
- The terminal is `UsdPreviewSurface`, `standard_surface` or OpenPBR. A coat on it counts like the surface itself.

`primvars:line:mirror`, a constant `bool` on the mesh, decides instead of the material: `true` for a mirror without
one, or with one the renderer can't read, and `false` for none.

All mirroring triangles in one plane are one mirror, whether they touch or not, so a floor of tiles is one. "Flat"
is judged as far as rounding can tell:

- Of a mesh, planes with less than 1 % of its mirroring area do not count. So a ball made of small faces is no mirror.
- Of a subdivision surface, the faces count whose neighbours are all in the same plane. A flat floor does, and the
  faces next to a bevel do not, as they bend.
- The flat ends of cylinders and cones count.
- The back of a face mirrors only if the mesh is `doubleSided`.

### Opacity

Which opacity looks right depends on the ground, which this renderer does not know. On a dark floor only the
reflection is bright, so a black line in it is as black as a real one: 1 is right there. On a light floor, or on
paper, the same line would be far too strong. 0.5 is a compromise. `fresnel` is for light floors that reflect more
towards the horizon. With an index of refraction of 1.9 that is 10 % straight down and 35 % at 77 degrees.

A floor with a pattern or lights of its own needs more than one number: a line in it should take away the reflected light
and nothing else. Only the renderer of the surfaces knows how much that is at a pixel. So the lines in mirrors are an
[AOV of their own](../README.md#over-a-floor-that-shines), and whoever lays the pictures over each other does the rest. This
is right on any ground, and makes `fresnel` a matter of drawings without a renderer below.

## How it works

What a flat mirror shows is the scene as a second camera sees it, which is the first one mirrored at the plane. With
the mirror's matrix put before the frame's `view`, and the same projection, everything comes out in the pixels where
the reflection is. No line has to be moved afterwards.

`findSegments()` (src/core/visibility.cpp) does all that depends on the camera, and runs once more for each mirror:

1. **Contours** follow from the mirrored eye. They are other ones than in the direct view, so they can't be copied.
   Creases, borders and intersections are the same, and so are the meshes, the ray tracing structure and the meetings.
2. **The near plane** is the plane of the mirror. What lies behind it neither has lines nor hides any.
3. **Three questions** decide whether a part of a line shows. The answers are intervals along the line, and what
   all three have in common is drawn:
   - Does anything hide it on the way to the mirror? As today, from the mirrored eye.
   - Is there a mirror where it appears? A cut with the triangles of the mirror.
   - Does anything hide that place from the camera? The image of the line in the mirror is a line in space itself,
     that lies on the mirror. So this too is today's test, from the real eye.
4. **What lies on the mirror**, such as its own borders and the line where a post stands on it, is left out. It would
   lie on the real line. The margin is a few times the rounding of the objects, so a thing 0.01 above a floor a few units
   wide has its line.

The far plane does not cut off what is in a mirror. It often is just behind the scene, and the way by a mirror is longer.

`rounding` and `clip` both can answer the first and the third question, so [SVG files](../README.md#svg-files) have
the lines too, in groups such as `reflection-outline`.

What else has to change:

| Where | What |
|---|---|
| `Scene::commit()` | Curved surfaces must be as fine as any of the views needs. Today what is outside of the picture counts for nothing, but it may be in the mirror |
| `StyleTable` | A fourth set of styles beside hidden, visible and under. Drawn after hidden lines and before all others |
| `joinSegments()`, `joinEnds()` | A line and its reflection never become one stroke. Each view has its own groups |
| Depth and ids | Those of the mirror, at that place, with the element id at the middle of a piece of a line. It is what a renderer of surfaces has there, and a host that compares depths would put anything deeper behind the floor |
| Depth of field | Step 3. Until then a line is as blurred as the mirror. Needs the length of the whole way, by the mirror to the object. So the picture gets a second depth for the blur alone. The mirror itself must not cut off the blur of what it shows |
| Materials | The renderer read none before. It needs the Hydra prim for them and their constant inputs, and no shading |

Lines by hand need nothing: a wobble belongs to a place on the object, so lines in a mirror keep their shape from
frame to frame as the others do.

## Limits

- **One reflection.** Mirrors in mirrors are blank.
- **Flat mirrors only.** A scene may have hundreds: `line:reflection:mirrors` stops that, and a warning
  names the first one that is left out. The choice goes by size in the scene and not in the picture, so
  no mirror comes and goes as the camera moves.
- **Without `line:hideOccluded`** nothing hides lines in a mirror either, but they still end at its border.
- **No hidden lines in mirrors**, and nothing under reflected ones ([line and wash](../README.md#line-and-wash)).
- **No normal maps or bumps.** The reflection of a renderer that has them ripples, and the lines stay straight.
- **A textured roughness** is not read, nor is any other value that matters and comes from a texture or a node. Such a floor needs `primvars:line:mirror`.
- **A mirror on a part of a mesh** can come from the material of a face subset, but the primvar goes for the whole
  mesh.
- **Nothing of refraction** follows from this. Lines seen through a pane of glass need the occluders on the way, which
  is another mechanism.
- **Time.** Each mirror in view takes up to as long as finding the lines of the picture. Lines that can't be in the
  mirror are dropped early. Mirrors that are out of the picture or seen from behind cost nothing.

The report asks for a legal review of US 11,087,523 before the second step, which looks at samples. This step starts
from edges in space and compares no samples. That is a reading of the design, not legal advice.

On a stage with a dancer, at 1280 by 720 and with the floor as the mirror, 20 frames took 5.6 s instead of 5.3 s.

## Tests

`tests/mirror_test.cpp` has these:

- **A mirror equals a copy.** A box and a ball over a mirror have the same lines as with a flipped copy of both below
  an opening of the same shape: the box to 0.02 pixels with `clip`, all else to 0.1. With `rounding` up to 3 of 1000 places
  may be further off, as rays miss what is very short.
- A post in front of the mirror hides reflected lines. So does an object on the way to the mirror. One behind the
  mirror's plane does nothing.
- Nothing reaches over the border of a mirror, one with a hole or a bay included.
- A mirror seen from behind, a ninth mirror, and each limit of a material: both sides of it.
- An outline that is only in the mirror is as smooth as one in the picture.
- The two parts of the color: one over the other is the picture, bleeding ink included. Neither has the
  sheet, and a lens blurs both.
- Depth and ids at a reflected line, and picking. An SVG file with the lines in groups of their own.
- With `line:reflection:show` off again, the picture is the one from before.

By hand: 23 pictures of the test scenes and the corpus with the setting off are the same as before the change, to the byte. On
a stage with a dancer on a polished floor, the lines lie on the reflection of usdcc Render.

## In steps

Each can be reviewed and used without the next.

1. Mirrors by `primvars:line:mirror`, with settings, styles, both kinds of visibility and SVG files.
2. Mirrors by their materials, and the lines in mirrors as an AOV.
3. Depth of field, and `line:reflection:fresnel`, which needs the materials.

## Open questions

1. Should `line:reflection:show` be on by default once it has proved itself? The design says no: old stages would
   look different.
2. Should there be a choice of types, such as outlines only? Pencil+ has it, and a busy stage gets very full. Until
   then `line:reflection:style` can turn off whole objects, but not types.
3. Should picking a reflected line select the mirror, as designed, or the object?
