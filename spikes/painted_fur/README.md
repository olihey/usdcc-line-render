# Spike: fur as paint

The splash picture of Blender 5.3 shows two animals with dense fur that looks painted. Its fur is no strands: it is
some 16,000 flat cards on the raccoon, each about twice as long as wide, that lie along the skin as shingles do. A
card has the one color that the skin's texture has where the card starts, and the light of the skin there. The smooth
skin below carries nearly all of the color and the light. The cards break the outline, and make the borders of the
markings and of the shadows ragged.

Can the renderer draw such fur with what it has: tufts on a skin, which need no groom, and paint on surfaces, which
has the colors of the materials? Nothing is rendered below it.

It can, and the renderer has it since: `npr:fur = "paint"`, see [its README](../../README.md#painted-fur). This program
draws with that now.

![The skin painted, the fur on it, the fur alone; closer, farther away, and from behind](sheet.jpg)

Upper row: the skin as paint on surfaces draws it, then 2,308 strokes of fur on it, then the fur without the skin.
Lower row: closer with 2,382 strokes, farther away with 1,196, and from behind with 2,018.

## How it works

1. **Places as for tufts.** Paint is a third kind of fur, next to none and tufts. The
   places where strokes start are those of tufts: on grids along the skin as it is at rest, each with a number of
   its own, so that the same ones are drawn in the next picture.
2. **As many as cover the skin.** Tufts are drawn at the rim and in the shadow. Paint is drawn everywhere, so many
   that 2.5 strokes lie over each place of the skin, whatever their size: strokes that are larger in the picture are
   fewer. A stroke is at least 16 pixels long, so an animal that is far away has fewer and larger ones. Where the skin
   turns away from the camera there are fewer, and some on the far side close to the outline, whose tips stand out
   over it.
3. **A leaf.** A stroke starts off the skin and bends to the combed direction, as a tuft does. It is 0.42 times as
   wide as long, gets wide at once, and narrow towards its tip.
4. **The color of the skin where it starts,** from the material or its texture, in the light there: the one light
   of paint on surfaces, a ray for the shadow, and eight rays for how open the place is. Shadows are cool and light
   is warm, as for paint on surfaces. No two strokes are mixed quite alike, and one in ten is lighter.
5. **The farthest piece first.** Strokes of paint lie over each other in the order in which they are drawn. So each
   stroke is cut into three pieces, and all pieces are drawn from the farthest to the nearest. That is what the
   depth of each pixel does for the cards: a tip that stands off the skin lies over the start of the next stroke,
   and the head lies over the body.
6. **The skin is painted below,** with paint on surfaces in the same flat paint, and shows wherever the fur does not
   cover it.

The animal is the one of [the spike with fur as lines](../fur), with a coat: a texture with a light belly and face, a
dark mask, dark ears and rings on the tail.

## What it shows

- **It reads as painted fur with about 2,300 strokes,** on a skin of about 2,100. The Blender scene has seven times
  as many cards on its raccoon, in a picture of 2000 pixels.
- **The markings hold.** Each stroke has one color, so a border between two colors is a row of tips, as in the
  reference.
- **The order matters, and the pieces a little more.** Laid by chance, a stroke hides the tips of those it should
  lie under, and the snout and the body run into the head. With the farthest stroke first that is gone. With the
  farthest piece first more tips show, and the rows are tidier:

  ![The head with strokes laid by chance, the farthest stroke first, and the farthest piece first](order.jpg)

  The order was a switch of the core while this was tried. It is none any more: the renderer lays the farthest
  piece first, and this program cannot make that picture again.
- **The order costs no steadiness.** With the camera 2 degrees further around the animal the picture changed by
  0.0095 of black against white in each of the three orders, and by 0.0074 with the skin alone. By 0.25 degrees it
  changed by 0.0017, less than the skin alone did with 0.0020.
- **Strokes stay.** 98.7 % of them are the same 2 degrees further, and 99.9 % a quarter of a degree further. A
  stroke that is only just wanted is small: those that go are 22 % as long as the others, and 8 %.
- **The size is a choice of the picture, not of the groom.** Closer, the strokes are as large as the fur is long.
  Farther away they stay 16 pixels long and get fewer, and the animal is still fur.
- **Long fur on a thin part is a few feathers.** The tail of this animal has fur of 0.42 for lines, and is 0.2 thick
  where it starts and 0.07 at its tip. Here its fur is cut to 0.24, and a stroke is at most 0.09 wide.
- **The skin below is needed.** The fur alone leaves holes, with 2.5 strokes over each place.
- **Finding the strokes is fast:** 0.018 s for the 2,308, with their colors and their light, and 0.011 s if only
  the middle of a stroke is asked whether it is hidden (`--overlap 1`). A picture took 0.06 s with the skin alone and
  0.08 s with the fur on it, 0.18 s closer and 0.04 s farther away. These are the fastest of seven on a Mac with 18
  cores. While it was busy with other work the same pictures took two to four times as long.

## What it leaves out

- The lights of the scene, and light that comes back from the ground. The light is that of paint on surfaces.
- Ragged borders. The cards of the reference are frayed at their sides by a noise, and fade in where they start.
  These strokes have clean borders.
- What is in front of a wide stroke. Whether a stroke is hidden is asked along its middle, so it can lie half its
  width over something that is in front of it. The eyes of this animal are under the fur of the mask.
- A brush with a grain. The three pieces of a stroke are three strokes for the brush, so paint that runs out or
  stands up shows the cuts: with `--relief 0.8` the fur looks like scales. The paint here is flat.
- Fur that moves, and a skin that bends. The places are on the skin at rest and should go with it. It is not tried.
- Real animals. The hair examples have grooms and no combed skins.

## Build and run

```bash
cmake -S spikes/painted_fur -B build-painted-fur -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=$HOME/deps/usd-26.11
```

```bash
cmake --build build-painted-fur --target painted_fur
```

```bash
mkdir -p pictures && ./build-painted-fur/painted_fur pictures
```

| Name | Default | |
|---|---|---|
| `--width`, `--height` | 1200, 900 | Of the pictures |
| `--cover` | 2.5 | `npr:fur:cover`: how many strokes lie over a place of the skin |
| `--wide` | 0.42 | `npr:fur:width`: how wide a stroke is, as a part of its length |
| `--widest` | 0.09 | `npr:fur:widest`: how wide a stroke is at most, in the unit of the scene. 0: any |
| `--variety` | 1 | `npr:fur:variety`: how much one stroke differs from the next in its color and tone. 0: not at all |
| `--shade` | 1 | `npr:fur:shade`: how dark the shadow is that something throws on the fur |
| `--soft` | 1 | `npr:fur:shade:soft`: how soft the border of such a shadow is. 0: a stroke is in it or not |
| `--overlap` | 0.3 | `npr:fur:overlap`: how much of half its width a stroke may lie over something else in front of it |
| `--longer` | 1 | How many times as long the fur is |
| `--longest` | 0.24 | How long the fur is at most |
| `--lift` | as the skins say | How far the fur stands off the skin, from 0 to 1 |
| `--bristles` | 0.12 | How uneven the hairs of the brush are |
| `--relief` | 0 | How high the paint of the fur stands |
| `--stage` | | A file for the animal as a stage with `npr:fur = "paint"`, and its coat as `coat.png` beside it. No pictures then |
