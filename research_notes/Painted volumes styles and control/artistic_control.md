# Artistic control of painted volumes

How artists can steer stylized (NPR) rendering of smoke, clouds and fire, and how each control could be written as USD scene data. Researched 30 December 2026. Nothing was built.

**How far each source was read.** Every citation carries a tag:

- `[read]`: I opened the paper, patent or documentation page and read the relevant part.
- `[abstract]`: only an abstract or project page was opened.
- `[snippet]`: only a search result was seen. Treat as a pointer, not as proof.
- `[inferred]`: my own conclusion. No source says it.

Statements about the present renderer come from the sibling note [renderer_hooks.md](renderer_hooks.md), which read the code. All attribute names not in the present schema are proposals.

## Catalogue: which control methods exist, and how do they compare?

### Takeaway
Most useful methods reduce to one operation: **change a scalar before it is cut into tones**. A light, a painted highlight, a rim, a control sphere, a mask grid and a distance ramp all add to or scale the same per-pixel (or per-sample) number, so one mechanism serves outlines, flat shapes and strokes alike.

### Cited Findings
Sources for each row are in the sections below (column "§"). The columns "Stable", "Cost" and "As USD data" are `[inferred]` unless the section cites a source.

| # | Method | The artist… | It changes | Works by | Stable in motion | Interaction cost | As USD data | § |
|---|---|---|---|---|---|---|---|---|
| 1 | Placed light | places or turns a light | where all tones lie | tone from that direction, not the fixed one | yes, tones slide with light or smoke | very low, one object | `rel` to a UsdLux light, or a vector plus a space token | 1 |
| 2 | Tone offset, painted (Todo) | paints light or dark areas on key frames | one tone border, locally | scalar offset added before the threshold | on surfaces yes; blended key frames make shapes fade out and in | medium, minutes to hours a shot | extra VDB float grid | 1 |
| 3 | Tone offset, by placed shape (Shading Rig) | places a shape, sets bend, bulge, sharpness, keys it | the same | the same offset, from a formula | better: the shape itself moves | low to medium | sphere, box or capsule prim with an API schema | 1 |
| 4 | Stylized highlight | drags, turns, splits, squares a highlight | highlight only | transforms applied to the highlight's vector field | yes, it can be keyed | low | a placed shape with a "highlight" color | 1 |
| 5 | 2D ramp (X-Toon) | paints a small image, or two ramps | colors by tone *and* depth, angle, focus or speed | second lookup axis | yes, smooth in the attribute | low | second color array, axis token, range | 1 |
| 6 | Shape detail blend (X-Toon) | one slider | how much relief shows inside the shape | mix of true and very smooth normals | yes | very low | one float | 1, 2 |
| 7 | Painted sphere (style transfer function) | picks or paints a ball | color by facing, and by density | lookup by view-space normal | yes; light turns with the camera | very low | asset path to a picture | 1 |
| 8 | Programmable beams | sets colors along a beam, bends it | light shafts | beams with free shading functions | yes | medium | curves with color primvars. Patented | 1 |
| 9 | Fit volume or light to painted views | paints over some views | emission, scattering, density, or the light | tomography-like optimization | made for static volumes | medium, waits for a solve | new VDB grid as a result | 1 |
| 10 | Light and shadow linking | says which light reaches what | which object is lit by what | collections | yes | low | `UsdCollectionAPI` on the light | 7 |
| 11 | Emphasis (Cole) | clicks a focus point | detail, contrast, saturation, line density | one scalar field drives many effects | yes, if effects fade and do not switch | very low: one click, four numbers | `rel` to a prim, or a point, near and far | 2 |
| 12 | Shape simplification | one slider, or a mask | size of the smallest lobe, smoothness of borders | blur, curve flow, least area, open and close | blur yes; removal by size pops | very low | one float | 2 |
| 13 | Direction by elements (tensor field) | places a few direction handles | stroke and hatching direction | weighted sum of tensors, main eigenvector | yes, if handles are in 3D | medium | `BasisCurves`, or oriented Xforms | 3 |
| 14 | Strokes drawn by hand on form | draws single marks | exact marks | strokes attached to surface or to a field | on surfaces yes; free smoke has no surface | high | curves. Disney patent for some ways | 3 |
| 15 | Style parameters of strokes (Hertzmann) | sets sizes, lengths, curvature, jitter | overall hand | numbers for the stroke placer | depends on the placer | low, as presets | attributes of the style | 3 |
| 16 | Stamp or stroke maps with size and density | dials density, scale, direction, per shot | brush texture | points with strokes on them | yes, points stay | low | primvars or per-tone arrays | 3 |
| 17 | Region grade (control volume) | places a rod, sphere or box | density, color or tone inside it | signed distance and falloff, evaluated per sample | yes, it is in the scene | low | prim with an API schema, `rel` from the volume | 4 |
| 18 | Mask or paint grid | paints or computes a grid in another program | anything that takes a scalar | sampled beside density | yes, if carried with the smoke | medium, needs a DCC | `rel field:…` to an `OpenVDBAsset` | 4 |
| 19 | Cage or grid deformation of finished smoke | moves grid points or a cage | the silhouette | warp of the lookup | yes, with keyed cage | medium to high | done upstream | 4 |
| 20 | Target shapes, paths, motifs in the simulation | gives shapes, curves, small pictures | how the smoke moves | control forces | yes | high: simulation again | done upstream | 4 |
| 21 | 2D drawing drives 3D effect | draws masks or cards | shape and rhythm | drawn mask feeds a simulation or a card | as drawn | high | cards, curves, masks | 4 |
| 22 | Held frames, stepping | sets 1, 2, 3, 4 per element | the rhythm | time is rounded | it hides flicker by design | very low, one integer | attribute, or value clips | 5 |
| 23 | Boil amount | one slider | how much the hand trembles | seed changes at a set rate, or synthesis keeps part of the last frame | it is the instability, metered | very low | one or two floats | 5 |
| 24 | Fit settings to a picture | drops a reference | palette, cuts, perhaps light | palette and histogram steps, small search | same as the settings it finds | very low | writes plain attributes | 6 |
| 25 | Presets, galleries | picks a look, then edits | everything | saved settings; guided search | yes | very low | references, variants | 6 |

