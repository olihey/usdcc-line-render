# Spike: a volume of smoke as a painted still

Can the renderer draw smoke so that it looks painted, with what it has: strokes, and the media that draw them? This
follows [the report on painted volumes](../../reports/Painted%20volumes.md), which found that the look of Arcane is a
few flat shapes with hard borders, and that of Puss in Boots: The Last Wish brush strokes that the smoke carries.

![The volume as it is, then outlines, flat shapes in ink, in gouache and in wet watercolor, and strokes in oil](sheet.jpg)

From the upper left: the volume as it is, outlines, flat shapes in ink; flat shapes in gouache, in watercolor laid wet
in wet, and strokes in oil.

## How it works

1. **A file.** `grid.cpp` writes a puff of smoke to an OpenVDB file, with `density` and `temperature`, and reads a
   file back through `HioOpenVDBGridsFromAsset`: the way a delegate would take, as Hydra hands it a path and a name
   and no voxels.
2. **A tone map.** `tone.cpp` sends one ray for each pixel through the volume, and adds up how much smoke is there,
   how lit it is and how hot. Light comes from the upper left, as for paint. Smoke is lit by how much smoke lies
   between it and the light, and by which way it gets thinner: the side of a billow that faces the light is lit, as
   the side of a solid would be.
3. **Tones.** `paint.cpp` blurs the map a little and cuts it into shapes: where there is smoke, where it is not in
   shadow, where it is in the light, and where it is hot. The cuts are chosen so that shadow and light each get
   their part of the picture, whatever the light does to this volume. `shapes.cpp` finds the borders of the shapes.
4. **Three ways to draw**, all as strokes that go through lines by hand and the rasterizer:
   - **Outlines:** the borders, as a brush pen draws them.
   - **Flat shapes:** each tone an area of paint, the darkest first. An area is strokes side by side, as a painter
     fills a shape: a thin one along its border, then wider ones further in, each along the one before it. In
     watercolor it goes from light to dark, and what is hot stays bare paper.
   - **Strokes carried by the smoke:** places in the volume that the camera sees, more where there is more smoke.
     Each is a stroke of a brush in oil, along the forms, in the tone of the picture at its place.

## Build and run

```bash
cmake -S spikes/painted_volumes -B build-volumes -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=$HOME/deps/usd-26.11
```

```bash
cmake --build build-volumes --target paint sequence
```

```bash
mkdir -p pictures && ./build-volumes/paint pictures
```

That makes `pictures/smoke.vdb` and draws it. With a file of your own:

```bash
./build-volumes/paint pictures cloud.vdb --palette smoke --width 1100 --height 800
```

| Name | Default | |
|---|---|---|
| `--grid`, `--heat` | `density`, `temperature` | The grids to read. Without `density` it is the first grid of numbers |
| `--palette` | `shimmer` | Or `smoke`, or `fire` |
| `--width`, `--height` | 880, 1040 | Of the pictures |
| `--thick` | 4 | How much smoke a ray through the body of the volume meets. At 4 it hides all but 2 % |
| `--smooth` | 2.2 | Pixels by which the tone map is blurred before it is cut |
| `--shadow`, `--light` | 0.36, 0.26 | The parts of the smoke that are in shadow and in the light |
| `--strokes` | 1800 | Places in the smoke for the strokes in oil |
| `--most` | 256 | A grid with more voxels along a side is read coarser |
| `--seed` | 1 | Another puff, and other places |
| `--no-form` | | Light that only counts the smoke on the way to it |

## What came out

On an Apple M5 Pro, for the puff of 118 by 203 by 126 voxels in a picture of 880 by 1040. The machine was busy with
other work, and a first run of this table was six to eight times slower than this one:

| | Strokes | Seconds |
|---|---|---|
| Reading the file | | 0.02 |
| Tone map, of which the light | | 0.06, 0.01 |
| Tones and their shapes | | 0.03 |
| Outlines | 44 | 0.02 |
| Flat shapes in ink | 175 | 0.01 |
| Flat shapes in gouache | 143 | 0.01 |
| Flat shapes in watercolor, one coat after the other | 121 | 0.19 |
| The same, wet in wet | 121 | 0.09 |
| Strokes in oil | 1819 | 0.06 |

- **It works with strokes alone.** No picture here has an area that the rasterizer filled. Of the 180986 pixels of
  smoke, strokes side by side leave none open. 6.7 % have another tone than the same shapes filled pixel by pixel
  (`0_filled.png`), and all but 38 of those are within 3 pixels of a border between two tones: a stroke along a
  border lies half beyond it. On the small real cloud 33 of 241172 pixels stay open; I have not looked where.
- **Shapes need light that sees form.** With light that only counts the smoke on the way to it (`--no-form`), the
  tones are a few large shapes: light on one side, shadow on the other. With the way the smoke gets thinner they
  follow its lobes.
- **The volume matters as much.** A first puff from noise alone gave tones like camouflage. Round lobes with
  smaller lobes on them give shapes one would draw. A small real cloud of 49 by 34 by 33 voxels from another
  project reads and draws, as three plain shapes.
- **Paint and watercolor take a brush's width from its style**, not from the points of a stroke, as ink does. The
  spike makes a style for each width. In the renderer a volume would need the same, or a width for each stroke.
- **The order of tones is the order of line types here.** The spike draws shadow as motion lines, the body as
  intersections, and so on, because that is what orders layers. Areas would need an order of their own.
- **Watercolor wet in wet** lets the tones run into each other, which suits smoke, and is the fastest of the two.
- **Strokes in oil are the least settled.** They read as paint, and keep the shapes because each takes the tone of
  the picture at its place. How long, how wide and how many is taste, and none of it is tuned.

