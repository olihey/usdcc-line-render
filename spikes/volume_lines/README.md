# Spike: smoke in contour lines and in engraved lines

Can lines alone show smoke, and do they hold when it moves? This tries the first two styles of
[the report on styles and control](../../reports/Painted%20volumes%20styles%20and%20control.md). It draws from the
renderer's own tone map with the renderer's own strokes, and next to what the renderer draws today.

![Frame 48: flat shapes as today, contour lines with relief, bands; engraved lines, the same with a sky, white on black](sheet.jpg)

From the upper left: flat shapes as the renderer has them today, contour lines with relief, contour lines as bands;
engraved lines, the same with a sky and crossed lines, and white lines cut out of a black block.

## Answer

- **Engraved lines work, and hold best.** They show the form better than three flat tones, and seen from afar they
  flicker less than half as much as today's flat shapes.
- **Contour lines with relief work too,** and look like nothing the renderer has. Their weak spot is one that no blur
  removes: loops open, close and join from one frame to the next.
- **A soft form in a sharp border is the best setting found.** It is as good for the look as for the calm.
- **Contour lines of the tone do not work.** They are noise. The lines have to follow the depth.

## How it works

1. **Smoke.** `plume.cpp` is a small simulation, since the puff of [painted_volumes](../painted_volumes/README.md) has no
   eddies. It writes one file for each frame, so smoke is made once and drawn often.
2. **Tone map.** `Smoke::look()` of the core, as it is. Nothing in the renderer was changed.
3. **Contour lines.** The mean depth is turned into a height in pixels, and `findBorders()` traces it every 15 pixels. A
   line is wide where it faces the light or away from it, pale on the lit side and dark on the other (Tanaka's way). It
   lies on one flat tone, which the renderer paints. Where it is steep the lines get thinner, so they do not run together.
4. **Engraved lines.** One set of parallel lines, or one spiral, fixed to the picture. The width is the tone. Lines move
   up where the smoke comes nearer, and are kept from crossing each other.

The variants called `calm` blur the light by 9 and the height by 18 pixels, instead of 2.2 and 7. The border stays at 2.2.

## Build and run

```bash
cmake -S spikes/volume_lines -B build-lines -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=$HOME/deps/usd-26.11
```

```bash
cmake --build build-lines --target volume_lines
```

Make the smoke once, which takes half a minute:

```bash
mkdir -p build-lines/smoke && ./build-lines/volume_lines build-lines/smoke --simulate --frames 72
```

```bash
./build-lines/volume_lines build-lines/still build-lines/smoke
```

```bash
./build-lines/volume_lines build-lines/frames build-lines/smoke --frames 72
```

A `.vdb` file in place of the folder with the smoke draws that. `--only engraved` draws the looks with that in their
name, and `--still --turn 20` moves the camera around smoke that stands.

## What came out

72 frames of 880 by 1040 pixels, smoke of 102 by 160 by 102 voxels that moves 1.4 voxels a frame on average. On an Apple
M5 Pro. The seconds are for one picture without the tone map, which takes 0.06 more.

| | Seconds | Change | Flash | Change from afar | Flash from afar | New lines |
|---|---|---|---|---|---|---|
| Outlines, as today | 0.058 | 8.2 | 3.3 | 1.21 | 0.201 | |
| Flat shapes, as today | 0.082 | 6.9 | 2.1 | 1.89 | 0.196 | |
| Contours with relief | 0.068 | 8.1 | 2.9 | 1.29 | 0.115 | 1.1 |
| The same, calm | 0.066 | 5.7 | 1.9 | 0.90 | 0.073 | 0.9 |
| Contours in ink | 0.004 | 11.2 | 4.1 | 1.42 | 0.176 | 1.1 |
| Contours as bands | 0.003 | 13.2 | 2.2 | 3.72 | 0.430 | 1.1 |
| Contours of the tone | 0.004 | 16.4 | 7.0 | 2.37 | 0.525 | 2.0 |
| Engraved | 0.012 | 10.4 | 1.7 | 1.31 | 0.089 | 0.5 |
| The same, calm | 0.012 | 6.8 | 0.7 | 1.01 | 0.044 | 0.3 |
| Engraved with a sky | 0.015 | 10.7 | 2.0 | 1.37 | 0.093 | |
| Engraved in white | 0.011 | 12.4 | 1.9 | 2.49 | 0.157 | 0.3 |
| Engraved as a spiral | 0.012 | 9.3 | 1.5 | 1.34 | 0.088 | |

- **Change** is how much a pixel of smoke differs from the frame before, and **flash** how much of that is taken back in
  the next frame. Both in percent of the way from black to white. **From afar** is the same after a blur of 8 pixels, where
  lines run together to a tone.
- **New lines** is the percentage of line that is more than 16 pixels from the same level, or the same line of the plate,
  in the frame before. It says nothing where one line covers everything, or most lines are not in the smoke.
- Pictures with strong contrast change more by these numbers. Compare a look with its calm twin first.

What the numbers and the pictures say:

- **Lines sweep over pixels when smoke moves,** so close up they change about as much as flat shapes or more. The tone
  they make is calmer, and that is what holds the picture together.
- **Softer forms cut the flash from afar by 36 % for contours and 51 % for engraving,** at no cost.
- **A camera that turns 20 degrees in 36 frames** around still smoke is no problem: engraving flashes by 0.005 from afar
  and relief by 0.008, flat shapes by 0.013.
- **Nearly all the time of the relief is the flat tone under it.** The lines take a few milliseconds.
- **Two real files** from OpenUSD's tests draw as well, up to 98 voxels long. Where their smoke is cut off by its box, the
  depth is a cliff and contour lines crowd there.

## What building it for real needs

- **The whole picture for a part of it.** Lines count from the corner of the image here, and bends are measured against a
  blur of 70 pixels. The renderer has to count from the picture's window, and look about 200 pixels beyond a tile.
- **A range of tones that is held,** like the strength. The spike takes it from the first frame. The cuts could give it.
- **Loops that join** are left as they are. Letting short loops grow in from nothing would soften it. Not tried.
- **Surfaces.** None hide the smoke here, and it hides no lines. The tone map knows about them already.

## What it does not show

I have looked at stills, at frames next to each other and at these numbers, not at the film as it plays. Media other than
ink, fire, thin smoke that never hides half of what is behind it, and pictures of other sizes were not tried.
