# Cut paper

A plan. All of its [steps](#in-steps) are built, and the [README](../README.md#cut-paper) says how to use them.

Each object, and each tone of its light, is a sheet of colored paper. Sheets lie on each other, the nearest on top, and each throws a shadow on
those below. Smoke [has such sheets](../README.md#layers-facets-and-mist), and [paint](paint-on-surfaces.md) finds the light and the colors that they need.

## How it is to work

1. **A piece** is what is seen of one object in one color of its material. Of a texture there are up to eight colors, as in the ground of paint. Specks of
   a color go to the color around them.
2. **The pile.** Where two objects meet in the picture, the nearer one lies over the other. All of those places are counted for each pair, and the order is
   the one that suits most of them. So an object is over or under another one as a whole, also where they cut through each other.
3. **Each piece goes on below those over it**, as paper does that is glued. So its border can be cut more simply than the object's, and nothing is open.
4. **Scissors** cut nothing smaller than `npr:marks:spacing`. Borders are smoothed by it, but what is thin as a whole stays.
5. **Tones** are sheets on the piece, from the whole of it in the shadow to the smallest in the light, as layers of smoke are.
6. **Shadows** fall to the lower right, as those of smoke do. A sheet of light throws one on its own piece only. Below the lowest one it falls on
   whatever the picture is laid on.
7. **The cut** shows the white core of the paper on the side of the light, and the edges bend up a little.

No stroke is needed for any of that. Sheets are fields of distances to their borders, and the picture is made from those, under all lines.

## How to ask for it

| Attribute | Default | |
|---|---|---|
| `npr:marks` | | `paper` |
| `npr:marks:spacing` | 9 | The smallest thing that the scissors cut, in pixels at the reference height |
| `npr:marks:sheets` | 3 | How many tones there are, and so how many sheets of each piece, from 1 to 8 |
| `npr:marks:colors` | | Colors from shadow to light in place of those of the material. There are as many sheets as colors |
| `npr:marks:shadow` | 6 | How far a shadow falls, in pixels at the reference height. 0 for none |
| `npr:marks:curl` | 0.3 | How much the edges bend up, from 0 to 1 |
| `npr:marks:material` | 1 | How much of the material's color there is |

## In steps

1. **Sheets**, done: pieces, the pile, tones and shadows. A part of an object that is seen by itself is a sheet, too, or a wood that is one mesh would be one.
   The light is smoothed by a guided filter: blurred, the sharp edge of a shadow got a narrow sheet of a middle tone along it.
2. **Paper**, done: its grain, which goes with the object, the cut edge, and edges that bend up. What is small lies flat, as the shadows of a thousand
   flowers were a black field.
3. **Files**, done: sheets as filled shapes in an SVG file, and `npr:svg:cuts` for a file with nothing but the cuts.
4. **Motion and time**, done. While the camera turned by half a degree for each picture with a fixed light, 0.9 % of the pixels changed from one to the next, against
   3 % with paint, and 0.02 % came and went at once, against 0.3 %. On an M-series Mac with 18 cores a still life
   of 1100 pixels took 0.29 s as a first picture, and 0.47 s with paint. A forest of 1600 pixels took 0.98 s against 1.09 s with a spacing of 5, but 1.18 s against
   0.87 s with one of 14: large brushes are faster, and large scissors are not. Without marks it took 0.33 s. A viewport shows a rough picture first, as for paint. Its
   pieces are found on a quarter of the pixels, so their borders are smoothed more, or they would have steps.
5. **Looks**, done: [styles/paper.usda](../styles/paper.usda) has three, and the panel in usdcc has the numbers.

## What is missing

- **Arms before a body** are on one sheet with it if the two are joined where that is seen. A slit along the arm would throw a shadow, as a knife makes one.
- **Tiles** of a picture each find their own pile.
