# Spike: fur as lines, two ways

The renderer draws no curves, so a groom is not in the picture, and a skin with fur looks like a bare mesh. Can fur be
drawn with what the renderer has, strokes in ink, and which way is the better one?

1. **Strands as strokes.** The groom's own curves, of which a few are drawn.
2. **Tufts on the skin.** No groom: a direction and a length of the fur at each point of the skin, and strokes that
   are made up from them where they are wanted.

![All strands, a few of them, and those with the coat hiding what is behind it; the meshes as they are drawn today, tufts at the rim, and tufts at the rim and in the shadow](sheet.jpg)

Upper row, the strands: all 30,000, then the chosen ones in 2,993 strokes, then in 3,459 with the coat hiding what
is behind it. Lower row, the skin: as the renderer draws it today, then 1,417 tufts at the rim, then 3,071 at the rim
and in the shadow.

## How it works

1. **A test groom.** `groom.cpp` makes a small animal: a body, a head with a snout and ears, and a thin tail with long
   fur, and bare eyes and a nose. Every skin is combed: its points have a direction along the surface and a length.
   Strands grow from places all over the skins, hang a little, and lean towards every tenth one, so that they stand
   in wisps. All of it goes to a stage and is read back: meshes with the primvars `furDirection`, `furLength` and
   `furLift`, and one `BasisCurves` prim with a width at each point.
2. **The skins are a scene of the core.** They hide what is behind them, and those without fur have their lines,
   found as the renderer finds them. The skins with fur show no lines of their own once fur is drawn.
3. **Which strokes are drawn** is the same question both ways. A place gets a stroke more often where the skin turns
   away from the camera and where it is dark, so that the strokes are about 6 pixels apart there and hardly any are
   in the light. Every place has a number of its own, and is drawn if that is below the part that is wanted there.
   So the same places are drawn in the next picture, and the count does not go by how many strands a groom has.
4. **Strands** are tested place by place: the skins hide them, and so does the coat. The coat is how far away the
   fur is at each pixel, from all strands and not only those that are drawn. A place on a strand is hidden if it is
   further behind the coat than 0.8 times the strand's length. Which way the skin faces where a strand starts comes
   from a ray back along its first piece: the groom says nothing about its skin.
5. **Tufts** are made up at a place: they start off the skin as `furLift` says, bend to the combed direction and hang.
   They are as long as the fur, but at least 9 pixels, and as wide as a pen.

## What it shows

- **Both ways read as fur with about 3,000 strokes.** Ten times the strands give the same count: 2,958 strokes from
  300,000 strands.
- **Strands carry the groom.** Wisps, and a tail that hangs, are in the picture because they are in the curves. The
  tufts are tidy and stiff, most of all on the tail.
- **Strands need the coat.** Without it the far side of the tail shows between the near strands. With it the rim got
  pale, as what made it dark was behind the coat, and it took 2.5 times as many strokes there to get it back.
- **Widths have to be in pixels.** With the widths of the groom alone the chosen strands nearly vanish in a small
  picture. Here a strand is at least 1.6 pixels wide where it starts. Tufts are in pixels from the start.
- **Tufts need no groom**, only two primvars on the skin, and no coat: the skin hides enough.
- **Both go by the area of the skin.** The tail has a thin skin and long fur, so it gets few strokes, and in a small
  picture too few:

  ![The same six pictures at a third of the size](small.jpg)

- **The choice holds while the camera turns.** Two degrees further around the animal, 96 % of the chosen strands are
  the same, and 95 % of the tufts. The rest come and go at once: nothing lets them grow or fade.
- **It is fast.** Choosing among 300,000 strands took 0.07 s and their coat 0.10 s. A picture of about 3,000 strokes
  took 0.01 to 0.14 s over the runs here, and one of all 300,000 strands 0.54 s.
- **Every strand found its skin** by the ray: none of 30,000 was lost.

## What it leaves out

- Fur that moves. Only the camera turns here, and the groom stands still.
- Color. All strokes are ink: a coat with markings would give its strokes their colors.
- Hair cards, and long hair with no skin under it at all.
- Curves other than straight pieces, and strands without widths.
- SVG files. The coat is a picture of the size that is drawn.
- A real groom. This one is made to be easy: its strands start on the skin, and leave it steeply enough for the ray.

## Build and run

```bash
cmake -S spikes/fur -B build-fur -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=$HOME/deps/usd-26.11
```

```bash
cmake --build build-fur --target fur
```

```bash
mkdir -p pictures && ./build-fur/fur pictures
```

That makes `pictures/animal.usda` and draws it. With a stage of your own, which needs meshes, and for the upper row
a `BasisCurves` prim, and for the lower row the primvars on the meshes:

```bash
./build-fur/fur pictures groom.usda
```

| Name | Default | |
|---|---|---|
| `--strands` | 30000 | Strands of the animal, and places on the skin for tufts |
| `--seed` | 1 | Another animal's fur |
| `--width`, `--height` | 1200, 900 | Of the pictures |
| `--spacing` | 6 | Pixels from one stroke to the next where all are wanted |
| `--deep` | 0.8 | How far behind the coat a strand still shows, as a part of its length |
| `--radius` | 1 | Pixels around a strand that count as coat |
| `--rim` | 2.5 | How many times more strokes the rim gets under the coat |
| `--hair` | 1.6 | The least width of a strand where it starts, in pixels |
| `--least` | 9 | The least length of a tuft, in pixels |
| `--pen` | 2.6 | The width of a tuft where it starts, in pixels |
| `--away` | 1 | How many times further away the camera is |
| `--full` | | The sheet at the size of the pictures, not at half of it |