### Inferences
- `[inferred]` The renderer's tone is `lit`, a mean along the ray, cut by `npr:volume:cuts`. The general form is `tone(pixel) = mean over the ray of [ lit(x) + sum of offsets_i(x) ]`, then blur, then cut. Rows 1 to 3, 11, 17 and 18 are all special cases.
- `[inferred]` Offsets belong **before the blur**, so that artist shapes get the same rounded, drawn border as the smoke's own.
- `[inferred]` Every control has an anchor, and artists should be able to tell which it is: the picture, the camera, the world, the volume's own space, or the moving smoke. Most disappointments with a control in motion come from a wrong anchor.

### Gaps
- No source compares these methods on volumes. The comparison is mine.

## 1. How can light and tone be placed and edited by hand?

### Takeaway
The best documented idea is Todo's: leave light and normals alone and add an offset to the shading value before the threshold. Its successor replaces painted offsets with a few movable parametric shapes, which interpolate better between key frames and suit smoke better, since smoke has no surface to paint on.

### Cited Findings

**Paint the shading: Todo, Anjyo, Baxter, Igarashi 2007** — [PDF](https://www-ui.is.s.u-tokyo.ac.jp/~takeo/papers/todo_siggraph2007_shading.pdf) `[read]`
- The artist paints with three brushes: a boundary brush (the border shall be here), an intensity brush (add or remove a little), and a smoothing brush.
- A scalar offset is added to the Lambert term L·N, and the sum is compared with the threshold. Lights and normals are not touched.
- For the boundary brush, the offset is fitted with radial basis functions so that the sum equals the threshold on the painted border. A slider limits how far the edit reaches.
- Offsets of key frames are blended linearly. Often a single offset for the whole shot is enough.
- The same method works for highlights (with H·N) and for continuous tone without a threshold.
- Speed was 6 to 20 pictures a second in 2007. A stroke took about 39 to 745 ms, in part for moving data to and from Maya.
- Animators of the studio got a 20-minute tutorial. Shots like those shown took a few hours. The authors say it is harder when camera or lights move strongly.

**Move the shading: Shading Rig, Petikam, Anjyo, Rhee 2021** — [supplement](https://lohit.dev/assets/papers/ShadingRig_TOG_Supplemental.pdf) `[read]`, [ACM record](https://dl.acm.org/doi/10.1145/3461696) `[snippet]`; the main paper was too large to open.
- An edit is a placed point with a radius and few parameters: anisotropy, sharpness, bend, bulge, rotation, normal smoothing, softness, gain. There are also mask edits.
- The rig is keyed against the light's direction and played back when the light changes.
- The supplement shows the flaw of Todo's linear blend: between two key frames a shape disappears and another appears. With parameters the shape travels.
- A master's thesis that rebuilt it gives the falloff as a Gaussian-like function of two warped coordinates, with anisotropy on the axes and sharpness in the exponent — [Huang 2022](https://nccastaff.bournemouth.ac.uk/jmacey/MastersProject/MSc22/04/EditableShading_MasterProj_YiyangHuang.pdf) `[read]`; the formula was garbled in text extraction, so check it before use.

**Stylized highlights: Anjyo and Hiramitsu 2003**
- Highlights can be translated, rotated, split and squared — as described in [Barla et al. 2006](https://maverick.inria.fr/Publications/2006/BTM06a/x-toon.pdf) `[read]`. The original was not opened. A follow-up of 2006 lets animators drag light and shade directly — [Google Research page](https://research.google/pubs/tweakable-light-and-shade-for-cartoon-animation/) `[snippet]`.

**Ramps with a second axis: X-Toon, Barla, Thollot, Markosian 2006** — [PDF](https://maverick.inria.fr/Publications/2006/BTM06a/x-toon.pdf) `[read]`
- The one-dimensional tone ramp becomes a picture: across is tone, down is "detail".
- Detail can come from depth, `D = 1 − log(z/zmin) / log(zmax/zmin)`; from distance to a focus point; from the angle to the viewer, `|n·v|^r`; from the highlight term; or from optical flow, so that fast things get less detail.
- This gives aerial perspective, receding shadows, back light, fading at the silhouette, and highlights whose softness depends on the tone.
- A separate slider blends true normals with those of a smoothed mesh, ellipse, cylinder or sphere. It flattens the inside and keeps the silhouette. The authors propose a painted, local weight as future work.
- It cost about 20 % more than plain toon shading.

**Style from a picture of a ball: Bruckner and Gröller 2007** — [report](https://www.cg.tuwien.ac.at/research/publications/2007/TR-186-2-07-02) `[read, in part]`
- A painted sphere, indexed by the normal as seen by the camera, stands for light and material. A transfer function chooses the sphere by data value, so dense and thin parts can have different styles. Spheres can be taken from artwork.

**Simple tone controls for smoke**
- McGuire and Fein 2006 give the tone steps as a one-dimensional texture for easy control, and add a gradient in the ambient tone from bottom to top — [PDF](https://faculty.digipen.edu/~gherron/references/References/NPR/mf-2006-toonsmoke.pdf) `[read, in part]`
- Ebert and Rheingans 2000 shift color towards the background with depth in the volume, with separate numbers for amount and rate — [Volume Illustration](https://userpages.cs.umbc.edu/ebert/npr/volillus.pdf), IEEE Visualization 2000 `[read, in part]`

**Light painted by goal**
- *Lighting with Paint* (Pellacini et al. 2007): the artist paints the wanted result, an optimizer finds the lights — [PDF](https://gfx.cs.princeton.edu/pubs/Pellacini_2007_LWP/lighting_with_paint.pdf) `[snippet]`
- Klehm, Ihrke, Seidel, Eisemann 2014: the artist gives target views of a **static** volume. A method related to tomography changes emission, scattering and extinction, or the surrounding light, to match, consistently from all views — [project page](https://publications.graphics.tudelft.nl/papers/456) `[snippet; page timed out, preprint refused access]`
- iCheat (Obert et al. 2008) stores edits of indirect light as scale and offset factors — [page](https://dcgi.fel.cvut.cz/publications/2008/obert-cgf-icheat/) `[snippet]`

**Art-directed beams: Nowrouzezahrai et al. 2011**, used on Tangled `[snippet]`
- Artists place and bend beams, give colors at points along them, and shape falloff with splines — [Disney page](https://studios.disneyresearch.com/2011/08/07/a-programmable-system-for-artistic-volumetric-lighting/) `[abstract]`, [US 9,396,580](https://patents.google.com/patent/US9396580) `[read]`

**Product controls**
- RenderMan's PxrStylizedLightControl (27.2) has a light rotation that ignores the scene's lights, a remap of the angle, a bend of normals towards the light, shadow lift, and jittered copies of the shadow for a drawn feel — [docs](https://rmanwiki-27.pixar.com/space/REN27/869007484.md) `[read]`
- Pencil+ 4 has up to 16 tone zones on one gradation bar with movable borders, and a **gradation offset map**: a texture that shifts the tone — [basic](https://docs.psoft.co.jp/pbm400x/en/latest/reference/Material_BasicSetting.html), [advanced](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Material_AdvancedSettings.html) `[read]`

### Inferences
- `[inferred]` Pencil+'s offset map and Todo's offset are the same idea, reached by a product and by research. That is good evidence that "shift the tone here" is the right primitive.
- `[inferred]` For smoke, use the Shading Rig form (placed shapes), not the brush form. A painted offset needs a surface that persists. A sphere in space needs none.
- `[inferred]` A useful rim needs no second light: `rim = (1 − |n·v|)^r`, added to the tone or given its own color. The present code computes the normal at every sample and drops it ([renderer_hooks.md](renderer_hooks.md)).
- `[inferred]` `lit` multiplies a shadow part and a facing part. One "form or shadow" slider that weighs them would move the look from lumpy relief to large shadow masses, at almost no cost.
- `[inferred]` X-Toon can be cut down to two color lists, near and far, an axis (`depth`, `height`, `focus`, `speed`) and a range. That keeps it numeric and needs no texture.
- `[inferred]` A light fixed to the camera and one fixed to the world are both right, for different shots. Offer both. With a world light the shadow array can be kept while the camera turns.

### Gaps
- "Kelvinlet" or similar warps of shading: I found no publication on them for NPR.
- Klehm's solver, grid sizes and timings could not be read.
- No paper was found on artist-placed highlights or shadows for toon-shaded **volumes**.

## 2. How can shape, simplification and level of abstraction be controlled?

### Takeaway
One scalar "how much detail here" that drives several effects together is well supported: it was shown with eye tracking to lead the viewer's gaze, and a focus point with four numbers was enough to use it. For smoke it should drive blur, smallest lobe and line density.

### Cited Findings

**Emphasis field: Cole, DeCarlo, Finkelstein et al. 2006** — [PDF](https://gfx.cs.princeton.edu/pubs/Cole_2006_DGI/cole06_stylizedfocus.pdf) `[read]`
- Emphasis is a scalar at every point, by one of four models: per object, by a focal plane, by a point in the picture, or by a point in 3D. The authors find the 3D point the most intuitive for scenes.
- Four numbers shape it: strongest and weakest emphasis, and where the falloff starts and ends.
- It drives eight effects: three on color (desaturate, fade, blur) and five on lines (texture, width, opacity, density, overshoot).
- Moving the point over time gives a stylized "focus pull".
- Line density is set by a buffer in which important lines are drawn wide and push out others. A yes-or-no test popped. A graded visibility over a 5 × 5 window fixed most of it.
- Study with 13 viewers and 18 scenes: emphasized places were looked at more (p < 0.001). Color emphasis worked better than line emphasis (p < 0.01), and both together worked best.

**Abstraction by importance**
- DeCarlo and Santella 2002 keep detail where recorded eye movements say people look, and simplify the rest — [PDF](https://www.eecs.umich.edu/courses/eecs498-2/papers/stylization-abstraction.pdf) `[snippet]`. A 2004 study found viewers drawn to places where detail was kept — [entry](https://isgwww.cs.uni-magdeburg.de/~stefans/npr/entry-Santella-2004-VIN.html) `[snippet]`

**Simplifying shapes**
- Kang and Lee 2008 combine mean curvature flow, which rounds shapes, with a shock filter, which keeps edges hard. A user mask slows or stops it locally — [entry](https://diglib.eg.org/handle/10.2312/CGF.v27i7pp1773-1780) `[snippet]`
- Flow-based filtering along a smoothed direction field gives cleaner region borders; the direction field needs only 2 to 3 passes — [Kang, Lee, Chui 2009](https://www.cs.princeton.edu/courses/archive/spr17/cos426/papers/Kang09.pdf) `[read, in part]`

**What productions do**
- Turning Red's clouds went away by breaking into smaller shapes, not by fading — [VFX Voice](https://www.vfxvoice.com/the-return-of-hand-drawn-and-stylized-effects-animation/) `[read]`
- The Wild Robot strips detail from shadow sides and adds texture in the key light — [befores & afters](https://beforesandafters.com/2025/01/10/if-you-want-a-painterly-bush-paint-the-bush/) `[read]`
- An EmberGen article on anime explosions advises simple shapes, thus larger voxels — [80.lv](https://80.lv/articles/making-anime-inspired-stylized-3d-explosions-with-jangafx-s-embergen) `[snippet]`

### Inferences
- `[inferred]` **One "detail" number** should set three things in step: tone blur, smallest area kept, and border simplification. They are the same wish, and set apart they fight each other.
- `[inferred]` Local detail can be cheap: compute a fine and a coarse version of the soft tone picture and mix them per pixel by emphasis. No blur with varying radius is needed.
- `[inferred]` Removing shapes by a hard area limit pops. Better: a shape near the limit shrinks to nothing (raise its cut as its area nears the limit), or keep a margin between appearing and vanishing.
- `[inferred]` Holes deserve their own switch, `keep`, `fill small` or `fill all`. Filled holes give the closed masses of poster and paper-cut looks. The operation is a component test on the inverse of the shape.
- `[inferred]` "Shadow side quiet, light side rich" is a rule worth building in: let detail depend on tone, not only on place.
- `[inferred]` Lobe language (round, scalloped, angular) is better as a style of the *border* than as a change of the volume: resample the closed border, then replace runs between concave points with arcs, or with straight pieces. Identity over frames is the hard part.

### Gaps
- No source was found that gives artists a "lobe shape" control for smoke outlines.
- Popping from area limits in moving smoke was not studied in anything I found.

## 3. How can flow, strokes and their direction be directed?

### Takeaway
Artists need direction handles in a few places, not a full painted field. Tensor fields are the right math, because strokes have no front or back. This helps stroke and hatching styles only; size and density of strokes by tone is the cheaper win.

### Cited Findings
- **Tensor field design** (Zhang, Hays, Turk 2007): each handle adds a basis field; the fields are summed with an input field such as image edges or curvature; unwanted singular points can then be moved or cancelled in pairs. Shown for van Gogh-like strokes, where handles repair places with weak image edges — [PDF](https://faculty.cc.gatech.edu/~hays/papers/tenflddesn.pdf) `[read, in part]`
- **WYSIWYG NPR** (Kalnins et al. 2002): the artist draws strokes on the model from one or more views. The system adapts number and position for other views, and four example strokes were enough to detail 8,000 edges. One building took under 15 minutes, a scene that relied on drawn detail about an hour. Short-stroke styles such as stippling did not work well — [PDF](https://gfx.cs.princeton.edu/pubs/Kalnins_2002_WND/wnpr-final.pdf) `[read]`
- **OverCoat** (Schmid et al. 2011): strokes painted in the view are placed in 3D by a scalar field around rough proxy shapes, along one level or across levels. Artists can also sculpt the field. Only static paintings were supported — [PDF](https://la.disneyresearch.com/wp-content/uploads/OverCoat-An-Implicit-Canvas-for-3D-Painting-Paper.pdf) `[read, in part]`. Patented, see "Patents".
- **Style as numbers** (Hertzmann 1998): threshold for repainting, smallest brush, number of brushes, size ratio, curvature filter, blur, shortest and longest stroke, opacity, spacing, color jitter. Four named styles are sets of these, and mixing two sets gives styles in between — [PDF](https://www.cs.princeton.edu/courses/archive/fall00/cs597b/papers/hertzmann98.pdf) `[read]`
- **Puss in Boots: The Last Wish**: points carry stamps or strokes; artists set density, scale and direction, and lower the effect in close-ups. For smoke, paint strokes were a pass of their own, and procedural noise was avoided — [befores & afters](https://beforesandafters.com/2023/01/11/heres-how-dreamworks-lent-a-whole-new-brand-of-stylized-look-and-feel-to-puss-in-boots-the-last-wish/) `[read]`
- **RenderMan hatching** has a mask that says where hatching appears, one input signal that drives density, a rotation step for each layer, and projection from a rest position — [docs](https://rmanwiki-27.pixar.com/space/REN27/869007420.md) `[read]`
- **Pencil+** keeps lines calm by taking their width from geometry (a size map), as opposed to a reduction in screen space — [docs](https://docs.psoft.co.jp/plb400w/en/4.0.5/reference/Line_BrushSetting.html) `[snippet]`

### Inferences
- `[inferred]` **Guide curves.** For a point x: `T(x) = w0 · d0 d0ᵀ + Σ wi(x) · ti tiᵀ`, where d0 is the renderer's own direction and ti the tangent of the nearest point on curve i. The stroke direction is the main eigenvector. It is smooth, has no sign problem, and falls back to today's result away from curves.
- `[inferred]` Evaluate it at the 3D place of each stroke, then project. Curves then hold under any camera. A curve drawn in the picture only holds for one camera.
- `[inferred]` The delegate accepts no curves at all today, so this is medium to large work ([renderer_hooks.md](renderer_hooks.md)).
- `[inferred]` Two short lists, stroke **size by tone** and **amount by tone**, would give "large calm strokes in shadow, small busy ones in light", the rule painters and The Wild Robot use. This is far less work than guide curves.
- `[inferred]` A "direction from" word (`form`, `flow`, `across`, `fixed angle`, `guides`) covers most needs in one setting.

### Gaps
- Whether artists would bother to author direction handles for smoke is unknown. I found no study.
- Brushes by example were left out on purpose, because of Adobe's patents.

## 4. How can artists work in the space of the volume?

### Takeaway
Placed control volumes are proven in production for realistic smoke and fit a renderer best: no new simulation, stable, and visible in the viewport. Everything that changes the motion or the voxels belongs upstream, in Houdini or a similar tool.

### Cited Findings

**In the renderer**
- **Raya and the Last Dragon**: lighters had to adjust shapes of finished smoke. Disney extended "Region Grades", a 3D grading function which they compare to RenderMan's rod light filter, to volumes, with a simple viewport tool to sculpt assets in a shot. A library of 92 variants of 15 assets was used in over 5,000 instances. The stated aim was that lighters need not ask the effects department on every shot — [PDF](https://media.disneyanimation.com/technology/publications/2021/the-atmosphere-of-raya-and-the-last-dragon.pdf) `[read]`
- **Rod light filter**: a rounded box with an edge zone, a falloff ramp, density, invert, and combine modes (multiply, max, min, screen) — [docs](https://rmanwiki-25.pixar.com/space/REN25/20415690.md) `[snippet for the details]`

**After the simulation**
- Pan and Manocha 2017 edit finished smoke by deforming its grid, so that mesh tools can be used — [Springer](https://link.springer.com/article/10.1007/s41095-017-0096-2) `[snippet]`
- Sato, Dobashi, Nishita 2018 place existing flows in a scene and blend their velocities at the borders — [abstract](https://history.siggraph.org/?p=114480) `[abstract]`
- Manteaux et al. 2016 cut out a moving feature of a **liquid**, then copy, scale, turn or retime it, without simulating again — [PDF](https://pub.ista.ac.at/group_wojtan/projects/2016_Manteaux_Sculpting/space-time-sculpting.pdf) `[read, in part]`

**In the simulation**
- Target shapes: Treuille et al. 2003 — [project](https://grail.cs.washington.edu/projects/smokeControl) `[snippet]`; Fattal and Lischinski, with a direct formula in place of an optimizer — [patent text](https://patents.google.com/patent/US7479963) `[read]`
- A faster optimizer (Pan and Manocha 2016) still took hours: 6.8 h for a 64³ grid and 40 steps — [paper](https://ar5iv.arxiv.org/html/1608.01102) `[read]`
- Paths: a 3D curve leads the smoke by a feedback loop — [Kim et al. 2006](https://diglib.eg.org/handle/10.2312/SCA.SCA06.033-042?show=full) `[snippet]`
- Motifs: Barnat et al. 2011 let the artist give small pictures of local shapes, such as stars or spirals, that the smoke forms again and again, or one sample texture for the whole. 2D only. They call it mid-level control, between solver numbers and target poses, and name Hokusai as the motive — [PDF](https://publications.ri.cmu.edu/storage/publications/pub_files/2011/5/5.pdf) `[read, in part]`

**Drawing leads**
- KPop Demon Hunters: 3D animation set the timing, 2D artists redrew flames as masks, and these drove stylized fire simulations — [Toon Boom](https://www.toonboom.com/?p=22128) `[read]`
- The Bad Guys: a tool places drawings in 3D, where they can also drive simulations — [VFX Voice](https://www.vfxvoice.com/the-return-of-hand-drawn-and-stylized-effects-animation/) `[read]`
- Houdini's stylized fire has very few controls: a threshold for size, a ramp for color, and a switch for held frames — [docs](https://www.sidefx.com/docs/houdini/shelf/spyro_stylizedfire.html) `[read]`

### Inferences
- `[inferred]` **Region edit**: a sphere, box or capsule with a soft edge that adds to tone, scales density, adds to heat, and changes detail. Weight `w(x) = 1 − smoothstep(−s, 0, sd(x))`, with sd the signed distance in the shape's own space.
- `[inferred]` Two ways to evaluate it. **Per sample** along the ray is right for overlapping billows. **Once per pixel**, at the mean depth the renderer already has, needs no change in the ray loop but bleeds between overlapping layers. Per sample is the better goal. A density edit must be per sample anyway, and must also reach the shadow array.
- `[inferred]` Negative density scale cuts holes or trims a silhouette. This gives most of what "sculpting" is asked for, without touching the file.
- `[inferred]` **Mask grid**: any extra float grid, read like heat. It allows painted, simulated or computed masks (age, speed, distance to an actor) and moves with the smoke if the simulation carried it.
- `[inferred]` Region edits come first, since they need no other program. The grid is the way in for effects artists. Both end in the same offset.

### Gaps
- The exact math of Disney's Region Grades is not in the two-page paper.
- I found no published use of control volumes for *stylized* smoke.

## 5. How can time be controlled?

### Takeaway
Stepped timing is the cheapest strong control, and productions set it per shot or element, not for the whole film. Boil should be a chosen amount, not a side effect: a study showed that viewers can tell its levels apart.

### Cited Findings
- **Stepping per shot.** Puss in Boots was mostly on ones. Action moments changed to twos, fours or whatever suited the shot — [befores & afters](https://beforesandafters.com/2023/01/11/heres-how-dreamworks-lent-a-whole-new-brand-of-stylized-look-and-feel-to-puss-in-boots-the-last-wish/) `[read]`. Spider-Verse had particles and debris on twos — [VFX Voice](https://www.vfxvoice.com/the-return-of-hand-drawn-and-stylized-effects-animation/) `[read]`
- **In a tool.** Houdini's stylized fire holds every other frame behind one switch — [docs](https://www.sidefx.com/docs/houdini/shelf/spyro_stylizedfire.html) `[read]`
- **Boil amount.** *Color Me Noisy* (Fišer et al. 2014) makes the perceived temporal noise a control. In tests its levels could be told apart, and eye strain was reduced — [project page](https://dcgi.fel.cvut.cz/~sykorad/cmn.html) `[abstract]`
- **Coherence has a price.** Flatness, motion that follows the scene, and continuity over time pull against each other — [Bénard et al. 2011](https://diglib.eg.org/handle/10.1111/v30i8pp2367-2386) `[snippet]`
- **Key frames.** Keyed offsets blend badly, keyed shapes blend well — [Shading Rig supplement](https://lohit.dev/assets/papers/ShadingRig_TOG_Supplemental.pdf) `[read]`
- **Fades, not switches.** Cole et al. and Kalnins et al. both fade marks in and out near a threshold to avoid popping — links in sections 2 and 3 `[read]`
- **USD value clips** map stage time to clip time by a piecewise linear curve, per prim and its descendants. Jumps are allowed — [docs](https://openusd.org/release/api/_usd__page__value_clips.html) `[read]`. References and sublayers can shift and scale time — [glossary](https://openusd.org/release/glossary.html) `[read]`

### Inferences
- `[inferred]` `hold = n` with a phase: `t' = phase + n · floor((t − phase) / n)`. Different phases for different volumes keep a scene from ticking in step.
- `[inferred]` **What is held matters.** If only the smoke is held while the camera moves, the drawing slides correctly in space but its strokes change each frame. If the whole drawing is held, it sticks to the screen. Default: hold the smoke and its marks, let the camera move.
- `[inferred]` Holds can be written today with value clips or an edited `filePath` curve, but that is work for a pipeline person. One integer attribute is what artists will use. It must be animatable, since productions change it within a shot.
- `[inferred]` **Boil** as two numbers: how strongly outlines tremble and how many drawings share one hand. The renderer has hand settings for lines already.
- `[inferred]` **Tone hysteresis** (a tone changes only when it passes the cut by a margin) needs the frame before, which breaks the rule that a frame can be drawn alone. `npr:volume:frames = 3` reaches a similar calm without that. Prefer it.
- `[inferred]` All settings that are numbers can be keyed by USD time samples. Counts (number of tones) cannot be blended. To go from three tones to two, move a cut until its band is empty.

### Gaps
- *Color Me Noisy*'s control and test numbers are behind a paper I did not open.
- No study on preferred frame holds for smoke was found.

## 6. What do studies and studios say about which controls artists use?

### Takeaway
Direct, local, immediate controls win. Painting a goal and letting a solver find the settings did worst for novices. Many parameters are fine if they are saved as a style and only a few are touched per shot.

### Cited Findings
- **Direct beats goal painting.** Kerr and Pellacini compared direct light parameters, indirect dragging of shadows and highlights, and painting the goal. Painting was more cumbersome than both others, for novices on simple tasks — [report](https://digitalcommons.dartmouth.edu/cs_tr/318) `[abstract]`. One reason given is that people sketch goals and do not paint them exactly — [record](https://history.siggraph.org/?p=108784) `[snippet]`
- For materials, sliders in physical and in perceptual terms did equally well for novices, provided that the picture answers at once — [Kerr and Pellacini 2010](https://sciweavers.org/node/156544) `[snippet; the page cuts off the result]`
- **Local mapping is liked best.** MNPR (watercolor, oil, charcoal in Maya) offers presets, global numbers, and painted local control. It was tested by 20 experienced artists and engineers over 245 hours in sum — [project page](https://artineering.io/publications/mnpr) `[abstract]`. Most preferred the painted, mapped control, because it is local and feels like painting; it may also be the slowest — [paper](https://inria.hal.science/hal-01814332/document) `[snippet]`. The [raw answers](https://researchdata.ntu.edu.sg/dataset.xhtml?persistentId=doi%3A10.21979%2FN9%2FXYZZVF) are public.
- **Keying is a hurdle.** For Shading Rig, a studio's technical artist liked that shadows are fixed before rendering, not in post, but warned that lighting artists do not animate, so it is unclear whose job it is. Some students found keying many parameters tedious. The feedback was informal, from 11 people — [supplement](https://lohit.dev/assets/papers/ShadingRig_TOG_Supplemental.pdf) `[read]`
- **Many settings, few touched.** Cole et al. have 36 numbers and find that no burden, since they are saved as a named style. Per shot the artist picks a focus model, clicks a point and sets four numbers — [PDF](https://gfx.cs.princeton.edu/pubs/Cole_2006_DGI/cole06_stylizedfocus.pdf) `[read]`
- **Four tests for a style parameter** (Hertzmann): it means something visible, it acts the same on different pictures, it does not make results jump, and it does not disturb the others — [PDF](https://www.cs.princeton.edu/courses/archive/fall00/cs597b/papers/hertzmann98.pdf) `[read]`
- **What film lighters asked for in volumes**, in order: match how artists already think, cover everything from physical to invented, fit the pipeline, be programmable — [US 9,396,580](https://patents.google.com/patent/US9396580) `[read]`
- **Dial it back per shot.** DreamWorks gave downstream departments controls to lower stylization, for example in close-ups — [befores & afters](https://beforesandafters.com/2023/01/11/heres-how-dreamworks-lent-a-whole-new-brand-of-stylized-look-and-feel-to-puss-in-boots-the-last-wish/) `[read]`
- **Reuse parts of a look.** Pencil+ saves tone positions and tone colors as separate groups that can be applied to many materials — [docs](https://docs.psoft.co.jp/pbm400x/en/latest/reference/Material_BasicSetting.html) `[read]`
- **Search by picking.** *Sequential Gallery* shows a grid of results; each pick guides the next grid. Its user study was small and preliminary — [arXiv](https://arxiv.org/pdf/2005.04107) `[read, in part]`. *Design Adjectives* learns a word from examples and offers it as a control — [PDF](https://techmatt.github.io/pdfs/designAdjectives.pdf) `[snippet]`

**Fitting settings to a reference**
- WISE (2022) writes classic effects (XDoG, cartoon, watercolor, oil) as differentiable filters and fits their settings to a picture with Adam, 1,000 steps. A plain pixel difference (L1) gave the best match. But the reference must show **the same scene**: there it is made by another, network-based style transfer — [paper](https://ar5iv.labs.arxiv.org/html/2207.14606) `[read]`

### Inferences
- `[inferred]` The studies fit together: goal painting fails when a *solver* interprets the paint, and mapped painting succeeds because the paint *is* the parameter. So a region edit should set a value directly. It should not ask the machine to find a light.
- `[inferred]` **Fitting without a network, for an unrelated reference:** (1) cluster its colors into as many as there are tones, sorted by lightness; (2) take the share of area of each; (3) set the cuts so that the smoke's tones cover the same shares. That is a sort and a small clustering, done in one step, and it can be explained to the user. Light direction and detail can be a grid of thumbnails to pick from.
- `[inferred]` **Fitting to a paint-over of the same frame:** few numbers (light direction, cuts, detail, strength), a search without gradients on a small picture. The ray march is only needed again for light and strength.
- `[inferred]` Fitted cuts must be written as fixed numbers. If they are found anew per frame, the tones flicker, as `strength = 0` does today.
- `[inferred]` Two or three **macro sliders** ("simple to rich", "calm to wild", "flat to deep") over plain attributes keep the panel short. They should write the plain values, so nothing is hidden.

### Gaps
- MNPR's ratings per level were not seen. The preference for mapped control rests on a search summary of the paper.
- No numbers were found on how many sliders production artists really touch.

## 7. How can these controls be written in USD, and what do other tools offer as models?

### Takeaway
USD has all the parts: relationships from the volume to lights and shapes, extra fields for masks, collections for linking, inherited attributes for overrides, and variants for looks. The main obstacles are on the delegate's side, which reads no lights and would draw helper shapes as objects.

### Cited Findings
- **Volume and fields.** A volume finds its grids by relationships named `field:…`; the name is free and can differ from the grid's name in the file. One file can hold several fields — [UsdVol](https://openusd.org/release/api/usd_vol_page_front.html) `[read]`
- **Light linking and shadow linking** are two collections on the light. By default a light reaches everything — [UsdLuxLightAPI](https://openusd.org/release/api/class_usd_lux_light_a_p_i.html) `[read]`
- **Light filters** are prims with a transform and inputs, named by the light's `light:filters` relationship, and have a collection of their own that limits what they act on — [UsdLuxLightFilter](https://openusd.org/release/api/class_usd_lux_light_filter.html) `[read]`
- **Shadow controls that are not physical** exist as a standard: enable, color, distance, falloff, falloff gamma — [UsdLuxShadowAPI](https://openusd.org/release/api/class_usd_lux_shadow_a_p_i.html) `[read]`
- **In Hydra**, `HdsiLightLinkingSceneIndex` turns the collections into categories on lights and geometry. It leaves out scenes that come through the old `UsdImagingDelegate`, and nested point instancers — [HDK docs](https://www.sidefx.com/docs/hdk/class_hdsi_light_linking_scene_index.html) `[read]`
- **Collections** list prims by relationship or by a path expression — [UsdCollectionAPI](https://openusd.org/release/api/class_usd_collection_a_p_i.html) `[read]`
- **Inheritance.** Only authored primvars with constant interpolation go down to children, and the child's own value wins — [UsdGeomPrimvarsAPI](https://openusd.org/release/api/class_usd_geom_primvars_a_p_i.html) `[read]`
- **Curves** carry points, widths, optional normals (then they are ribbons) and values along their length — [UsdGeomBasisCurves](https://openusd.org/release/api/class_usd_geom_basis_curves.html) `[read]`
- **Purpose `guide`** marks geometry that is drawn only when guides are asked for — [glossary](https://openusd.org/release/glossary.html) `[read]`

**Models in other tools**
- RenderMan Stylized Looks: a control node per object or for the whole scene, display filters that do the drawing, stacked line filters, stylization driven by a light's beam, and export of the inner pictures — [docs](https://rmanwiki-26.pixar.com/space/REN26/19661559.md) `[read]`. The page does not mention volumes.
- Its line node has a mask by region and a choice between procedural and connected distortion — [docs](https://rmanwiki-27.pixar.com/space/REN27/869007361.md) `[read]`
- Blender Line Art takes a light object for light contours and cast shadows, can keep only lines in lit or in shaded parts, and can join contours into closed shapes for filling — [manual](https://docs.blender.org/manual/en/dev/grease_pencil/modifiers/generate/line_art.html) `[snippet; the page refused access]`

### Inferences
- `[inferred]` A possible form. All new names are proposals:

```usda
def Volume "Smoke" (prepend apiSchemas = ["LineVolumeAPI"])
{
    rel npr:volume:light = </Lights/Key>            # wins over the next line
    vector3f npr:volume:lightDirection = (-0.55, 0.62, 0.56)
    token npr:volume:lightSpace = "camera"          # or "world"
    float npr:volume:detail = 0.5                   # 0 poster, 1 all there is
    int npr:volume:hold = 2                         # can be keyed
    color3f[] npr:volume:farColors = [...]          # second ramp
    token npr:volume:farBy = "depth"                # depth, height, focus
    float2 npr:volume:farRange = (10, 60)
    rel npr:volume:edits = [</Edits/WarmCore>, </Edits/Quiet>]
    rel field:tone = </Smoke/toneMask>              # extra grid, added to the tone
}

def Sphere "WarmCore" (prepend apiSchemas = ["LineVolumeEditAPI"])
{
    uniform token purpose = "guide"
    double radius = 2
    float npr:edit:softness = 0.6
    float npr:edit:tone = 0.35       # added before the cut
    float npr:edit:density = 1       # factor, 0 cuts a hole
    float npr:edit:detail = 0        # added to the detail
}
```

- `[inferred]` Put the relationship on the volume, not on the edit. Order and set are then clear, a layer can replace the list, and `npr:volume:` values are inherited by all volumes below, as today.
- `[inferred]` An edit's place, turn and size are its transform. It can be keyed, parented to a character, or constrained, all without new code.
- `[inferred]` The delegate must keep edit shapes out of its surfaces, or they get outlines and hide smoke. `purpose = "guide"` helps only in hosts that hide guides. The API schema should be the test.
- `[inferred]` For a distant light only the turn matters. For a sphere light the direction differs per voxel, which the shadow loop can take. Color and intensity should be ignored at first, since a tone is one number.
- `[inferred]` Light linking adds little for a single volume with one named light. Leave it until several lights work.
- `[inferred]` Variants suit whole looks, and references are what the six present looks use. A shot's own changes (light, edits, hold) then sit in a stronger layer, untouched when the look is swapped.

### Gaps
- Whether usdcc sends guide-purpose prims and their custom attributes to the delegate was not checked.
- Collection names (`lightLink`, `shadowLink`) are not on the page I read. They appear in a search result only.

## 8. Patents

### Takeaway
Two active Disney patents touch methods in this list: user-made radiance functions on photon beams, and strokes placed in 3D by a scalar field. Lights, control shapes, ramps and holds did not turn up in what I saw, but no systematic patent search was made. This is not legal advice.

### Cited Findings
| Patent | About | Status by source |
|---|---|---|
| [US 9,396,580](https://patents.google.com/patent/US9396580) `[read]` | Disney. Photon beams, a target look from the user and a user-supplied function for radiance | Google lists it as active, adjusted expiry 10 October 2034 |
| [US 8,988,461](https://patents.google.com/patent/US8988461) `[read]` | Disney and ETH, OverCoat. The user gives 2D strokes and selects an object in a scalar field; stroke depth is found from the field, without changing the object | Google lists it as active until 15 April 2033 |
| [US 7,479,963](https://patents.google.com/patent/US7479963) `[read]` | Yissum. Smoke driven to target shapes by a direct formula | Expired for unpaid fees |
| [US 9,076,258](https://image-ppubs.uspto.gov/dirsearch-public/print/downloadPdf/9076258) `[snippet]` | Stylizing animation by example | Not checked |
| [US 8,791,942](https://image-ppubs.uspto.gov/dirsearch-public/print/downloadPdf/8791942) `[snippet]` | 2.5D cartoon models | Not checked |
| [US 8,760,466](https://patents.google.com/patent/US8760466) `[snippet]` | Pixar, coherent noise. Known before | Not checked again |
| US 9,852,523 and US 9,870,638 | Adobe, synthesis from examples. Known before | Not checked again |

### Inferences
- `[inferred]` Letting artists draw strokes in the viewport that find their depth in the smoke is what US 8,988,461 is about. Guide curves modelled in 3D, which only turn the renderer's own strokes, are a different thing. Have it looked at before building the first.
- `[inferred]` Color and cut fitting by clustering and area shares makes no picture from patches of an example, which is what the known Adobe patents are said to cover.

### Gaps
- Whether Shading Rig or Todo's method is patented was not searched.

## 9. Ranking: which ten controls give the most for the least?

### Takeaway
Build four things first: a placeable light, one detail number, held frames, and region edits. They add about five settings to the volume and one small helper prim, and they improve outlines, flat shapes, strokes and every later style that starts from the tone map.

### Cited Findings
The ranking is my judgement `[inferred]`. It rests on the evidence above and on the work estimates in [renderer_hooks.md](renderer_hooks.md). "All styles" means every style made from the tone map.

| # | Control | Range it opens | New settings | Work | Helps | Main evidence |
|---|---|---|---|---|---|---|
| 1 | **Placeable light** (vector or light prim, camera or world) | Back light, under light, dusk, menace; matches the scene's key | 2 to 3 | Small as a vector, medium as a prim | All styles | RenderMan's own light rotation; the light is fixed today |
| 2 | **Region edits** (tone, density, detail in a soft shape) | Highlights and shadows by hand, trimmed silhouettes, quiet corners | 1 on the volume, 4 on the shape | Medium | All styles | Disney Region Grades, Shading Rig, Todo |
| 3 | **Detail** as one number (blur, least area, border) | From poster to rich | 1 (in place of `smooth`) | Small | All styles | Cole, X-Toon, Hertzmann |
| 4 | **Hold** with phase | Drawn rhythm; hides flicker | 1 to 2 | Medium | All styles, in motion | Puss in Boots, Spider-Verse, Houdini |
| 5 | **Second ramp** by depth, height or focus | Aerial perspective, glow from below, fade to paper | 3 | Small to medium | All styles with color | X-Toon |
| 6 | **Form, shadow and rim weights** | Relief, masses, or a lit edge | 2 | Small to medium | All styles | X-Toon's angle axis; the normal is computed already |
| 7 | **Focus** (a point or prim, near and far) | Leads the eye; focus pull | 2 to 3 | Small after 2 and 3 | All styles | Cole's eye tracking |
| 8 | **Palette and cuts from a picture** | Any reference as a start | 0, a button | Small, in the panel | All styles with color | WISE in spirit; own proposal |
| 9 | **Mask grid** (`field:tone`) | Whatever an effects artist can compute | 1 | Medium | All styles | Pencil+ offset map, MNPR mapped control |
| 10 | **Stroke size and amount by tone**, then **guide curves** | Painter's hierarchy; directed sweep | 2, then 1 | Medium, then large | Strokes and hatching only | The Wild Robot, Zhang et al. |

### Inferences
**Suggested minimal set** `[inferred]`:

1. `light` (relationship) with `lightDirection` and `lightSpace` for those without a light prim
2. `detail`
3. `hold`
4. `edits`, with one helper schema of four numbers: `softness`, `tone`, `density`, `detail`

Second package: the second ramp, the rim, focus, and the palette button.

**Better for all styles:** 1 to 9. They act on the tone map or on time, before any mark is made. **Better for one family only:** 10.

**Rules worth keeping:**

- Each setting's default gives today's picture.
- Edit before the cut, and before the blur.
- Prefer shapes that move over masks that blend.
- Fade near a threshold, do not switch.
- Say what every control is anchored to.
- Looks hold many numbers, shots hold few. Keep `light`, `edits` and `hold` out of the looks.
- Answer at once. Todo, Cole and the slider studies all credit immediate feedback. Edits that only change the cut or the color should not march the volume again.

**Leave out for now:** goal painting with a solver, painted brushes over smoke, cages, target-driven simulation, brushes by example. The first did badly in a study, the next would need a surface or touches a patent, the following two belong upstream, and the last is patented.

### Gaps
- None of the ten was tried. Range and work are estimates.
- How region edits look when smoke streams through a still shape is the first thing to test. The tone may seem painted on the air. An option to carry the edit with the flow, or to parent it to a prim, may be needed.
