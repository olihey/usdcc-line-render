# Paint on surfaces

A plan, after a trial. All of its [steps](#in-steps) are built, and the [README](../README.md#paint) says how to use them.

Strokes of a brush that fill a surface, in the color of its material and in the light: a picture that is painted and not drawn. Smoke
[has such strokes](../README.md#strokes-of-smoke), and [marks](marks-on-surfaces.md) have all that they need on a surface: a tone, places
that are fixed to the object, and the way that lines go around a form.

## What the trial showed

1. **Places.** Each stroke belongs to a dot of the [pattern](../src/core/dotPattern.h) that stippling uses. So it stays on its object, and where
   the camera gets closer others come in between.
2. **Three brushes**, each half as wide as the one before it. The widest covers all. The others are only where the tone changes below the brush or
   something ends, and a few more at random. That is how a painter works, and it leaves calm areas calm.
3. **The way of a stroke** is that of `npr:marks:along`: around the form, or where planes cut. Strokes along a limb are smoother, and look more
   like polished things.
4. **The color** is the one of the material in the light, with cool shadows and warm light, in 12 tones. Each stroke is a bit off in its tone and its hue.
5. **A flat ground** of four tones lies below, so nothing is open between strokes.
6. Oil paint with its hairs and its relief works as it is. Without relief it looks like gouache. Lines go over it as over any area.

When the camera turned by one degree with a fixed light, this many strokes stayed, and this many of those changed their tone by one of 12 steps:

| Brush | Strokes | Stayed | Changed |
|---|---|---|---|
| Wide | 1,256 | 97.6 % | 1.7 % |
| Middle | 3,839 | 95.8 % | 2.3 % |
| Small | 9,588 | 94.5 % | 4.4 % |

Fewer than one in 200 changed by more than one step. At an angle of 24 degrees all shapes still looked the same.

It took 1.5 to 3.3 s for nine shapes at 1100 by 1100, and 2.6 to 9.2 s for a scene of 283 meshes at 1600 by 588, on a busy computer. Nothing was
done for the time yet.

## What is missing

- **The grain of the paper** begins at the corner of each picture, for all media. So a tile of a picture has other paint than the whole.

## How to ask for it

| Attribute | Default | |
|---|---|---|
| `npr:marks` | | `paint` |
| `npr:marks:spacing` | 9 | How wide the smallest brush is, in pixels at the reference height |
| `npr:marks:style` | | The paint: its medium with the numbers of that. A color that it says takes the place of that of the material |
| `npr:marks:along` | `planes` | As for lines. `across` is new, for strokes along a limb |
| `npr:marks:detail` | 0.5 | How much the small brushes do: from 0, where there is only the wide one, to 1 |
| `npr:marks:material` | 1 | How much of the material's color there is. For other marks the default is 0.5 |
| `npr:marks:colors` | | Colors from shadow to light in place of those of the material, as smoke has them |

## In steps

Each is a pull request that can be used by itself.

1. **Colors**, done. Materials say their color and not only how bright they are, and a stroke can have a color of its own. In the trial each
   color was a style, 3,000 of them in the large scene.
2. **Strokes**, done. `npr:marks = "paint"` with the three brushes, the ground below, and oil without and with relief. Tones are
   continuous, and a pixel has the id of the surface that is seen there, not of the stroke that gets over its border.
3. **Calm in motion**, done. Strokes grow from a dab and shrink again, and their ends move bit by bit. Those of one brush lie over each other by
   chance and not light over dark, as that changed all the time. Tones are continuous, so none has to be held. While a mesh bends half as many
   places change their color as before, and a fifth to a third fewer as the camera or the light moves.
4. **Textures in full**, done. A stroke has the color of the texture where it begins, mixed from half the width of its brush. It ends where
   that changes much, and small brushes come there as they do where the tone changes. The ground has up to eight colors of each texture, and
   at each place the one that there is most of. The one most like the mixed color would put a third color between any two.
5. **Borders and time**, done. The smallest brush goes along the border of an object, as far from it as it begins. Strokes that were all pulled to one
   line moved with the outline and not with the object, which changed a third more as the camera turned. The tone is found on every fourth
   pixel, and on every second one where it is not even. The ground below strokes is found on every second pixel. That takes a quarter less work for
   a few plain textures, and 40 % less for noisy ones. A preview looks for paint on every second pixel and takes a third less again.
6. **Looks**, done. [styles/painting.usda](../styles/painting.usda) has oil, gouache, a poster of four colors, and flat tones below a pen. The
   poster has its colors from `npr:marks:colors`.
7. **Rough while it moves**, done. In a viewport a picture of paint took longer than a step of the camera, so the objects lagged behind the
   grid. Now a rough one comes first, with half as many pixels along each side and the two wider brushes, and the whole one is given up as soon as
   the camera goes on. With the widest brush alone, a face lost its eyes; all three take half as much time again as two.

Watercolor has the flat tones alone: where its strokes lie over each other they would get darker, so it needs washes for each tone as smoke has
them.
