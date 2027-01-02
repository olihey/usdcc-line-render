# Spike: long hair as lines, two ways

The renderer draws a few of a groom's [strands](../../README.md#strands), chosen by how the skin faces where they start. That
suits fur. Long hair hangs far away from its skin: a few whole strands from the crown say nothing about its form. How can
it be drawn, and which way is the better one?

1. **From the strands.** Lines are found in a picture of all strands.
2. **From locks.** Strands are put together to locks, and each lock gets a surface, which has lines as any mesh has.

It was tried on a dancer with 11,652 strands that move by a simulation, 60 frames from the front and 21 from the side, next
to the same hair as meshes that an artist made. Those pictures are not ours to publish. The ones here are of a bust with
9,000 strands that `make_hair.py` makes, 60 frames in which the head turns.

![A bust with long hair, two frames drawn from the strands and the same two drawn from locks](sheet.jpg)

## How it works

1. **From the strands.**
   - All strands go into a picture of the nearest one at each pixel, as the coat of fur does.
   - The border of the hair is the level line of how much hair there is around a pixel. It is left out where the body is
     before the hair.
   - A piece of a strand is the edge of a lock if the hair beside it is much deeper.
   - Then pieces of strands are drawn along the flow, close together where the hair is dark and none where it shines. Strands
     come in an order of their own, and a piece is left out where there is a line already.
   - Hair hides the lines of the body behind it.
2. **From locks.**
   - Strands that are close together all along their way are one lock (k-means, 90 locks). This is done once, for one frame.
   - In every frame a lock is a tube around the middle of its strands, as wide and as flat as they are spread, with a point at
     its end.
   - The tubes are meshes of the scene, so they have outlines, and hide each other and the body.
   - Lines along the flow are at fixed places on the tubes, and drawn where the hair is dark.
   - Near the scalp the tubes have no outlines, as all of them start there. The border of the first way fills that in.

## What it shows

How much of the ink on the hair is gone in the next frame, where the strand below it is still seen, and the time for a
picture 1080 high:

| | Dancer, front | Dancer, side | Bust | Time |
|---|---|---|---|---|
| From the strands | 10 to 18 % | 25 % | 9 to 12 % | 0.3 s |
| The same, with the lines of the frame before drawn first | 7 to 15 % | 22 % | 7 to 9 % | 0.3 s |
| From locks | 4 to 7 % | 5 % | 3 % | 0.2 s |
| From locks, with the border | 4 to 7 % | 5 % | 3 % | 0.4 s |

- **Lines alone: locks are the better way.** They look close to the hair meshes, near and far, and are two to four times as steady.
- **Over a rendered picture: the strands are the better way.** Laid over the dancer as usdcc Render draws her, the lines lie on
  the strands that are seen there, and the picture has the form of the hair already. Locks are too many lines on the
  fringe, and the tubes do not end where the hair does, so there are lines beside the tips. Both sit better in a dark tone
  of the hair than in black.
- **The strands alone give an outline and a soft flow.** Close up that is a look of its own. From further away locks are
  narrower than the coat can tell apart, and the hair becomes a blob.
- **The border belongs to both.** It closes the outline at the crown, where the tubes have none.
- **Locks have to be found in a better way.** With 90 the long hair is right, but two strands of the fringe are one blunt
  sausage over the nose, where the first way shows both. With 45 there are more of those, and with 160 the long hair is too
  dense. Short hair needs smaller locks than long hair: the distance should count against the length of the strands.
- **That was tried, and is not done.** A new lock starts at the strand that is farthest from all others against its own
  length, until none is farther than 0.09. That gives 76 locks by itself, and the fringe has its strands. But from the side 12 to
  14 % of the ink then goes from one frame to the next. The code here still has the 90 locks.
- **Why, was found later.** The farthest strands are those that stray. Half of the 81 locks had fewer than 54 strands, and one had 933:
  a few wide locks flap. With locks that start at a strand by chance, more often where much hair is far from its lock, and a distance
  that goes half by the strand's own length and half by that of all, 4.7 to 5.1 % goes from the side and 4.0 to 4.9 % from the front,
  with some 105 locks. The renderer's [`npr:strands = "locks"`](../../README.md#locks) finds them like that.

## What it leaves out

- Locks that split or join. They are found in one frame, and a lock that the wind tears apart becomes a wide tube.
- Fewer locks for hair that is far away. From the side 90 are a little dense.
- Good ends: a lock whose strands end far from each other is blunt, and the border adds a scrap of line beside some tips.
- Curly hair, braids, and hair that is short at one place and long at another.
- The time of the whole renderer. The times here are of this program, for one run with others beside it.
- How steady the hair meshes are: they do not follow the simulated strands, so the same measure does not fit them.

## Build and run

The stage needs the meshes of the body in the world, one `BasisCurves` prim, and a camera `/Camera`. Meshes below a prim
`HairMesh` are only drawn to compare with.

```bash
cmake -S spikes/hair -B build-hair -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=$HOME/deps/usd-26.11
```

```bash
cmake --build build-hair --target hair
```

The bust needs OpenUSD's Python and numpy:

```bash
PYTHONPATH=$HOME/deps/usd-26.11/lib/python3.13/site-packages uv run --no-project --python 3.13 --with numpy python spikes/hair/make_hair.py bust.usdc
```

```bash
mkdir -p pictures && ./build-hair/hair bust.usdc pictures --first 1 --last 20
```
