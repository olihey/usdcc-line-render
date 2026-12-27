# Spike: speed lines along the way of what moves

Can the renderer draw the speed lines of comics and manga behind what moves, if all it knows is where everything
is at the frame and at some times before it? Yes, for objects that keep their shape and for posed characters.
The lines are strokes like any other, so they are hidden by what is before them and go into an SVG file.

The renderer has since got this itself: motion lines and multiples, without the smear. See
[Motion](../../README.md#motion) for how it is set there. Some names differ from the ones here: `line:motion:copies`
is `line:motion:count`, the option `gap` is `line:motion:spacing`, and there is no `smear` and no
`line:motion:lead`. The stage in this folder keeps the names of the spike.

## How it works

`speedlines` reads a stage at the frame and at each step before it, as far back as a line reaches, and finds the
lines of the frame with the renderer's own stages. Then, for each object that moves:

1. **Where a point was.** An object that keeps its shape has its place at each of the times, and a mesh that
   changes its shape has its points there. A point of one of its lines moves as the nearest place on its faces
   does. Its way is a smooth curve through the places it had at those times.
2. **The rear outline.** A piece of a line is rear if, a few pixels back along that way, the camera sees nothing
   of the object and nothing before it. Pieces that run along the motion are neither rear nor front. Where the
   camera sees an object is drawn into a mask once, a pixel fine.
3. **Seeds.** Lines start along the rear outline, with gaps that count across the motion. Gaps, bundles, lengths
   and widths are uneven, with the controls that Clip Studio Paint has for its stream lines.
4. **A line.** From its seed back along the way, as long as the object was fast: nothing at the threshold. It
   swells in and runs out to a point. Where something hides it, it stops and goes on behind.
5. **The outline.** With `replace` the rear pieces of the outline are left out, and the lines stand for them.
6. **A figure.** With `whole` the meshes below one skeleton's root are one body: an arm before the chest has no
   rear outline there, and a line ends where it would run over the figure.

## Motion as a setting

What moves is drawn in one of four ways, and `line:motion` says which: `none`, `lines`, `smear` or `multiples`.

- **On the render settings**, for the whole picture, with the numbers beside it: `line:motion:length`,
  `line:motion:subframes` and the others of the table below. They are read at the frame, so a key turns motion
  off for some frames, or makes the lines longer for a hit.
- **On a prim**, for it and what is below it: `token line:motion = "smear"` on a hand, `"none"` on a flag.
- **A smear** is no line: the body itself is drawn long. Each of its points that faces back along its way lags
  behind on that way, by up to `length` frames, and each that faces forward runs ahead by up to `lead` frames, on
  the way the body takes after the frame. The lines are found on that shape. The cage of a subdivided mesh is
  smeared, so the shape stays smooth.
- **Multiples** are the body again where it was: `copies` of it, back to `length` frames before, each fainter
  than the one after it. Of a copy only the outline is drawn, in the body's style for outlines with less opacity,
  and only of the faces that are faster than `threshold`, since the rest would lie on the body itself. Copies
  are see-through: they hide nothing, not each other either, so they can lie over a picture of the surfaces that
  has none of them. What is before a copy hides it, and so does the copy itself, and the body it belongs to is
  drawn over it: with a skeleton, the whole figure. So the lines are found once without the copies, and once
  more for the copies of each time.
- **Chosen prims.** On the concert only the skin and the sleeves are smeared or drawn again, and the mouth, the
  hair and the clothes stay as they are.
- **Chosen joints.** `token[] line:motion:joints` on a prim names joints of a skeleton, for it and what is below
  it. Then a smear and multiples are of what follows those joints or joints below them, and of nothing else:
  each point as much as its mesh's skin weights say, read from `primvars:skel:jointIndices` and
  `primvars:skel:jointWeights`. What follows one named joint is one part.
  - A part is smeared as one piece. It has one way, the mean of its points', and each point lags by where it
    lies along that way: the rear end fully, the front end not at all, or it runs ahead. A point that follows the
    joint half goes half as far, so the part stays on what it grows from.
  - A part is drawn again as a whole, if it is faster than the threshold as a whole: all faces whose points
    follow the joint more than half. So a copy ends at the joint.

## The style of the lines

Motion lines are a type of line as outlines and creases are. `line:motion:style` on a prim names a line style for
them, and what that leaves out comes from the prim's `line:style` and then from the settings: so they have the
color, width, opacity, dashes and hand of any line, and go through `drawByHand()` and `cutDashes()` with the
rest. A style that does not show turns them off. Along its length a line keeps its own swell and point, and the
style's width is the one where it starts, times `weight`.

Here the type is put on with a second binding for each body, whose style for every type is the motion style. In
the renderer it would be one more `LineType`, which brings `line:motion:width`, `:color` and the others on the
render settings and a group of its own in an SVG file.

Of a stage it reads meshes, cubes and spheres, skeletons and blend shapes, subdivision, face subsets, the crease
angle, and of the line styles their width, color, opacity, dashes, whether they show and what a hand does. Skeletons pose their meshes
with `UsdSkelBakeSkinning`, for the times that are read only and into the session's layer.

## Build and run

```bash
cmake -S spikes/speed_lines -B build-speed -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=$HOME/deps/usd-26.11
```

```bash
cmake --build build-speed --target speedlines
```

```bash
build-speed/speedlines spikes/speed_lines/test_stage.usda 12 speed.png replace=1 look=pen gap=5 length=4 weight=1.3 offset=0
```

A name that ends in `.svg` gets an SVG file.

| Name | Default | |
|---|---|---|
| `width` | 1280 | Of the picture, in pixels |
| `camera` | the first | Its path |
| `motion` | lines | `none`, `lines`, `smear` or `multiples` |
| `subframes` | 1 | Times the stage is read at for each frame of a body's way; 4 reads quarter frames |
| `length` | 3 | Frames of its way that a line covers, the rear of a smear lags behind, or multiples go back |
| `lead` | 0 | Frames that the front of a smear runs ahead |
| `copies` | 3 | How many multiples |
| `joints` | | Joints whose points smear or are drawn again, with commas between them; all points without |
| `threshold` | 4 | Pixels a frame: what is slower gets no lines |
| `gap` | 7 | Pixels from one line to the next, across the motion |
| `gapDisarray` | 0.6 | How uneven the gaps are, 0 to 1 |
| `group` | 3 | The most lines in a bundle |
| `groupGap` | 3 | The gap between two bundles, in gaps |
| `lengthDisarray` | 0.6 | How much shorter a line may be |
| `offset` | 3 | Pixels between the outline and where a line starts |
| `weight` | 1 | The width of a line where it starts, in widths of the outline |
| `weightDisarray` | 0.5 | How much thinner a line may be |
| `replace` | 0 | 1 leaves the rear outline out |
| `whole` | 0 | 1 takes the meshes of one skeleton as one body |
| `scale` | 1 | Of all line widths |
| `look` | plain | `pen` draws lines by hand |

From `motion` to `whole` these are also attributes of the stage's render settings, as `line:motion` and
`line:motion:<name>`. What the command line says comes over those.

## What it showed

**The test stage**, `test_stage.usda`: a thrown ball, a crate that slides and turns, a blade that spins and a post
before the ball's way, at frame 12. Its settings ask for lines, and for none from frame 18 to 20. The ball has a
style for its motion lines, the crate is smeared and the blade has multiples: one frame shows them all.

- The look is there with `replace`: an open rear outline and tapered lines behind it. Without it the lines read
  as an addition to a finished drawing.
- A turning object gets arcs.
- The post hides the ball's lines, and they go on beyond it.
- The ball's lines are blue and thin, as its motion style says, beside the blade's, which are as its outline.
- Smeared, the ball is an egg with its blunt end ahead and the crate a wedge. The blade, which turns 30 degrees a
  frame, becomes a block: a smear wants less than a frame of something that fast.
- With a front that runs ahead the ball is an oval around where it is, not an egg behind it: the pose is in the
  middle of the smear, and does not look late.
- As multiples the blade is a fan of three fainter blades behind the black one, and the ball a row of circles that
  goes behind the post. The circles cross, and the floor's line shows through the blades.

**The concert**, frames 4720 to 4840 of the Candy Rock Star stage, which is not in this repository. A layer over
it has the settings, with keys that turn motion off from frame 4765 to 4799, and a red style for the character's
motion lines. Its pictures show "© Unity Technologies Japan/UCL".

- A posed, subdivided character works: 18 of her 25 meshes change shape from one frame to the next.
- Where she swings her arms or thrusts her hands at the camera, bundles of lines trail them into the hall, and
  none lie on her. Frames 4736 and 4756 are the clearest.
- The lines bend with the swing of an arm. Over four frames a hand's way can curl back on itself, as in frame
  4756, and the lines become ribbons. With `length=2` they stay speed lines.
- **Whole frames are enough here, and quarter frames are worse.** The stage has its poses at whole frames only.
  Between two of them each joint turns evenly, so a hand's way has a kink at every frame, and with `step=0.25`
  the lines show it as a wave. The curve through the whole frames is what the motion was before it was sampled.
  Quarter frames are right for what the stage itself describes between its frames: the blade of the test stage
  has two keys, 690 degrees apart.
- Without `whole` it is a tangle: the hands' lines run over the chest, and every part draws lines over its
  neighbours.
- The lines need weight. As thin as the character's own outline they are lost before the hall.
- Smeared with `length=1.5`, her hands in frame 4736 are long mittens along their way, as a drawn smear frame
  has them, and the rest of her hardly changes. Her mouth is smeared too, since a blend shape moves it: a smear
  belongs on the prims that should have it, for a frame or two.
- On skin and sleeves only, with `length=0.8 lead=0.4`, the mouth stays. But with a front that runs ahead her
  hands are flat slabs, and the sleeves stand off as wings: fingers that face many ways go many ways. For a hand
  the rear alone reads better.
- As multiples, with `length=1.5 threshold=20`, her fingers fan out behind the hand in frame 4756, three times
  and fainter each time. In frame 4736, where the hands are seen from the side, the copies are short tubes and
  read less well. They end where the hand gets slower than the threshold, which is somewhere in the palm.
- **With the two hand joints named** on the character's root, both are fixed. Smeared with `length=1.2
  lead=0.4`, each hand is a long hand with its fingers, on its arm, and the sleeves stay as they are. As
  multiples each copy is the outline of a whole hand that ends at the wrist, in frame 4736 from the side and in
  frame 4756 from the front, and it ends at the same place in every frame.
- Over the show part, frames 4680 to 4979, a hand is fast enough for copies in 119 of the 300 frames. In six
  frames in a row, 4752 to 4757, the copies are whole hands that follow the hand evenly. How smears and copies
  come and go in the film is for the eye to say.
- Finding the lines again for three times of multiples took 0.4 s more in frame 4736 and 0.8 s in frame 4756.
- Finding the lines of a frame took 0.8 s, the speed lines 0.1 s, at 1280 by 720. A smear costs nothing to speak of.
- A point of a line was found on the face its line is named after 29533 times of 29968 in frame 4756. The rest are
  lines where two meshes meet, which are named after the other one, and were looked for among all faces.

## What is open

- **From frame to frame.** Seeds follow the order of an outline's points, not the object. In frames 4736 and 4737
  the bundles are at the same places, but each line in them is another one: in a film they are drawn anew for
  every frame, as by a hand. Whether that reads as lively or as noise is for the eye to say.
- **How far back.** A line of four frames reads the stage at six times, and at eighteen with quarter frames. The
  renderer would have to ask for as many, or keep the frames it has drawn.
- **Hydra.** The delegate still reads one time only. Here the stage is read directly, and skeletons are baked,
  which is not how the delegate gets its points. Between its own times a baked point goes straight, so for
  quarter frames the animation is given those times first.
- **A layer's time.** The session's layer counts in 24ths of a second unless it is told the stage's rate. Without
  that, the bake wrote the poses to other times, and nothing moved.
- **Corners.** A straight edge has points at its ends only, so lines are cut into pieces of 3 pixels first. Where a
  rear outline is left out, the lines that met it there end in the open.
- **The hand.** With a wobble, lines of one bundle cross: the ball's style turns it off. Pencil and the other
  media were not tried, and of a style only width, color, opacity, show, dashes and the hand are read here. In an
  SVG file the lines are filled paths in the group of the outlines, not one of their own.
- **Smears.** Without joints a sheet without a thickness lags or runs ahead as a whole, whichever way it faces,
  and where neighbours go differently on a way that curls, faces can cross.
- **Weights.** They come from a skeleton only. A mesh without one would need them painted, as a primvar. The
  joints are named for a prim and all below it, and length and threshold are still for the whole picture: a hand
  and a leg cannot have their own.
- **Multiples.** Without joints a copy is cut where the body gets slow, so it can end in the middle of a hand.
  Its lines are as thin as the body's and get lost before a busy ground. The copies are whole meshes, built and
  searched for lines again. Filled copies, which hide what is behind them, need the surfaces' renderer to draw
  them too: like a smear they are a change of the shape, and belong before both renderers.
- **The camera.** A line is the way of a point in the world, seen by the camera of the frame. A camera that
  follows an object changes nothing, and a still object that the camera passes gets no lines.
- **Sizes in pixels.** Gap, offset and threshold do not grow with the picture, and the mask is as fine as it.
- **Per prim.** A prim chooses its motion and its style, but length, gap and the other numbers are for the whole
  picture.
