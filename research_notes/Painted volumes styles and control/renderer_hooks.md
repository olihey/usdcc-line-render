# Where new volume styles and controls could attach in the usdcc NPR renderer

Read at commit 7bfd1ab (#65). All paths are relative to the worktree root. Nothing was built, run or measured for this study: every timing below is one that the repository records. Statements marked [judgement] are the note writer's own; everything else is read from the cited lines.

Words used: a **tone map** is a set of per-pixel pictures of the smoke (how opaque, how lit, how hot, how far). A **field** is one such picture. A **tone** is one of the bands that `cuts` makes from the lit picture. A **place** is a point in the smoke that owns one carried stroke.

## The path of a volume from Hydra to picture: what is computed, at what resolution, and what is thrown away?

### Takeaway
The smoke becomes four useful numbers per pixel (opacity, lit, heat, mean depth) through one CPU ray per pixel, and every style is built from those pictures plus, for strokes only, a coarse velocity grid. The 3D normal at every sample, the entry and exit depth, and any second layer are computed or passed by and then dropped, so several new styles need only an extra accumulated field in one loop.

### Cited Findings

**Hydra to grid**
- Fields are found by the volume's relationship names, not by grid names: `density`; `temperature|heat|flame|flames`; `vel|velocity|v` (src/hydra/volume.cpp:23-27).
- Velocity is read only if the fill is `strokes` (src/hydra/volume.cpp:186-188). `none` and `shapes` have no flow at all.
- With `frames = 3` the files one frame before and after are read too (src/hydra/volume.cpp:190-194). A field's file can be read at a time offset (src/hydra/volume.cpp:54-67).
- `src/hydra/vdb.cpp` is the only file that knows OpenVDB. It samples a whole float grid into a dense array (src/hydra/vdb.cpp:155-173), at most `npr:volume:resolution` voxels a side (default 256, up to 512; README.md:753).
- Velocity is sampled to at most 64 places a side, each the mean of 8 samples (src/hydra/vdb.cpp:25, 176-213).
- Grids on a non-linear (frustum) transform are refused (src/hydra/vdb.cpp:231-236).
- What the reader returns is `{density, heat, velocity, light, resolution}` (src/hydra/vdb.h:38-50). Other grids in the file, such as color, rest position or a mask, are ignored.
- The core volume is `{size, density, heat, glows, dims, flow, toObject}` (src/core/volume.h:57-103).
- `HdUsdccNprVolume::Sync` reads the `lineBinding` primvar and the material and takes no other primvars (src/hydra/volume.cpp:99-150).

**Grid to tone map** (src/core/toneMap.cpp)
- One ray per pixel, for the frame plus a margin (src/core/toneMap.cpp:239-323; margin at src/core/volumePaint.cpp:1063-1069). Steps are 0.7 voxel, with jitter (constants src/core/toneMap.cpp:20-37; jitter 281).
- Outputs are `alpha`, `whole`, `lit`, `heat`, `depth` (src/core/toneMap.h:20-31). `whole` is the opacity as if no surface stood in or before the smoke.
- A surface cuts the ray through `scene->firstHit` (src/core/toneMap.cpp:274).
- `lit` and `heat` are opacity-weighted means along the ray (src/core/toneMap.cpp:299-301, 311-313).
- `depth` is the opacity-weighted **mean** distance, not the first hit (src/core/toneMap.cpp:304-305, 317-319).
- With `strength = 0` a strength is found for each picture (src/core/toneMap.cpp:145-173), so an animation has to set it (README.md:766-771).

**Tone map to shapes** (src/core/volumePaint.cpp, src/core/shapes.*)
- `softOf` blurs the pictures, weighted by density, by `npr:volume:smooth` (2.2 px), and mixes three frames with weights .3/.4/.3 (src/core/volumePaint.cpp:113-147, 312-370).
- `shapesOf` makes one signed field per tone, `min(4*(alpha - 0.5), lit - cut)`, and removes specks (src/core/volumePaint.cpp:402-429). A shape is where the field is at or above 0.
- `findBorders(field, level, leastArea, spacing)` is marching squares at any level, giving closed smoothed loops, longest first (src/core/shapes.h:48-52; src/core/shapes.cpp:178-282).
- `depthInside` is a distance transform inside a shape (src/core/shapes.h:61-63; src/core/shapes.cpp:284-328).

**Shapes to strokes to pixels**
- `addVolumes` goes through the volumes, far ones first: tone map, shapes, paint, lines, then hiding of what is behind (src/core/volumePaint.cpp:1012-1124).
- Order in the renderer: find lines, join, motion, **addVolumes**, underlines, **drawByHand**, dashes, rasterize (src/core/renderer.cpp:283-339).

**What is computed or passed and then thrown away**

| Quantity | Where it appears | What is kept |
|---|---|---|
| Density gradient, so a 3D normal, at every sample | `_litAt`, src/core/toneMap.cpp:219-237 | Only `facing`, folded into `lit` |
| Shadow and facing as separate numbers | multiplied at src/core/toneMap.cpp:236 | Only the product |
| Entry depth (where opacity first passes a threshold) | the marching loop, src/core/toneMap.cpp:290-306 | Nothing |
| Exit depth, spread of depth | same loop | Only the mean |
| A gap and a second layer behind it | same loop | Nothing |
| Optical thickness | `clear` in the same loop | Recoverable as `-log(1 - whole)` until it saturates [judgement] |
| Velocity on screen | `volume.flow` is used only to move places, src/core/volumePaint.cpp:537-552 | Never projected or drawn |
| Curl or vorticity | never computed (no such code in src) | - |

- In 2D there already is a direction along the forms: the perpendicular of the gradient of `alpha * (1 + 1.5 * lit)`, blurred by 8 px (src/core/volumePaint.cpp:618-628). It is a local of `addStrokes` and is not kept.

### Inferences
- [judgement] The cheapest useful extension is to accumulate more fields in `Smoke::look`: mean normal (3 floats), facing and shadow separately, entry depth. Each is a line or two in the loop, a member of `ToneMap`, a member of `Soft` and a blur. The normal costs nothing new, because the six density lookups are already made for each sample.
- [judgement] An opacity-weighted mean normal would give rim light, facets, "shade by normal" ramps and a hatching direction with one change.
- [judgement] Because `lit` is a mean along the ray, sharp overlaps between billows are softened by design. Styles that need one lobe in front of another (scallops, overlapping depth layers) need entry depth or slices, not `lit`.
- [judgement] A flow-based style in `shapes` or `none` first needs the velocity condition at src/hydra/volume.cpp:187-188 widened.

### Gaps
- The memory and time cost of extra fields was not measured.
- Whether real production files carry velocity is outside this study. reports/Painted volumes.md:165-167 says many caches do not.

## How is light computed, and what would a settable direction, several lights or a rim light take?

### Takeaway
There is one hard-coded light, fixed to the camera (upper left, in front), used for both smoke and the relief of paint. A direction attribute is a small change; a rim light is small to medium; reading UsdLux lights is medium, because the delegate accepts no light prims today.

### Cited Findings
- `kLight` is `normalize(-0.55, 0.62, 0.56)`, a constant in picture space (src/core/paint.h:14-15).
- `Smoke::look` turns it into the world through the inverse view matrix, so the light follows the camera (src/core/toneMap.cpp:246).
- The same constant lights the relief of oil and wax in the rasterizer (src/core/rasterizer.cpp:483, 497).
- Shadow: for each voxel near smoke, 26 growing steps towards the light add up the density in between, into an array as large as the voxel grid (src/core/toneMap.cpp:187-217).
- Final value: `exp(-strength * 0.55 * shade) * (0.2 + 0.8 * facing)`, where `facing = 0.5 + 0.5 * dot(outward, light)` (src/core/toneMap.cpp:234-236).
- README: "The light comes from the upper left, as it does for paint. Lights of the stage do nothing." (README.md:762).
- Supported state prims are camera, extComputation, material and lineStyle only; no light type (src/hydra/renderDelegate.cpp:69-74). No use of HdLight or UsdLux was found in src.
- In the spike the light step took about 0.01 s of the 0.06 s tone map (spikes/painted_volumes/README.md:65-80).
- Heat does not light the smoke beside it. Only strokes in the lightest tone take a warmer second color near what is hot (src/core/volumePaint.cpp:649-658, 744-749).

### Inferences
- [judgement] **Direction attribute: small.** Add a vector to `VolumeLook` (src/core/volume.h:106-137), use it in `Smoke::look` instead of `kLight`, plus the attribute plumbing. A second token could say whether it is in camera or world space. A world light makes the shade array reusable between frames of a turning camera; now it changes with every camera move.
- [judgement] The light on paint relief should stay as it is, or a picture gets different relief for each volume.
- [judgement] **Several lights: small to medium in the core.** One shade array and one weight for each light. Colored lights do not fit, because a tone is one number that picks from a palette. The painterly way is a separate lit field per light with its own colors.
- [judgement] **Rim light: small to medium.** Add a term from normal against view direction in `_litAt`, or better keep it as its own field with its own cut and color, treated as `hot` shapes are now (src/core/volumePaint.cpp:421-425).
- [judgement] **UsdLux: medium.** Two ways. (a) Register light prim types and sync them. (b) Follow a relationship such as a new `npr:volume:light` and read the target from the terminal scene index, as `ReadContainer` does for bindings (src/hydra/lineStyle.cpp:42-49). For (b) a volume must also be dirtied when the light moves; the pattern for that exists for fields and materials (src/hydra/lineStyleSceneIndexPlugin.cpp:134-186).
- [judgement] Glow from fire on nearby smoke would be another shade-like array seeded from heat: medium.

### Gaps
- Not checked: whether usdcc filters light prims before they reach this delegate.

## How do flat shapes and carried strokes work, and which parts can be reused for other marks?

### Takeaway
Flat shapes are already made of concentric strokes from a contour generator that works on any scalar field, and carried strokes are already placed, aligned to a direction field, clipped to a tone and kept over frames. So contour stacks, short hatches and dots are mostly recombination. Missing are evenly spaced long lines, tone-dependent density, 3D flow lines, and any notion of a lobe or of a layer.

### Cited Findings

**Flat shapes**
- `addPaint` fills from shadow to light, each tone over the ones before (src/core/volumePaint.cpp:798-832). Watercolor goes from light to dark as washes (833-857).
- `_fill` lays a thin stroke inside the border and then concentric strokes further in, each one a contour of `depthInside` at a growing level (src/core/volumePaint.cpp:864-906). These are ordinary strokes, laid with overlap so that nothing stays open.
- Fixed numbers: least area 120 px², point spacing 2.5 px, brush 16 px, edge stroke 0.25 of that, overlap 0.1 (src/core/volumePaint.cpp:28-40). None is an attribute.

**Lines**
- `addLines` draws the smoke's border as an outline and the borders between tones as creases (src/core/volumePaint.cpp:569-596). Those between tones are left out for carried strokes (580).
- `_addBorders` takes a test `isOff(point)` and draws a border without the parts where it is true (src/core/volumePaint.cpp:926-955). It leaves out the outline where a surface cuts the smoke (ends `kEndHidden`), and tone borders at the rim or under what is hot (ends `kEndPoint`) (580-595).
- The style of outlines and creases comes from the normal line binding, so hand settings apply to them; styles/volumes.usda:16-47 (`InkedSmoke`) uses this.

**Carried strokes**
- Placing (`findSpots`, src/core/volumePaint.cpp:442-534): the picture is split into squares sized from brush width and `npr:volume:strokes`. Each square holds 2 to 4 places. New ones get a random depth in the smoke, by opacity. Old ones are projected again and go when hidden.
- The density of places does **not** follow the tone: the limits per square are constants (src/core/volumePaint.cpp:74-77).
- Orientation: along the forms (src/core/volumePaint.cpp:618-628), upwards by preference, blended with the direction it had before (705-715).
- Length: 3 steps to each side, 3.4 times the width in all, bending at most 40 % per step towards the field, stopping at the tone's border or a surface (src/core/volumePaint.cpp:716-741).
- Size: 1.25 of the brush in shadow, 0.75 in light, 0.55 where hottest, times one of three sizes (src/core/volumePaint.cpp:60-64, 696-701).
- Color: that of the tone, times one of three tints. The next lighter tone is on the brush as a second color. One in five strokes picks a tone a little off (src/core/volumePaint.cpp:641-664, 684-694).
- Under the strokes lie the flat areas in plain ink, so no gap shows (src/core/volumePaint.cpp:610-616).
- Kept over frames: each place stores position in object space, direction, id and tone, 28 bytes (src/core/places.h:22-33). `stepsOf` moves it through the velocity by a midpoint step of one frame (src/core/volumePaint.cpp:537-552). The id seeds the brush, so the hairs stay the same (752).
- `PlaceBook` finds the frame to go on from: the same frame again, the one before, one from the file, or within a second; otherwise it starts anew (src/core/places.cpp:67-91). The size of the struct is fixed by a `static_assert` and the file has a version mark (src/core/places.cpp:29-32).
- Watercolor has no carried strokes and falls back to areas (src/core/volumePaint.cpp:792-796).

**Fitness for each kind of mark**

| Mark | Reusable now | Missing |
|---|---|---|
| Hatching along a direction field | `alongAt`, stepping loop and clipping to a tone (622-628, 716-741); tone fields; hand settings on line styles | Even spacing between long lines; a second direction for cross-hatching; hatch layers by tone; the open ground (the flat areas under strokes are always laid) |
| Stippling | `findSpots`; stable ids; persistence; depth sampling | More places in darker tones; a dot as a mark; many more places per square than 4 |
| Flow lines | `volume.flow`, `Flow::at` (src/core/volume.h:22-55), midpoint step (537-552), `Projection::pixelOf` (83-110), `Smoke::clearOn` for hiding | Tracing over many steps; seeding and spacing; velocity in the other fills; a stand-in without velocity |
| Concentric contour lines | `findBorders` at any level; `_fill`'s loop over `depthInside` | Leaving gaps between the lines; drawing them as lines with a hand |
| Spirals and scallops | Borders with positions; tangents from neighbouring points (`_inside`, 913-922) | Curvature, finding lobes, arc or spiral templates, keeping them over frames |
| Layered depth bands | `depth` field; `shapesOf` pattern for one more band set; order slots | Entry depth or slices; separate shapes per layer |
| Facets | Border points; smoothing passes to replace by simplification | Mean normal field; clustering or a polygon pass |
| Halftone dots | Tone fields; `kLight` or screen axes; round-ended short strokes | A screen grid with size by tone; anchoring to avoid the screen-door effect |

### Inferences
- [judgement] The most reusable single step would be to pull `alongAt`, `roomAt` and the stepping loop out of `addStrokes` into a small "trace a mark" function that takes a direction field, a length, a stop test and a style. Hatching, short flow marks and tapered strokes then share it.
- [judgement] Long evenly spaced lines (the Jobard and Lefer method) are a new piece of about 100 to 200 lines. They have no identity over frames, so they will flicker in animation unless their seeds are places. Short marks on places already have identity.
- [judgement] Contours of a scalar field (tone, thickness, depth, distance to border) are the best ratio of new look to new code. They hold in time about as well as the outlines do now.
- [judgement] The places file format must get a new mark if a new style stores more per place. Better to derive everything from the id with `unitOf`, as size and tint are now (698, 744).

### Gaps
- Temporal behaviour of any new mark is unknown. Only outlines, shapes and strokes were measured (see the spike section).

## What do the stroke engine and media offer per stroke and along a stroke, and what do many strokes cost?

### Takeaway
A stroke can vary in width from point to point, but its color and opacity are fixed by its style; changes along a stroke come only from what a medium does by itself (paint running out, a second color, bristles). Thousands of strokes are cheap in every medium but watercolor.

### Cited Findings
- A point has position, depth, width, distance, ids and a place on the object for stable noise. It has **no color and no opacity** (src/core/stroke.h:57-74).
- A stroke has a style index, closed or open, flat ends, two end kinds and a brush id (src/core/stroke.h:87-99).
- Color, opacity, medium and nominal width sit in the style. Volumes add styles of their own through `StyleTable::addArea` (used at src/core/volumePaint.cpp:661, 880).
- Volume strokes get one constant width, that of the style (src/core/volumePaint.cpp:957-981).
- Ink, pencil and pastel use the width at each point (src/core/rasterizer.cpp:219-225). Oil and watercolor take the brush texture's width from the style (src/core/rasterizer.cpp:330-335, 396-400), which is why each width gets a style of its own (src/core/volumePaint.cpp:641-664, 870-880). The outer shape of the stroke still follows the width at each point (`half`, src/core/rasterizer.cpp:334, 399), so a taper narrows an oil stroke while its hairs stay as fine as the style says [judgement on the look].
- Along a stroke, by medium: oil `runOut`, `bristles`, `mix` with `mixColor`, `load` (src/core/style.h:76-85); watercolor `runOut`, `bristles`, `granulation`, `wetInWet` (89-96); spray `softness`, `speckle` (99-104); crayon relief and gloss (69-73); smudge for pencil and pastel (62-66).
- By hand, for any style: `taper`, `tip`, `gap`, `extend`, `breakAngle`, `pressure`, `wobble`, `wobbleLength`, `nibAngle`, `nibContrast`, `distanceWeight`, `shapeWeight`, `copies`, `seed`, `flatEnds`, `buildup` (src/core/style.h:157-179). Applied in src/core/hand.cpp:460-532.
- **Volume paint throws all of the hand settings away**: `paintOf` sets them back to plain (src/core/volumePaint.cpp:757-790). The header says so: "What a style says of a hand is for lines, and does nothing here" (src/core/volume.h:115-117).
- Volumes are added before `drawByHand` (src/core/renderer.cpp:313-317), so nothing in the order of work prevents hand settings on fill strokes.
- Random numbers that follow from ids: `scramble`, `unitOf`, `noise`, `flatNoise` (src/core/noise.h:13-72).
- Consecutive styles with the same look form one layer; otherwise layers go by order (src/core/style.cpp:58-62, 404-433). A volume has 128 order slots, for up to 48 tones and 16 heats (src/core/volumePaint.cpp:598-601).
- The rasterizer sorts pieces into bands of 32 rows and draws those in parallel (src/core/rasterizer.cpp:25, 629-744).
- Cost recorded in the spike (Apple M5 Pro, 880 x 1040): flat gouache 0.01 s; 1819 oil strokes 0.06 s; watercolor 0.09 to 0.19 s (spikes/painted_volumes/README.md:65-80).
- Whole frames of smoke at 1414 x 1176: 95 ms with flat shapes, 118 ms with strokes (message of commit 95bd5e4, #60).
- Watercolor is a flow simulation for each coat, with at most 8 pigments wet at once (README.md:657-662). A sheet wet all over takes about 5 s a coat at 1400 x 1400, and memory is 68 bytes a pixel (README.md:675-679).
- "A stroke does not take up the paint under it: oil paint does not flow here." (README.md:637).

### Inferences
- [judgement] **Small win for artistic control:** let `paintOf` keep `taper`, `tip`, `pressure`, `wobble`, `nibAngle` and `nibContrast` for carried strokes. The code to apply them exists. Two catches: `breakAngle`, `gap` and `extend` should stay off, and areas made by `_fill` need plain strokes or gaps will open.
- [judgement] Fading along a stroke (color or opacity by point) means a new member on `StrokePoint` and changes in every medium's drawing code: medium to large. Splitting a stroke into pieces of different styles would show seams.
- [judgement] A dot can be a two-point stroke of tiny length: ends are round because coverage comes from the distance to the segment (src/core/rasterizer.cpp:204-206). Tens of thousands of ink dots should be affordable, given the timings above, but this was not tested.
- [judgement] Watercolor is a poor medium for many separate marks. It suits a few washes, or lines in one coat.

### Gaps
- No recorded timing for more than about 2,000 volume strokes, nor for dots.

## Which settings exist per volume, how do they travel, and what must be touched to add one?

### Takeaway
There are 15 attributes, all under `npr:volume:`, and anything with that prefix is inherited and passed on without extra code. Adding one still touches about eight files, because tests hold schema, tokens, defaults, panel and README together.

### Cited Findings

**The 15 attributes** (schemas/usdccNpr/schema.usda:282-352; README.md:740-755): `fill`, `fill:style`, `colorsFrom`, `colors`, `hotColor`, `heatColors`, `heatCuts`, `cuts`, `strength`, `hottest`, `smooth`, `frames`, `resolution`, `strokes`, `places`.

**The way of a value**
1. USD attribute to Hydra: `src/hydra/lineStyleAdapter.cpp` passes any authored `npr:volume:*` attribute (134-138, 166-199) and marks those that vary over time (187-191). Relationships need their own branch (196-198).
2. Parent to child: the flattening scene index overlays them and turns a change into a dirty primvar (src/hydra/lineStyleSceneIndexPlugin.cpp:98-127, 215-226).
3. Read and clamped by `HdUsdccNprReadVolumeLook` (src/hydra/lineStyle.cpp:254-359).
4. Into `VolumeLook` (src/core/volume.h:106-137), handed over in `VolumePlacement`, then used in `Painter`, `shapesOf` and `Smoke`.

**Places to touch for a new attribute**

| # | File | What |
|---|---|---|
| 1 | schemas/usdccNpr/schema.usda:282-352 | The attribute in `LineVolumeAPI`, with doc and default |
| 2 | schemas/generatedSchema.usda | Made by tools/generate_schemas.py; tests/schema_test.cpp:71-118 checks it. plugInfo.json only for a new schema class |
| 3 | src/hydra/lineStyle.h:25-107 | A token (volume ones at 84-98), and one for each new word value |
| 4 | src/hydra/lineStyle.cpp:254-359 | Read, clamp (limits at 23-40), warn |
| 5 | src/core/volume.h:106-137 | A member of `VolumeLook`; if it is about reading files, `HdUsdccNprVolumeReading` (src/hydra/lineStyle.h:137-146) |
| 6 | src/core/toneMap.* or volumePaint.cpp | The use |
| 7 | README.md:740-755 | The table and notes |
| 8 | tests/schema_test.cpp:126-154, 237-251 | Names must match both ways: `volume:` names pass by prefix, new word values go into the list `other`; defaults must equal `VolumeLook` |
| 9 | tests/volume_test.cpp, tests/volume_stage_test.cpp; cases listed in tests/CMakeLists.txt:292-313 | A case for the core, one with a stage |
| 10 | usdcc/line_styles/python/usdcc_line_styles/styles.py:62-82 | `VOLUME_FIELDS`, `FILLS`, `SOURCES` |
| 11 | usdcc/line_styles/python/usdcc_line_styles/panel.py:60-79, 334-383, 730-739 | Title, tip, editor |
| 12 | tests/usdcc/styles_test.py:344-360 | Checks the panel's kinds, defaults and words against the schema |
| 13 | styles/volumes.usda (optional) | A preset. tests/usdcc/styles_test.py:382-385 counts them: 35 in all, six for volumes |

- A new **fill** also needs a value in the enum (src/core/volume.h:108-113), parsing and warning text (src/hydra/lineStyle.cpp:267-276), the schema's allowed words, `FILLS` and `FILL_TIPS`, and branches at src/core/volumePaint.cpp:757-796 and 1079-1105.
- The panel shows only fill, paint style, colorsFrom, colors, cuts, heatColors, strength and hottest (usdcc/line_styles/python/usdcc_line_styles/panel.py:66-67). `smooth`, `strokes`, `frames`, `resolution`, `heatCuts` and `places` can only be authored by hand.
- Settings for the whole render go elsewhere (src/hydra/renderSettings.*). Volumes have only the command `writeVolumes` there.
- Sizes of earlier changes, all files counted, tests and README too: #58 frames and hottest 628 lines in 21 files; #59 strokes 1324 in 33; #61 panel 828 in 11; #64 material colors 1205 in 26 (git log --stat).

### Inferences
- [judgement] Plumbing for one number is about 40 to 80 lines over these files, mostly one-liners. So "small" in the closing table means small core code plus this.
- [judgement] Several new controls in one change cost much less than the same ones in several changes.
- [judgement] The quickest gain in artistic control needs no renderer code at all: show `smooth`, `strokes`, `frames` and `heatCuts` in the panel.
- [judgement] Constants that would make good controls as they stand: least area (29), brush sizes and spread (62-64), stroke length (62), form blur (71), tone stray (73), tint spread (64), the share a neighbour frame has (58), all in src/core/volumePaint.cpp; ambient and shadow strength in src/core/toneMap.cpp:20-37.

### Gaps
- None of importance; the list follows from the code and its tests, but no attribute was added as a trial.

## Which settings are uniform, and where could a spatially varying input enter?

### Takeaway
Every setting is one value for the whole volume; only density, heat and velocity vary in space. An extra VDB field used as a mask fits the existing path best. Curves are not supported anywhere, neither as lines nor as guides.

### Cited Findings
- `VolumeLook` holds single values or lists only (src/core/volume.h:106-137).
- Values can vary over time: time-varying attributes are flagged (src/hydra/lineStyleAdapter.cpp:78-84, 187-191).
- Settings are inherited down the stage, so two volume prims can differ (README.md:757).
- Heat shows the full path of an extra field: name list (src/hydra/volume.cpp:26), read (src/hydra/vdb.cpp:259-273), member of the volume (src/core/volume.h:57-103), accumulation (src/core/toneMap.cpp:300-301, 313), blur and mix (src/core/volumePaint.cpp:312-370), use (421-427).
- `FindGrid` is a template that already reads float and vector grids (src/hydra/vdb.cpp:88-105).
- Supported geometry is mesh and volume only (src/hydra/renderDelegate.cpp:58-68). README: "No curves, points, clipping planes or displacement" (README.md:1247).
- No occurrence of basisCurves in src. "Authored" lines are forced mesh edges only (src/core/style.h:27).
- A volume's material is read for uniform colors and one emission field. Noise and textures in volumes can't be read (README.md:794).

### Inferences

| Entry point | How | Rough size [judgement] |
|---|---|---|
| Extra VDB float field (`mask`, `tone`, `detail`) | Follow heat's path; use it as an offset to `lit`, to cut, to stroke size, or as `isOff` for lines | Medium, about 150 to 300 lines with tests. Cleanest |
| Vector field for direction | Same reader as velocity, another name; projected to the screen and used in `alongAt` | Medium |
| Region prim (a sphere or box that lightens, darkens or simplifies) | A relationship to a prim; read its transform from the scene index; evaluate in `Smoke::look` per sample | Medium. No file needed, easy to animate, easiest for artists |
| Light prim | See the light section | Medium |
| Guide curves | New: read curve points through a relationship (or a new rprim), project, spread a direction field from them, blend in `alongAt` | Medium to large |
| Gradient by height or depth in the volume | A formula on the object-space position in `look` | Small |
| Painted screen mask (texture through the camera) | Image reading exists for materials; needs a new attribute and a lookup | Medium, stills only |

- [judgement] A mask is worth most if it can drive several things: tone offset, simplification (blur and least area), line on or off, stroke density. A single field with a word that says what it drives keeps the schema small.
- [judgement] A region prim read per sample in 3D stays with the smoke's space under any camera, which a screen mask does not.

### Gaps
- Not tested: whether a relationship from a volume to an arbitrary prim survives usdcc's own scene indices.

## What on the surface side can be reused, and what do the 12 full-frame styles do?

### Takeaway
Surface lines offer styles by line type and visibility, hand settings and uneven bundles of motion lines, but no regions, no tone-driven hatching and no frame holds. The 12 Metal styles are per-pixel screen effects on another renderer's beauty image; they share names with possible volume styles but no usable code, and painted volumes are laid over them as part of the line image.

### Cited Findings

**Surface side**
- A binding chooses a style by line type and by hidden, under, reflection or through (src/core/style.h:217-226). No choice by region, distance or tone.
- README, missing: "No `LineSet` prims that choose lines by a collection"; "No washes over faces: only lines are drawn ... and the smoke of volumes" (README.md:1231-1232).
- Motion lines have spacing, disarray and grouping (src/core/motion.h:27-42) and are drawn by src/core/motionLines.cpp. This is a working pattern for uneven bundles of parallel lines.
- Line weight can follow distance and shape (src/core/weight.h:10-13).
- The smear filter is a separate scene index filter in src/smear (docs/smear-filter.md) that sits before any renderer.
- No hold on twos exists. It is only recommended: "hold pictures on twos or fours, as a setting ... As a scene index filter, like smear frames, it would work in every renderer" (reports/Painted volumes.md:170-172).

**The 12 full-frame styles** (commit 7bfd1ab, #65)
- Watercolor, painterly, comic, cel, ligne claire, gouache, oil, sumi-e, hatching, woodblock, pastel, pixel (src/core/frame.h:20-35; README.md:274-317).
- Opt-in, set for the whole render, macOS with Metal only, and they need the renderer hdUcr (README.md:274-317).
- They work on hdUcr's beauty image and helper buffers such as albedo, direct and indirect light (src/core/styleFrame.h:15-58; src/core/styleKernels.metal:418-550).
- Comic has Ben-Day dots and hatching (src/core/styleKernels.metal:898-1004). Hatching has four tiers of cross-hatching along a structure tensor (1553-1640).
- The line image, which includes volumes painted by usdcc NPR, is laid on top with `lineMix`, 0.7 by default (src/core/frame.h:59; src/hydra/renderJob.cpp:247-285).
- The kernels and the code that drives hdUcr do not mention volumes (search of src/core/styleKernels.metal and src/hydra/baseRenderer.cpp). The whole scene index is handed to hdUcr (src/hydra/baseRenderer.cpp:188-196).

### Inferences
- [judgement] The styles do not stylize a painted volume: it lies over the result at 70 %. If hdUcr also renders the volume, the smoke would be there twice.
- [judgement] Overlap in names is real (hatching, halftone, gouache, watercolor). A volume hatching style should be told apart in the docs: marks tied to the smoke, any platform, any host, against a screen filter on Metal.
- [judgement] The only idea worth carrying over is smoothing the direction field with a structure tensor. `alongAt` uses a plain gradient, which has no direction in flat areas (src/core/volumePaint.cpp:626-627 returns zero there).
- [judgement] A scene index filter for holds would hold the volume's file, but carried strokes also depend on frame time through `PlaceBook`, so both must see the held time.

### Gaps
- hdUcr is not in this repository. Whether it draws volumes was not checked.

## How can a new style be tried without Hydra?

### Takeaway
`spikes/painted_volumes` is a small program that links the core and writes PNGs from procedural smoke or any .vdb. A new style there is one function in `ways.cpp`. It has older copies of the tone map and shapes, so finished code has to move to the core.

### Cited Findings
- Build and run (spikes/painted_volumes/README.md:32-63):
  ```
  cmake -S spikes/painted_volumes -B build-volumes -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_PREFIX_PATH=$HOME/deps/usd-26.11
  cmake --build build-volumes --target paint sequence
  mkdir -p pictures && ./build-volumes/paint pictures [file.vdb --palette smoke ...]
  ./build-volumes/sequence frames
  ```
- Each way of drawing is a function that returns `Drawn` (spikes/painted_volumes/ways.h:106-132), called from spikes/painted_volumes/paint.cpp:96-146.
- Its own tone map and shapes are spikes/painted_volumes/tone.cpp and shapes.cpp. Its `Field` has a `slope` that the core's lacks (spikes/painted_volumes/shapes.h:37-42).
- Smoke: a procedural puff of balls with a stem, 118 x 203 x 126 voxels, with density and temperature, and velocity for the sequence (spikes/painted_volumes/grid.cpp:149; grid.h:48-53). There is a rough variant. The README says it has no eddies (184-186).
- A real cloud of 49 x 34 x 33 voxels was tried; it is not in the repository.
- `sequence` measures flicker: how much of the smoke changes tone, and how much changes for one drawing only (spikes/painted_volumes/sequence.cpp:65-80).
- Recorded change of a pixel from one drawing to the next (spikes/painted_volumes/README.md:156-178): flat shapes 4.0 %; strokes at new places each time 10.6 %; at places that stay in the world 7.6 %; at places carried by `vel` 8.1 %.
- Recorded flicker of rough smoke with tones from three frames: from 9.8 % to 1.3 % in the spike (spikes/painted_volumes/README.md:138-151), and from 19 % to 2.5 % when drawn by usdrecord with the real renderer (message of commit d545b55, #58).
- "A drawing for every second frame is a look, not a cure" (spikes/painted_volumes/README.md:153): holding on twos did not lower the change between drawings.
- The other way without Hydra: tests/volume_test.cpp has helpers for a box, a ball and a frame (41-84), draws with the real core, and already tests persistence and tiles (671-810).

### Inferences
- [judgement] For styles built from the tone map (contours, hatching, dots, lost edges) prototype in a scratch copy of the volume test or directly in `Painter`, as the core has moved on since the spike.
- [judgement] The spike's puff is smooth. Flow lines, curls and scallops need a file with real eddies to be judged fairly.

### Gaps
- Whether the spike still builds against the present core was not tried.

## Which recorded constraints limit new styles?

### Takeaway
A new volume style must look the same in tiles, give the same picture when a frame is drawn again, keep to CPU code under BSD-3, and stay near 0.1 s a frame. SVG is the open flank: volumes are not exported at all.

### Cited Findings
- **Licence.** BSD 3-Clause (LICENSE; README.md:1363-1365). Reports treat GPL code as "study only" (reports/Artistic stroke rendering methods.md:29). No written rule against copyleft was found beyond that.
- **Patents noted.** reports/Painted volumes.md:174-192 names Pixar on coherent noise (US 8,760,466), Adobe, and Disney's OverCoat as things to watch.
- **Lines only.** "the owner's decision is lines only" for surfaces (reports/Painted volumes.md:134-135). Volumes were let in as outlines, flat shapes and carried strokes.
- **Areas need nothing new.** The spike found that "Areas of paint need nothing new in the rasterizer": strokes side by side fill a shape (reports/Painted volumes.md:201-224).
- **State.** `PlaceBook` is the only thing one frame has from another (src/core/places.h:1-2). A viewport reads the places file and does not write it (README.md:829-831).
- **Tiles.** Everything goes by the whole picture so that parts match (src/core/volumePaint.cpp:441; src/core/toneMap.cpp:264; test at tests/volume_test.cpp:765-787).
- **Order of frames.** Frames once drawn come out the same in any order (tests/volume_test.cpp:696-706).
- **Time.** 95 ms for flat shapes, 118 ms for strokes at 1414 x 1176 (commit 95bd5e4). `frames = 3` looks at the smoke three times (README.md:771-773).
- **Animation.** Strokes change about 4 % a frame around still smoke at 2.5 degrees a frame (README.md:837-839). Oil streaks on lines are "for stills so far" (README.md:634-635); carried strokes avoid this through their brush id.
- **SVG and mirrors.** "Volumes are not in SVG files, and not seen in mirrors" (README.md:774). `renderSvg` never calls `addVolumes` (src/core/renderer.cpp:341-362).
- **Picture size.** All lengths are in pixels at a reference height (src/core/volumePaint.cpp:26).
- **Watercolor** lies under everything, whichever volume is nearer (README.md:764-765).

### Inferences
- [judgement] Styles made only of ink lines (contours, hatching, dots, flow lines) are the first volume styles that could go to SVG without losing much. That would be a selling point for them.
- [judgement] Styles without state (contours, lost edges, light, depth bands, screen halftone) are safe on farms. Marks tied to the smoke need places.

### Gaps
- The patent list comes from an earlier report in the repository and was not checked again.

## Which hooks exist for each candidate, what is missing, and how large is the work?

### Takeaway
Small and safe: light direction, contour stacks, lost edges, simplification controls, hand settings on carried strokes. Medium: hatching, stippling, flow lines, a mask field, depth bands, holds. Hard: scallops and curls, guide curves, true depth layers.

### Cited Findings
Facts behind the table are cited in the sections above; the "what exists" column repeats the main line.

| Candidate hook | What exists | What is missing | Rough size [judgement] |
|---|---|---|---|
| Light direction | `kLight` (src/core/paint.h:15), used once for smoke (src/core/toneMap.cpp:246) | Attribute, camera or world space, use in `look` | Small |
| Rim light | Normal at each sample (src/core/toneMap.cpp:223-233) | Extra term or field, cut, color | Small to medium |
| Light prim (UsdLux) | Reading from the scene index (src/hydra/lineStyle.cpp:42-49), dirtying pattern (lineStyleSceneIndexPlugin.cpp:134-186) | Relationship, transform, dirtying, tests | Medium |
| Hatching, short marks | Places, direction, clipping by tone (src/core/volumePaint.cpp:442-534, 605-754) | Open ground, density by tone, hand settings kept, cross direction | Medium |
| Hatching, long even lines | Direction field (618-628) | Even spacing, seeds that hold over frames | Medium |
| Stippling | Places with stable ids | Density by tone, more than 4 per square (74-77), dot mark | Medium; small if on a screen grid (halftone) |
| Flow lines | Velocity up to 64 a side, midpoint step (537-552), projection (83-110), `clearOn` | Tracing, spacing, hiding, velocity for other fills (src/hydra/volume.cpp:187), stand-in without velocity | Medium |
| Contour stacks | `findBorders` at any level (src/core/shapes.h:52), concentric loop in `_fill` (864-906) | Choice of field, count and spacing, drawing as lines with a hand | Small |
| Scallops and curls | Borders, tangents | Lobes from curvature, templates, identity over frames; curl from velocity | Large |
| Depth layers, tinted bands by depth | Mean depth (src/core/toneMap.cpp:317-319) | Depth cuts in world units, colors per band | Small to medium |
| Depth layers, true overlaps | Marching loop (src/core/toneMap.cpp:290-306) | Entry depth or slices, shapes per layer, order slots | Medium to large |
| Open and lost edges | `_addBorders` with `isOff` (src/core/volumePaint.cpp:926-955) | A test by lit, contrast to the neighbour tone, or facing; ends as `kEndPoint` so that they taper; a limit that does not flip from frame to frame | Small |
| Least shape size, simplification | `kLeastArea` (28-29), `withoutSpecks`, `npr:volume:smooth` | Attributes; polygon or curve simplification of borders | Small; medium with angular shapes |
| Facets | Border loops, normals per sample | Mean normal field, clustering, holding over frames | Medium to large |
| Mask field | Path of heat from file to shapes | Name, member, accumulation, what it drives | Medium |
| Region prim | Scene index reading | Relationship, shape test per sample, falloff | Medium |
| Guide curves | Nothing: no curves in the delegate (src/hydra/renderDelegate.cpp:58-68) | Reading curves, projecting, spreading a direction field | Medium to large |
| Held frames | Reading a file at a time offset (src/hydra/volume.cpp:54-67); smear filter as a pattern | Held time for file, places and perhaps camera; attribute | Medium |
| Hand settings on carried strokes | `drawByHand` runs after volumes (src/core/renderer.cpp:313-317) | `paintOf` strips them (757-790) | Small |
| More controls in the panel | `VOLUME_FIELDS`, editors | `smooth`, `strokes`, `frames`, `heatCuts` | Small |

### Inferences
- [judgement] A sensible first package is one that shares plumbing: light direction, least area, contour count and spacing, lost edges by light. All are without state, and none changes the default picture.
- [judgement] A second package is "marks": pull the tracing loop out of `addStrokes`, let density follow tone, keep hand settings. That gives hatching, stippling and dry-brush looks from one piece of code.
- [judgement] A third is "layers and normals": accumulate entry depth and mean normal. Rim light, depth bands, facets and later scallops all build on it.
- [judgement] For lost edges the outline's present cuts end as `kEndHidden`, since a surface makes them. `taper` is for "an end that nothing hides" (src/core/style.h:158), so a lost edge should end with `kEndPoint` to thin out.

### Gaps
- All sizes are estimates from reading. Nothing was prototyped.
- How each candidate holds in animation is unknown until it is run through a flicker test like the spike's `sequence`.