## A sequence

![Frames 0, 24, 48 and 71 of the sequence, each with the volume and the ways to draw it](sequence.jpg)

`sequence` draws 72 frames of the same puff as it moves: it rises along its stem, new smoke comes at its foot, its
lobes roll outwards and its head thins away. Each frame is written to a file with `density`, `temperature` and
`vel`, and read from it. Three things are other than for a still:

- **One camera, one strength of the smoke and one pair of cuts for all frames.** A still chooses them for itself.
  Here they come from the frame in the middle, as one would set them by eye.
- **A drawing for every second frame**, as hand-drawn smoke has. `--on 1` draws every frame.
- **Tones from three frames**: half of the frame, a quarter of the one before and of the one after.

```bash
mkdir -p frames && ./build-volumes/sequence frames
```

```bash
ffmpeg -framerate 24 -i frames/sheet/%04d.png -pix_fmt yuv420p frames/sheet.mp4
```

It writes three rows of pictures: `sheet` with all ways, `shapes` with flat shapes cut for each frame by itself next
to those that are held, and `strokes` with strokes at new places, at places that stay and at places that move.
`--frames`, `--fps`, `--on`, `--rough`, `--size` for the voxels across the file and `--keep` for the files are its
own; the rest is as for `paint`.

### Flat shapes

How much of the smoke has another tone than in the drawing before, and how much has that tone for one drawing only
and the old one again in the next. The second is what the eye sees as a flicker.

| Percent of the smoke | Every frame: other | for one only | Every second frame: other | for one only |
|---|---|---|---|---|
| Cut for each picture by itself | 7.37 | 0.217 | 14.11 | 0.810 |
| Cut at the same tones | 7.31 | 0.203 | 14.01 | 0.777 |
| And tones from three frames | 6.94 | 0.105 | 13.49 | 0.595 |

The same with `--rough 0.1`, which changes how dense each voxel is by about a tenth and shifts the border of the
smoke by a few pixels, anew in every frame, as a simulation with too few steps might:

| Percent of the smoke | Every frame: other | for one only | Every second frame: other | for one only |
|---|---|---|---|---|
| Cut for each picture by itself | 22.88 | 9.670 | 25.36 | 8.541 |
| Cut at the same tones | 23.19 | 9.835 | 25.73 | 8.671 |
| And tones from three frames | 10.52 | 1.273 | 18.14 | 3.855 |

- **Smoke that moves smoothly needs nothing.** One pixel in 500 flickers, whichever way the tones are cut. A ray
  through the volume and a blur have already taken out what would.
- **Where the cuts are makes no difference to the flicker here.** Cut for each picture they wander slowly, from
  0.29 to 0.35 for the shadow. They are held all the same: a renderer draws one frame at a time and knows no others,
  and a tone should mean the same light in every frame.
- **Tones from three frames are for rough smoke.** They halve the flicker of smooth smoke and take that of rough
  smoke from 9.8 % to 1.3 %. They need the files of the frames before and after.
- **A drawing for every second frame is a look, not a cure.** More has changed by the next drawing, and more of it
  is there for one drawing only.

### Strokes

How much a pixel of the smoke changes from one drawing to the next, in percent of the way from black to white, on
the smooth smoke. Flat shapes in gouache of the same tones change by 4.0 %: less than that no strokes can.

| Strokes | Change of a pixel | Places in a drawing | New | Gone |
|---|---|---|---|---|
| At new places in every drawing | 10.6 % | 1777 | all | all |
| At places that stay where they are in the world | 7.6 % | 1346 | 7.8 % | 7.7 % |
| At places that the smoke carries, by `vel` | 8.1 % | 1812 | 7.8 % | 7.1 % |

- **Places that last help, and less than hoped.** They take away 38 to 45 % of what strokes add over flat shapes. A
  stroke that is there again turns by 10 to 12 degrees and one in ten gets another tone, because the lobes roll
  into the light and out of it.
- **A stroke needs its own brush.** The rasterizer numbers the brushes of strokes that have the same ids in the
  order in which they come. A stroke that comes earlier or later in the next drawing then has other hairs. With an
  id of its own for each place the change went from 8.6 % to 7.6 %.
- **These numbers do not say whether to carry the places.** A pixel changes as much when paint moves with the
  smoke as when smoke moves under paint that stays. That is for the eye, on the row `strokes`.
- **It needs what the frame before left.** The places of a drawing are those of the last one, so frames are drawn
  in order, or the places are kept in a file. Places in a `rest` grid, where a simulation writes one, would not
  need that. Not tried.
- **72 frames take about a minute and a half**, with 36 drawings in seven ways and 72 more in ink.

I have looked at frames next to each other and at these numbers, not at the pictures as they move.

## What it does not show

- **Smoke from a simulation.** The puff is made of balls that move. It has no eddies, and its `vel` is that of the
  ball a voxel belongs to. A real cache may flicker more or less than `--rough` does.
- **A camera that moves.** Places are thinned and filled by squares of the picture, which a move would shift.
- **Outlines over time.** They are drawn in every drawing; how their ends and their wobble hold is not measured.
- **A scene.** No surfaces hide the smoke, the smoke hides no lines, and no depth or ids are written.
- **Hydra.** There is no volume prim and no field prim: the file is opened by its path.
- **Files as they come.** Frustum grids are refused. A level set is read as smoke inside its surface. Only grids
  of one number a voxel are read, so `emission` as a color is not.
- **SVG.** The strokes would go there as they are; no file was written.
