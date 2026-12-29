# Painted volumes: can the line renderer draw smoke and fire as 2D paint?

Investigation of 29 December 2026. Nothing was built or run: the findings come from reading this
repository, the OpenUSD 26.11 install and its source, usdcc, and the web. Claims carry a tag where it
matters: **[staff]** is a first-hand statement by the people who made the work, **[press]** is
unattributed article text, **[observed]** is a reading of frames, **[inferred]** is my own conclusion.
The links were opened during the research, not each one again when this was written.

## Answer in short

Yes, and most of what it needs is already here. But the Arcane look is not what the question
assumes, and that changes what should be built.

- Arcane's smoke, fire and explosions are **not rendered volumes**. They are drawn by hand, frame by
  frame, over the finished 3D animation, and much of the standing smoke is painted into the
  background. The look to match is a few flat shapes with hard borders and held timing, not a brush
  filter over a density field.
- The films that do paint real simulations (Puss in Boots: The Last Wish, The Mitchells vs. the
  Machines, The Wild Robot) share one recipe: a soft, coarse simulation, drawn in two or three tones,
  with brush strokes carried by it, held on twos.
- This renderer has the stroke engine, the media, the paper and the occluders. It lacks three things:
  a way to take in a volume, a way to turn it into shapes, and areas of paint. The last one touches
  the decision "lines only".
- OpenVDB needs no new dependency: the OpenUSD 26.11 install has OpenVDB 12.1.1, which is Apache-2.0.

## What Arcane does

