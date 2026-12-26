# Spike: a pencil on paper grain

Does a pencil look right if a line is nothing but a contact between a lead and a rough sheet? No texture lies over
the line, and nothing remembers what the paper already holds. This is phase 0 of
[the report on artistic strokes](../../reports/Artistic%20stroke%20rendering%20methods.md).

## How it works

The paper is a height field with a size in millimetres. The pressure says which part of it the lead touches, and a
place gets darker the deeper the lead reaches there. Bumps finer than a pixel are not drawn but averaged by a
formula, so a line has the same tone at every resolution. The path, the tapers and the changing pressure come from
the hand that the renderer already has (`src/core/hand.h`): where that makes a line thinner, the lead presses less.

The grain sticks either to the sheet or to the lines. For the lines it is a noise in the space of each object.

The renderer has this pencil now (`src/core/pencil.h`, and "Pencil" in the [README](../../README.md)). What is left
here draws a test card with it, and measures a scan of real strokes to find better values.

## Build and run

```bash
cmake -S spikes/pencil -B build-pencil -G Ninja -DCMAKE_PREFIX_PATH=$HOME/deps/usd-26.11
```

```bash
cmake --build build-pencil
```

`card draw` draws the test card, and `measure` finds these values in a scan. The paper is in millimetres here:
`line:grain:size` is `grain` times the pixels per millimetre.

| Name | Default | |
|---|---|---|
| `ppmm` | 8 | Pixels per millimetre of paper, for `card` |
| `grain` | 0.22 | Size of the largest bumps, in mm |
| `fine` | 0.65 | Strength of each finer layer, as a part of the one before |
| `touch` | 0.6 | The part of the paper that is touched, in the middle of a line |
| `darkness` | 0.88 | The most for one stroke |
| `load` | 2.2 | How fast a place gets dark |
| `soft` | 0.35 | How gradually the contact begins |
| `round` | 2.5 | How the pressure falls to the sides |
| `seed` | 0 | Another sheet |

## What came out

These are numbers of the prototype, before the pencil went into the renderer.

- **Tone.** The same at 2, 6, 16 and 48 pixels per mm, to 0.005.
- **Width.** How strong the grain is in the middle of a line of 0.5 mm, as its deviation over the mean: 0.23 at 3
  pixels, 0.56 at 5, 0.76 at 8 and 0.90 at 24. At 3 pixels the line is mostly grey, and the hand makes the look.
- **Motion.** How alike the grain is from one frame to the next, seen from a line that drifts and turns:

  | Width in pixels | On the paper | On the line |
  |---|---|---|
  | 3 | -0.02 | 0.77 |
  | 8 | 0.13 | 0.98 |
  | 24 | 0.58 | 1.00 |

  On a turntable grain on the lines stays with straight edges, and changes slowly on the outlines of round shapes.
  But then all of it moves: from frame to frame pixels change by 0.70 of the ink, against 0.30 with grain on the paper
  (lines of 8 and 10 pixels). Which of the two is calmer to look at is for an eye to say.
- **Time** for a picture of 1400 x 1400: the kitchen takes 268 ms with grain on the paper and 280 ms with grain on the
  lines, and 250 ms with the same strokes in flat ink. The brick house takes 20, 25 and 17 ms.
- **Measuring**, tested on drawn cards with known values: `grain`, `fine` and `darkness` come back within about 15%.
  After a bad scan (crooked, uneven light, noise, JPEG) all strokes are still found, and `grain` and `darkness` are still
  that close. `soft` and `load` partly make up for each other and are not reliable, and `soft` takes in the blur of the
  scanner.

## Still open

- **Whether it looks like graphite.** That needs a scan of real strokes. `measure` then writes pairs of a real and a
  drawn stroke in a random order, to be judged blind.
- Whether a tile cut from the scan looks better than this. It is not built.
- SVG: a file has a line's mean tone and no grain.
- No smudging, no wear of the lead, no grain that depends on the direction of a stroke.

## The card to draw

With one pencil on the paper it is usually used on, freehand:

1. Eight lines of about 8 cm below each other, 1 cm apart, from as light as possible to as heavy as possible.
2. Below them a few short quick lines, a square, a circle and some crossed hatching.
3. If there is time, the same with a second, softer pencil on another sheet.

Scan it at 600 dots per inch or more, with every correction, sharpening and "text" mode off, as PNG or as JPEG of the
best quality. Only the long lines are measured. The rest is to compare by eye.

```bash
build-pencil/measure scan.png 600 pairs.png
```