- **Drawn 2D effects are the method.** The 2D effects supervisor of season 1, Guillaume Degroote,
  designed and animated them "frame by frame" over locked 3D animation and cameras, in Photoshop,
  Adobe Animate and After Effects, at "12 à 24 images par seconde", with a team of nine **[staff]**
  ([interview](https://www.ecole-pivaut.fr/ecole-dessin-narratif/parcours-danciens/guillaume-degroote),
  [reel](https://www.youtube.com/watch?v=KEuD0s0qdl8)). Riot's documentary calls 2D effects on 3D
  animation "a Fortiche trademark" **[staff]** ([part 3, from 23:14](https://www.youtube.com/watch?v=Qd1rOtu4SMI)).
- **Standing smoke and skies are painted.** Martin Bailly, matte painting supervisor: "Even the
  smoke… in this shot are matte painted… you just have to paint the smoke" **[staff]**
  ([Foundry talk](https://www.youtube.com/watch?v=gCJIJG6Lz84)). Season 2 had about 4,000 matte
  paintings for about 7,000 shots.
- **Light is painted in compositing.** "Because the background is painted, there is actually no light
  used for the characters" **[staff]** (documentary, 24:58 to 26:50). The glow of an effect on a
  character is painted too.
- **A 3D effects team existed**, and season 2 is reported as "more hybrid" **[press]**
  ([3DVF](https://3dvf.com/fortiche-leve-le-voile-sur-arcane-saison-2-a-la-view-conference/)), but no
  first-hand account of what it made was found. That effects run at 12 pictures a second is widely
  repeated and not sourced; "12 to 24" is the only staff figure.

What the pictures show **[observed]**:

| | |
|---|---|
| Shapes | Flat, with hard borders: round lobes of smoke cut by dark crevices, sharp shards, streaks |
| Tones | About three for each effect: a hot core, a body, shadow shapes. Each is one flat color |
| Color | Strong and close to one hue (magenta, cyan), a white core, shadows that shift in hue, not to grey |
| Softness | From compositing: glow, bloom, blur, defocus. Not from the drawing |
| Brush texture | Nearly none inside the shapes in season 1. Season 2 gas has streaks and clear layers |
| In time | Drawn again for each drawing, so shapes boil and pop. They do not flow |
| In the scene | Drawings in the picture plane, matched to the camera by hand, sorted by layer |

Reference pictures:

- [Pink explosion](https://www.sakugabooru.com/post/show/171170): three flat tones, hard lobes. The
  clearest one. Fan-curated, as are the next three.
- [Blast in season 1, episode 3](https://www.sakugabooru.com/post/show/170635): magenta flame shapes,
  white core, layers out of focus in front.
- [Bridge fight](https://www.sakugabooru.com/post/show/171782): smoke, lightning, impact frames.
- Season 2 gas and smoke, [one](https://www.sakugabooru.com/post/show/270221) and
  [two](https://www.sakugabooru.com/post/show/270219): clear layers, flat ribbons of wind.
- [All 16 smoke clips](https://www.sakugabooru.com/post?tags=arcane+smoke).
- [Degroote's season 1 reel](https://www.youtube.com/watch?v=KEuD0s0qdl8), with the drawings being made.
- [Season 2 Hexcore sequence](https://www.youtube.com/watch?v=mdFkHdfXtJs): final picture, the drawn
  pass alone, slow motion.
- [Impact frame](https://cdnb.artstation.com/p/assets/images/images/085/629/507/large/clement-plays-jinxexplo03.jpg)
  of flat white, cyan and magenta, from [Clément Plays' compositing stills](https://www.artstation.com/artwork/AZgDnm).
- [Matte painting with painted light](https://cdnb.artstation.com/p/assets/images/images/086/757/833/large/geoffroy-thoorens-e202-s110-p040-matte-f0190-w002-copie.jpg),
  from [Geoffroy Thoorens](https://www.artstation.com/artwork/DLzPrO).

## What others do with real simulations

- **Puss in Boots: The Last Wish**: the closest to painting a volume. Volumes for dust and explosions
  under hard-edged "scalloping" passes, paint strokes in 3D as a pass of their own, brush textures
  projected in a reference space so they hold in time, fire helped by drawn lines, held on 2s or 4s
  ([befores & afters](https://beforesandafters.com/2023/01/11/heres-how-dreamworks-lent-a-whole-new-brand-of-stylized-look-and-feel-to-puss-in-boots-the-last-wish/)).
- **The Mitchells vs. the Machines**: particles carried through a coarse simulation become cards that
  face the camera, with brush-stroke textures; drawings on top
  ([VFX Voice](https://www.vfxvoice.com/the-return-of-hand-drawn-and-stylized-effects-animation/)).
- **Spider-Verse**: simulated smoke "always had this element of CG", so drawn smoke and explosions
  were placed as cards, on twos ([SideFX](https://www.sidefx.com/community/spider-man-into-the-spider-verse/)).
- **The Bad Guys**: particle simulations in two tones, merged with drawn sprites. **Nimona**: fluid
  simulation rejected for fire, painted flame shapes on ribbons. **Turning Red**: smoke goes away by
  breaking into smaller shapes, not by fading.
- **Houdini 21, Stylized Fire**: adds up the volume along the camera's rays, cuts the sum at a
  threshold into a shape, colors it by a ramp, and can hold every other frame
  ([manual](https://www.sidefx.com/docs/houdini/shelf/spyro_stylizedfire.html)). The simplest recipe
  found, and it needs density only.
- **Elemental and Wish**: neural style transfer on the voxels. GPU and machine learning: not for a
  CPU renderer without a learned model.

## Research that fits

| Work | Idea | Needs | Holds in time by |
|---|---|---|---|
| Selle, Mohr, Chenney 2004, [Cartoon Rendering of Smoke Animations](https://pages.cs.wisc.edu/~schenney/research/npar/smoke/index.html) | Particles carried by the flow, drawn as stroke billboards, outlines from depth | Velocity | Particles that stay |
| McGuire, Fein 2006, Real-Time Rendering of Cartoon Smoke and Clouds | Particles in two tones with outlines | Particles | The particles |
| Meier 1996, [Painterly Rendering for Animation](https://www.cs.princeton.edu/courses/archive/fall00/cs597b/papers/meier96.pdf) | Points in 3D that each carry a stroke in the picture | Points that stay | The points |
| Burns et al. 2005, [Line Drawings from Volume Data](https://pixl.cs.princeton.edu/pubs/Burns_2005_LDF/index.php) | Outlines traced in the volume, no surface built | Density | Not said for moving data |
| Stroila, Eisemann, Hart 2008, Clip Art Rendering of Smooth Isosurfaces | Closed, filled outlines as vector art | Smooth field | Not verified |
| Neyret 2003, Advected Textures; Bousseau et al. 2007, [Video watercolorization](https://hal.univ-antilles.fr/LJK_GI_ARTIS/hal-00171411v1) | Paper and pigment texture carried by the flow, made anew before it stretches | Flow | Blending, which ghosts |
| Bénard, Bousseau, Thollot 2011, survey on coherence | A flat look, motion that follows, and no popping: pick two | | The words to judge by |
| Plantinga, Vegter 2006, contours of implicit surfaces that change | Every outline that appears, joins or splits is an event | | See risks |

No paper was found that tests outlines on turbulent simulation data. Left out as unfit: neural style
transfer of smoke (Kim et al. 2019 and 2020, Aurand et al. 2022), and synthesis from painted
examples (LazyFluids, StyLit, EbSynth), which is patented by Adobe.

## What the renderer has, and what it lacks

Has:

- Strokes with a width, a place on their object and a style, and six media that draw them, with
  paper under them ([stroke.h](../src/core/stroke.h), [rasterizer.h](../src/core/rasterizer.h)).
  Every stage after visibility takes strokes, so strokes from a volume can use all of them.
- A wash that lays pigment pixel by pixel and lets it flow ([wash.h](../src/core/wash.h)): the one
  place that is not bound to a line already.
- The scene's surfaces in Embree, so a volume can be cut where something stands in front of it, as
  lines are.
- "Paler the less it lets through" for lines behind clear surfaces: the same idea serves lines
  behind smoke.
- Premultiplied color and depth, which is what usdcc's viewport layers take (on `origin/master`,
  `docs/in-progress/VIEWPORT_LAYERS.md`).

Lacks:

- **Volumes.** The delegate accepts meshes only ([renderDelegate.cpp:50](../src/hydra/renderDelegate.cpp)).
  Hydra hands over no voxels: a `volume` prim, and for each field a file path, a grid name and an
  index. The delegate opens the file. `HioOpenVDBGridFromAsset` in the install does that.
- **Areas of paint.** The README lists "No washes over faces" as missing, and the owner's decision is
  lines only. Arcane's effects are flat areas.
- **Light.** The delegate reads no lights; paint is lit from the upper left of the picture. Tones of
  a volume need a direction of light, and fire needs temperature.
- **Animation.** Paint and watercolor are "for stills so far". Volumes are nearly always animated.
- **A look for volumes.** There is no portable volume shader in USD. The parameters would be
  attributes of our own, as line styles are.

## How it could work

One shared front, then three ways to draw, from least to most new.

**Front, for all three:**

1. `HdUlrVolume` and `HdUlrField`, which read `density`, and `temperature` and `velocity` if a
   volume has them, into a grid of the core's own. Behind a CMake option, so a USD without OpenVDB
   still builds the line renderer.
2. A **tone map**: one ray for each pixel through the volume, up to the first surface. It gives how
   much smoke lies on the ray, how lit it is, how hot, and how far away it begins. Adding up along
   a ray smooths what a turbulent field has too much of, which is why this comes before any outline
   and not after **[inferred]**. This is the Houdini recipe.
3. **Bands**: the tone map cut at two to four levels into shapes, smoothed, and small ones dropped.

**A. Outlines only.** The borders of the bands become strokes, of new line types, and go through
lines by hand and every medium. Smoke as a comic draws it. Nothing in "lines only" changes.

**B. Flat shapes: the Arcane look.** Each band is an area of one color in one medium: flat gouache,
or a watercolor wash, which for stills comes almost for free from `Wash::lay`. Borders stay strokes,
so their edges can be crisp, dry or lost. An SVG file gets filled paths. This needs areas of paint.

**C. Strokes carried by the smoke: the Puss in Boots look.** Points spread by density, moved by the
velocity field from picture to picture, each drawn as a brush stroke along the flow or along a band's
border, in the band's color, back to front. All strokes, no areas, but the most new code, and it
wants a velocity grid, which many caches do not have.

For all: hold pictures on twos or fours, as a setting. That is a large part of the drawn feel, and it
hides what does not hold in time. As a scene index filter, like smear frames, it would work in
every renderer.

## Risks and open points

- **Popping.** Shapes of a turbulent field appear, join and split all the time. Smoothing in space
  and time, a threshold that is slow to change, and held pictures help. Arcane's own shapes boil, so
  some of it is the look. How much is too much needs pictures, not reasoning.
- **Speed.** A ray for each pixel through a dense grid, on the CPU. My estimate, not measured: a
  second or so for a picture on all cores, less at half the resolution, which soft shapes allow.
- **Memory and sequences.** Every frame is another file, and Hydra keeps none. A cache with a limit is
  needed.
- **Depth.** A soft volume has no one depth. Hard shapes cut by the scene's own surfaces do not need
  one for "Over". Depth-tested layers in usdcc would use where the smoke begins.
- **Grids.** Frustum grids, level sets and half or integer grids need handling or a clear refusal.
  Storm refuses frustum grids too.
- **Glow.** In Arcane softness and glow are compositing. That is the host's work, or an AOV for it.
- **Platforms.** Only the macOS install was looked at. usdcc pins `--openvdb` for all three.
- **Patents**, read by no lawyer. Stay away from Pixar's coherent noise (US 8,760,466, about 2032)
  and from Adobe's synthesis from examples (US 9,852,523, US 9,870,638, StyLit, PatchMatch). Disney's
  OverCoat (US 8,988,461) is about strokes a user draws, placed by a field in 3D: worth a look before
  way C. No patent was found on banded or toon volumes, which is no proof that there is none.

## Decisions this needs

1. Which look: flat shapes as Arcane has them (B), or brush strokes as Puss in Boots has them (C)?
2. May a volume be drawn as areas of paint? That amends "lines only", as the sheet of paper did.
3. Stills first, or animation from the start?
4. In this delegate, or as a layer of its own beside it?

## What the spike showed

[spikes/painted_volumes](../spikes/painted_volumes/README.md) draws a puff of smoke as a still, all three ways, on
29 December 2026. What it changes in this report:

- **Areas of paint need nothing new in the rasterizer.** Strokes side by side fill a shape and leave no pixel open.
  So decision 2 is not "may the renderer fill areas" but "may a volume be covered with strokes", which it draws
  already.
- **The tone map needs light that sees form**: which way the smoke gets thinner, not only how much smoke lies
  before the light. Without it the shapes say nothing.
- **Speed is no risk for stills**: under half a second for the tone map and for each way but watercolor.
- **Still open, as before:** a scene around the smoke and the Hydra prims.

A second run of the spike drew 72 frames of the puff as it moves:

- **Flat shapes hold from frame to frame as they are.** On smoke that moves smoothly one pixel in 500 flickers.
  They need no frame but their own, if how much the smoke hides and where the tones are cut are set for the volume
  and not chosen for each picture.
- **Rough smoke needs tones from three frames**, which took its flicker from 9.8 % to 1.3 %. That needs the files of
  the frames before and after.
- **Strokes need more and give less.** Places that last from one drawing to the next take away about two fifths of
  what strokes add over flat shapes, and need the places of the frame before. Whether `vel` should carry them the numbers do not say.
- So flat shapes and outlines can be drawn a frame at a time, as the renderer draws everything else. Carried
  strokes are a second step with state of their own.
