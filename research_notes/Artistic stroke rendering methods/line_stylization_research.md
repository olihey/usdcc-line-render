# Artistic stylization of feature lines from 3D models: academic methods

Researched 2026-12-26. Evidence tags used below:
**[full]** = read in the paper's own text. **[abstract]** = abstract, project page or search extract only. **[2nd]** = described by another paper, not checked at the source.
Speeds are as reported on the authors' hardware of the time. Patent dates and status are Google Patents' estimates, not legal advice.

## 1. Stroke systems: what did each add beyond a ribbon?

### Takeaway
The classic systems share one primitive (ribs along a path, i.e. a skeletal stroke) and differ in what is layered on it: anchored artwork and bend handling (Hsu & Lee), path clean-up plus composable modifiers (Northrup & Markosian), example-synthesised offsets and paper grain (WYSIWYG NPR), programmable chaining (Freestyle), 3D-embedded splats (OverCoat). The cheapest high-value ideas are the split into "base path + offset list + media model" and the paper-height transfer function.

### Cited Findings

**Skeletal strokes — Hsu & Lee, SIGGRAPH 1994 [full]**
- Idea: arbitrary vector artwork is the "ink", bent along a path. In: picture with a reference backbone, path, width. Out: vector outline. Anchors keep chosen features (e.g. ends) undistorted when the stroke is stretched. — [Hsu & Lee 1994](https://static.aminer.org/pdf/PDF/000/593/480/drawing_and_animation_using_skeletal_strokes.pdf); [search extract](https://history.siggraph.org/?p=119685)
- Corners: using plain normals makes the flesh wrinkle or fold back. Their model compresses the concave side to the centre of curvature. For polylines, ribs lie on angle bisectors and deformation is spread linearly between bisectors; mitre, bevel and round joints are defined. — [Hsu & Lee 1994](https://static.aminer.org/pdf/PDF/000/593/480/drawing_and_animation_using_skeletal_strokes.pdf)
- Limits: only adjacent segments affect each other, so overlap is not fully removed; the authors keep this on purpose so strokes can cross themselves. Under 0.5 s for a complicated stroke on a DECstation 5000. — [Hsu & Lee 1994](https://static.aminer.org/pdf/PDF/000/593/480/drawing_and_animation_using_skeletal_strokes.pdf)

**Fold handling after Hsu & Lee**
- Asente, "Folding Avoidance in Skeletal Strokes" (SBIM 2010) [abstract]: adjusts the skeleton/ribs before mapping; cannot fix every case. — [Adobe Research](https://research.adobe.com/publication/folding-avoidance-in-skeletal-strokes)
- **PATENT US 8,674,995 B1** (Asente, Adobe; priority 2009-04-14; listed Active, est. expiry 2032-02-11). Claim 1: find a contiguous region of crossing ribs and adjust them to remove all crossings, including moving a rib endpoint to where the envelope's interior edge self-intersects. — [Google Patents](https://patents.google.com/patent/US8674995)
- **PATENT US 8,941,661 B2** "Automatic corner generation" (Asente, Adobe; listed Active, est. expiry 2032-05-21). Abstract covers making a patterned corner tile from a side tile for a path with a corner. Claims not read. — [Google Patents](https://patents.google.com/patent/US8941661)
- Berio, Asente, Echevarria & Fol Leymarie, "Sketching and layering graffiti primitives" (Expressive 2019) [full]: the opposite choice. Each spine vertex gets two ribs in an oblique frame, so width may jump at a corner; folds are kept and rendered as deliberate self-overlap, damped by a falloff 1−exp(−α²/σ²), σ=π/4. The outline is smoothed *after* applying the stroke, because smoothing the spine first looks mechanical. Output is a set of non-intersecting vector paths. — [paper](https://www.doc.gold.ac.uk/autograff/post/papers/Berio-Expressive2019.pdf)
- StrokeStyles (Berio et al., ACM TOG 2022) [abstract]: decomposes font glyphs into strokes, then restyles them with constant-width skeletal strokes. It is glyph decomposition, not 3D line styling; the reusable part is stroke-level structure at junctions. — [Goldsmiths](https://research.gold.ac.uk/id/eprint/31944)

**Artistic Silhouettes — Northrup & Markosian, NPAR 2000 [full]** ([paper](https://www.cs.princeton.edu/courses/archive/fall00/cs597b/papers/artistic-sils-300dpi.pdf))
- Added a clean-up stage before styling: merge overlapping near-parallel segments (<1°), drop shorter adjacent duplicates, then link endpoints within 2 px and 45° into long paths.
- Ribs on angle bisectors, scaled for constant width, scale capped at 2x at sharp corners.
- Modifiers stack freely: taper, flare (f=√(1−t²)-type profile; formula is garbled in the text layer), user-made wiggle offsets, alpha fade, texture stretched over the length. Wiggle needs vertices every 2-3 px.
- Ends: a second taper style extrapolates past the endpoint as a rounded extension, which hides seams between strokes.
- Width from distance (whole object) and from depth inside the object (scaled between 1−S and 1+S).
- 2 to 10 fps on a Sun workstation. No frame-to-frame coherence.

**WYSIWYG NPR — Kalnins et al., SIGGRAPH 2002 [full]** ([paper](https://gfx.cs.princeton.edu/pubs/Kalnins_2002_WND/wnpr-final.pdf))
- Stroke = Catmull-Rom base path + **offset list** (parametric position along path, perpendicular pixel displacement). The list may run backwards and may contain breaks, so overdraw loops and gaps are representable; a function-valued ribbon cannot do this.
- Offsets synthesised by example: "rubber-stamping" by arc length, or a 1D Markov random field over 3-4 example strokes (video-textures style), giving each stroke a different offset list.
- Media model: paper is a height field h in [0,1]. Alpha is remapped by t(α)=p(α)h+v(α)(1−h), p=clamp(2α), v=clamp(2α−1). Tuned to scanned crayon and pencil. Very cheap; works on any semi-transparent mark.
- Texture lesson: 2D textures parameterised by length and width caused temporal artefacts when stroke length changed, so they used a 1D cross-section texture.
- "Halo" trims a stroke at an occlusion end. Long silhouettes: stylization is repeated or truncated.
- 3 to 20 fps on a 1.5 GHz Pentium IV, by scene.

**Freestyle / programmable style — Grabli et al., EGSR 2004; ACM TOG 2010 [abstract + 2nd]**
- User procedures select, chain, split, order and shade lines on a view map, so style can depend on scene properties. — [SIGGRAPH history](https://history.siggraph.org/?p=123112)
- One view-map edge may belong to several chains, which yields sketchy overlapping strokes; chaining rules at T- and Y-junctions are a style decision. — [Bénard & Hertzmann survey](https://arxiv.org/abs/1810.01175)
- Warning from the survey: smoothing each stroke independently breaks T-junctions (far stroke penetrates or detaches from the near one). Constrain or repair the ends. — [Bénard & Hertzmann survey](https://arxiv.org/abs/1810.01175)
- Blender's version exposes backbone stretcher (lengthens both ends), Bézier approximation (error parameter), Perlin 1D/2D and spatial noise, and "sketchy chaining" with N rounds; the manual notes rounds are pointless without random modifiers. — [Blender manual](https://docs.blender.org/manual/en/2.79/render/freestyle/parameter_editor/line_style/modifiers/geometry.html); [tabs page](https://docs.blender.org/manual/en/2.79/render/freestyle/parameter_editor/line_style/tabs.html) [search extracts]

**OverCoat — Schmid et al., SIGGRAPH 2011 [full]** ([paper](https://la.disneyresearch.com/wp-content/uploads/OverCoat-An-Implicit-Canvas-for-3D-Painting-Paper.pdf))
- Strokes are 3D centrelines embedded on level sets of a scalar field around the object, then projected and drawn as closely spaced brush splats. Marks can live off the surface.
- Overlap order: splats sorted by a shifted depth, so painting order wins locally and depth wins globally. Known defect: occasional popping when order changes.
- 70 to 610 ms per 720p view for 5k-24k strokes and 40k-452k splats. Needs an artist to paint; it does not style extracted lines.
- **PATENTS** on "3D drawing and painting system with a 3D scalar field": US 8,988,461 and US 8,952,984. Status and claims not checked. — [Justia](https://patents.justia.com/patent/8988461); [USPTO](https://image-ppubs.uspto.gov/dirsearch-public/print/downloadPdf/8952984)

**Stroke Pattern Analysis and Synthesis — Barla et al., Eurographics 2006 [abstract]**
- Groups strokes of a vector reference into perceptual elements, then grows new patterns by neighbourhood matching. Targets hatching, stippling and brush-stroke patterns, i.e. arrangements rather than the look of one line. Low relevance unless a "line" is built from small marks. — [CORE copy](https://core.ac.uk/download/50190175.pdf); [Eurographics DL](https://diglib.eg.org/handle/10.2312/CGF.v25i3pp663-671)

**Ribbons on one side of a contour — Willett et al. (Pixar), "Stylizing Ribbons", IEEE TVCG, 2023 online [full]** ([paper](https://research.pixar.com/docs/2023.Others.WGFMB.pdf))
- Separate inside and outside ribbons per contour, using curve normals solved to be consistent along the curve and across frames; offset edges are trimmed against the medial axis and at T-junctions.
- Styles shown: sponge textures, glow, width by camera distance, velocity-offset ink lines that are thicker when moving faster.
- Average per frame (488,712 polygons, 12-core Xeon): visibility 70 s, registration 9 s, normals 12 s, trimming 63 s. The authors say it had not been used in production.

**GPU stroke rasterisation — Ciallo (Ciao et al., SIGGRAPH 2024) [abstract]**
- Renders "vanilla", stamp and airbrush strokes on vector polylines. — [SIGGRAPH history](https://history.siggraph.org/?p=164148)
- Repository is **AGPL-3.0**; study only. — [GitHub](https://github.com/ShenCiao/Ciallo). The companion tutorial is CC BY-SA 4.0 (also share-alike) and suggests dot spacing proportional to dot radius rather than equal spacing. — [tutorial](https://shenciao.github.io/brush-rendering-tutorial/)

### Inferences
- A style library needs three independent layers: (a) path-level operators (chain, split, overshoot, multi-stroke), (b) displacement/width/pressure signals along arc length, (c) a mark model (outline, stamps, texture) composited through paper. Every system above fits this split.
- For corners, three behaviours should be selectable: split the stroke at the corner, mitre/round with capped ribs, or keep the fold. The Adobe claim targets removal of *all* rib crossings by moving endpoints to the envelope self-intersection; stamping, capped bisector ribs (published 1994/2000) or taking a polygon union avoid that specific construction. This needs legal review.

### Gaps
- Full text of Grabli et al. 2004/2010 could not be opened (CORE returned 403, HAL blocks automated access). Timings and corner handling are therefore missing.
- Ciallo's paper text was not obtained; per-brush algorithm unverified.
- No US patent on the original skeletal strokes turned up in one search; this is not proof that none existed.

## 2. Example-based strokes: long paths, turns, self-overlap

### Takeaway
The dominant recipe is: compute local shape features along the query path, pick long matching runs from a small scanned library with dynamic programming, warp them, and hide the joins. Arbitrary length is solved by piecewise matching, not by stretching. Sharp corners and self-overlap remain the weak points in every paper. The 1D variants (synthesise offsets, width, pressure instead of pixels) are far cheaper and keep vector output.

### Cited Findings

**HelpingHand — Lu, Yu, Finkelstein, DiVerdi, SIGGRAPH 2012 [full]** ([paper](https://gfx.cs.princeton.edu/pubs/Lu_2012_HES/Lu_2012_HES.pdf))
- In: 2D trajectory. Out: pressure, tilt (2D) and rotation per sample, and optionally a restyled trajectory.
- Features per sample: triangle-filtered velocities, 7 history + 7 future taps, plus clamped distances to both ends; 32 dimensions, shape weight 0.3. k-NN, then dynamic programming with penalties for jumps, short runs (<12 samples) and mismatched ends. Joins cross-faded over up to 6 samples.
- Corners and drift: anchor points at the ends, at turning-angle maxima above 60°, and along a fitted polyline; a linear least-squares solve keeps the synthesised shape near the query.
- 150 library strokes suffice; 0.08 s per stroke for pose and trajectory together. Fewer than 10 library strokes can destroy the meaning of a restyled trajectory.
- Observed in artist data: pose changes smoothly; left-to-right differs from right-to-left; statistics are not rotation invariant; ends differ from middles.
- The authors state the method would also work for lines extracted from 3D models (sample uniformly, treat as constant velocity).
- Limits: each stroke is independent; no neighbour interaction; one library is one style.
- **PATENT US 9,013,485** (Adobe; priority 2011-06-30; listed Active, est. expiry 2034-02-19). Claim 1 in substance: receive a 2-DOF query stroke, access several reference strokes with 2-DOF trajectory plus pose, generate a pose sequence along the query based on the reference data, output it. This is broad for any "copy pressure/tilt from recorded strokes" feature. — [Google Patents](https://patents.google.com/patent/US9013485)

**RealBrush — Lu, Barnes, DiVerdi, Finkelstein, SIGGRAPH 2013 [full]** ([paper](https://gfx.cs.princeton.edu/pubs/Lu_2013_RPW/Lu_2013_RPW.pdf))
- In: spline spine + rough shape. Out: raster stroke with colour from the user and lightness from scans. Library: photographed isolated strokes; separate exemplars for smear and smudge.
- Matching uses turning angle, width, distance to ends and cross-stroke intensity. Matched runs are warped through a u,v parameterisation (MBA library), then merged by alpha blending (default), or graph cut + gradient-domain blend, or offline patch synthesis for sponge/glitter.
- About 20 strokes of varied thickness and curvature are enough to avoid visible repetition.
- 0.5-1 s per stroke on a 1000x1000 canvas, single-core C++. The texture-synthesis option takes minutes per stroke (partly MATLAB).
- Limits: **no self-overlapping strokes** (caused by the u,v solver, not fundamental); lighting in thick media is inconsistent; no effects outside the silhouette or after the brush has passed (no watercolour backruns); a small path change may flip to a different exemplar. That last point is bad for animation.
- Media shown to work: oil, watercolour, plasticine, pencil, charcoal, lipstick, pastel. Synthesised single strokes were reported as not distinguishable from photographs by casual users; smears were weaker.
- The paper says the captured data is made available. No code or data licence was found.

**DecoBrush — Lu et al., SIGGRAPH 2014 [full]** ([paper](https://gfx.cs.princeton.edu/pubs/Lu_2014_DDS/Lu_2014_DDS.pdf))
- Structured, decorative strokes. Same matching, but as-rigid-as-possible deformation instead of plain warp, graph cut on the overlap, then hierarchical texture synthesis on a signed distance field. The result is vectorised in Illustrator.
- Query ends are strongly penalised for matching exemplar middles.
- About 8 s per stroke on average (Core i7 2.3 GHz).
- Limits: branches collide at sharp corners; a self-crossing overwrites the earlier part; a near-circular path repeats one exemplar run; no randomness, so identical input gives identical output.

**Curve Analogies — Hertzmann et al., EGWR 2002 [abstract]**
- Learns a statistical model from a plain/styled curve pair and restyles a new curve, with position constraints. — [Eurographics DL](https://diglib.eg.org/handle/10.2312/EGWR.EGWR02.233-246)
- Later authors describe it as polylines with neighbourhood statistics sampled along the length, costly per point. — [Minarčík et al. 2025](https://dcgi.felk.cvut.cz/~sykorad/Minarcik25-CAG.pdf)

**The Markov Pen — Lang & Alexa, NPAR 2015 [abstract + 2nd]**
- Autoregressive Markov model generates free-hand styles along any base path, conditioned on local curvature, from one short example and no other tuning. — [Eurographics DL](https://diglib.eg.org/handle/10.2312/exp20151193)
- Reported by later authors to support overshoots, gaps, overdrawing and folding avoidance, online and in 2D. — [Minarčík et al. 2025](https://dcgi.felk.cvut.cz/~sykorad/Minarcik25-CAG.pdf)

**Example-Based Authoring of Expressive Space Curves — Minarčík, Fišer, Sýkora, Computers & Graphics 2025 [full]** ([preprint](https://dcgi.felk.cvut.cz/~sykorad/Minarcik25-CAG.pdf))
- The closest recent match to this problem. In: one short style curve and a longer target curve (2D or 3D). Out: a displaced target curve.
- Steps: smooth the exemplar with a length-preserving curvature flow to get its unstyled guide automatically; match guide to style with a Fréchet-like energy; build a patch graph of displacement vectors; take shortest random paths through it; apply displacements in a rotation-minimising frame.
- Long paths: the patch graph is non-repetitive and reusable; shown on a 369,400-point curve and 2,000 hair strands. Closed curves and shared endpoints in networks are supported. Extra attributes such as radius can be carried along.
- Controls: magnitude 0..1 and a "temperature" for randomness.
- Timing: 1.98 s against 7.52 s for Curve Analogies; 0.51 s with a cached graph. Graph creation 5.5 s, guide steps under 0.1 s.
- Limits: strongly scale dependent; dashes unsupported natively; may create self-intersections. No code release or licence found in the paper text searched.

**Curve and texture synthesis along paths, other**
- Zhou, Lasram & Lefebvre, "By-example Synthesis of Curvilinear Structured Patterns" (CGF 2013) [abstract + 2nd]: copies tilted exemplar pieces; dynamic programming finds a global optimum that keeps structures connected in high curvature, sometimes leaving the prescribed curve. — [Eurographics DL](https://diglib.eg.org/xmlui/handle/10.1111/v32i2pp355-360); [Minarčík et al. 2025](https://dcgi.felk.cvut.cz/~sykorad/Minarcik25-CAG.pdf)
- Lukáč et al. 2013 [2nd]: randomised walk on a patch graph with multi-level blending for seamless non-repeating raster strokes. DecoBrush's authors name its statistics matching as the possible cure for repetition. — [Minarčík et al. 2025](https://dcgi.felk.cvut.cz/~sykorad/Minarcik25-CAG.pdf); [DecoBrush](https://gfx.cs.princeton.edu/pubs/Lu_2014_DDS/Lu_2014_DDS.pdf)
- Continuous Curve Textures (Tu et al., SIGGRAPH Asia 2020) [abstract]: fills areas with curve patterns from an exemplar, vector output. Not a path styler. Project page listed code as pending. **PATENT US 11,989,806 B2** (Adobe / Univ. of Maryland; listed Active, est. expiry 2042-01-07; claims not read). — [arXiv](https://arxiv.org/abs/2012.07959); [Google Patents](https://patents.google.com/patent/US11989806)
- **PATENT US 11,164,343 B1** "Synthesizing brush strokes based on user-defined strokes" (Adobe, 2020; est. expiry 2040). The summary is about filling a region with strokes from a vector field; claims not read. — [Google Patents](https://patents.google.com/patent/US11164343B1/en)

### How they compare

| Method | Output | Corners | Self-overlap | Arbitrary length | Speed reported | Code / licence |
|---|---|---|---|---|---|---|
| WYSIWYG offsets (2002) | vector offsets | base-path spline | allowed (offsets may run back) | MRF or repeat | interactive | not checked |
| HelpingHand (2012) | pose + path | anchors >60° | not discussed | piecewise DP | 0.08 s/stroke | none found; patented |
| RealBrush (2013) | raster | warp | not supported | piecewise DP | 0.5-1 s/stroke | none found |
| DecoBrush (2014) | raster→vector | branches collide | overwrites | piecewise DP | ~8 s/stroke | none found |
| Markov Pen (2015) | vector path | curvature-conditioned | overdraw supported [2nd] | generative | "online" | none found |
| Minarčík (2025) | vector path + attributes | rotation-minimising frame | may introduce | patch graph | 0.5-2 s | none found |

(Sources: the per-method links above.)

### Inferences
- For a BSD-3 CPU vector renderer, 1D synthesis (offset, width, pressure, gap) is the best quality-per-cost option. It stays resolution independent, exports to SVG, and is easily seeded for reproducibility.
- Raster scans can be offered with a u,v ribbon plus piecewise matching. Self-overlap is avoidable by drawing segments in arc-length order instead of solving one global parameterisation.
- Splitting at corners above about 60° before matching removes the worst cases and also mimics how people lift or pause.

### Gaps
- "RealPigment" and "Stylizing Animation By Example" (Bénard et al. 2013) were not opened. The survey classes the second with image-analogies methods that style whole rendered frames ([survey](https://arxiv.org/abs/1810.01175)), so it does not take paths as input.
- I did not check for author code beyond the pages listed, so "none found" is weak evidence.

## 3. Learned stylization of 3D lines, 2021 to 2026

### Takeaway
Neural Strokes (ICCV 2021) is still the only learned method found that maps 3D feature lines to styled vector strokes. Its code is Apache-2.0 but the approach is covered by an active patent. From 2022 to 2026 I found no direct successor; the new work is about painting reconstruction, text/image-guided vector graphics or image-space animation style.

### Cited Findings

**Neural Strokes — Liu, Fisher, Hertzmann, Kalogerakis, ICCV 2021 [full, HTML]** ([ar5iv](https://ar5iv.labs.arxiv.org/html/2110.03900))
- In: 3D shape, camera and the vector feature curves. Per point: 2D normal, tangent, normalised arc length + 40 learned surface features. Out: per-point thickness and 2D displacement, then a stroke texture (optionally per-stroke UV maps).
- A small 1D CNN (three layers, kernel 3) runs on both path directions and averages, to remove orientation ambiguity. Surface features come from a 768x768x9 map (depth, curvatures, n·v, shading) through a CNN. Trained through DiffVG.
- Trains on **one** drawing per style, using random crops. Data: 48 shapes, 12 artists, 31 styles, 124 drawings.
- LPIPS 0.0956 and FID 62.4, best in the paper; next best SketchPatch 0.1104 / 83.6. Study: about seven times as many votes as the best alternative and on par with the artists' drawings.
- Limits: cannot reproduce choices that vary inside a drawing, random choices, or styles unrelated to its features; may fail on very different curve sets. No runtime reported. No special treatment of corners, overlaps or very long paths described.
- Code: PyTorch 1.2 + CUDA, **Apache-2.0**. — [GitHub](https://github.com/DifanLiu/NeuralStrokes)
- **PATENT US 11,880,913 B2** (Adobe / UMass; filed 2021-10-27; listed Active, est. expiry 2042-05-11). All independent claims recite: vector curves from a view of a 3D shape; a first neural network for surface features; a second neural network for stroke attributes in a given drawing style; vector stroke paths; 2D output. — [Google Patents](https://patents.google.com/patent/US11880913B2/en). A second patent with the same title exists, US 12,536,715 (not read). — [USPTO](https://image-ppubs.uspto.gov/dirsearch-public/print/downloadPdf/12536715)

**2022 to 2026: adjacent work**
- **Stroke Transfer** (Todo et al., SIGGRAPH 2022) [repo page]: regresses orientation, colour, length and width fields from one painted exemplar onto an animated 3D object, then places strokes at anchor points. It covers surfaces with strokes, not feature lines. Python, **MIT**. The idea of simple regression from geometric features instead of a CNN is reusable for lines. — [GitHub](https://github.com/AGU-Graphics/StrokeTransfer)
- **DifferSketching** (SIGGRAPH Asia 2022) [full]: dataset (section 5) with freehand-style sketch synthesis from clean lines. — [arXiv](https://arxiv.org/abs/2209.08791)
- **Region-Aware Simplification and Stylization of 3D Line Drawings** (CGF 43(2), 2024) [abstract]: stylizes lines and the regions between them together. — [Princeton listing](https://collaborate.princeton.edu/en/publications/region-aware-simplification-and-stylization-of-3d-line-drawings/)
- **VectorPainter** (arXiv 2024, ICME 2025) [abstract]: vectorises strokes from a reference image and rearranges them for text-driven SVGs. No 3D input. — [arXiv](https://arxiv.org/abs/2405.02962)
- **Occlusion-robust Stylization for Drawing-based 3D Animation** (ICCV 2025) [abstract]: keeps an artist's contour and stroke look in 3D character animation, in image space. — [arXiv](https://arxiv.org/abs/2508.00398)
- **Image-driven Robot Drawing with Rapid Lognormal Movements** (Berio et al., 2025) [part]: sigma-lognormal strokes optimised through DiffVG with image losses. — [arXiv](https://arxiv.org/abs/2507.03166)
- **Birth of a Painting** (arXiv, Nov 2025) [full, HTML]: Bézier strokes with stamps, StyleGAN texture and a differentiable smudge pass; oil, watercolour, ink, digital looks. A nearest-stamp shortcut cut a 100-stamp stroke at 1024² from 17.5 to 2.4 ms on an H100. Weak on irregular watercolour and ink diffusion edges. No code mentioned in the text read. — [arXiv](https://arxiv.org/html/2511.13191v1)
- **StrokeDiff** (arXiv, Mar 2026) [full, HTML]: diffusion model for single oil strokes, trained on 470 real strokes, conditioned on a cubic Bézier, colour, opacity and width; 512x512 output. Untested on sketch, watercolour or ink; no timing; no code licence stated; dataset public. — [arXiv](https://arxiv.org/html/2603.01103)
- **Differentiable Stroke Planning** (arXiv, Apr 2026) [abstract]: 30-50% fewer strokes and 30-40% less optimisation time for painting reconstruction. Not a line styler. — [arXiv](https://arxiv.org/abs/2604.02752)

### Inferences
- Every recent stroke generator assumes short strokes (single Bézier, fixed raster patch). None addresses the long, junction-rich chains produced by 3D feature lines.
- A non-neural regression from hand-picked features (curvature, depth, n·v, arc length, turning angle) to width and offset would reach part of Neural Strokes' effect on CPU, and does not use the two neural networks recited in the patent claims. Needs legal review.

### Gaps
- **No 2022-2026 paper found that stylizes 3D-extracted vector lines with learned strokes as a direct follow-up.** Five differently worded searches; absence is not proven. Expressive 2025 listings showed nothing on this topic, and no Expressive 2026 proceedings surfaced.
- Neural Contours (line extraction, not stylization) was not researched.

## 4. Hand gesture and geometry

### Takeaway
Hand feel comes from three separable signals: a smooth low-frequency bow, small noise, and a speed profile that is slow at corners and ends. Published models give usable constants. Line weight is best driven by inverse radial curvature, depth and light together (isophote distance), then clamped.

### Cited Findings

**Minimum jerk and pencil lines — AlMeraj et al., Computers & Graphics 2009 [full]** ([paper](https://tobias.isenberg.cc/personal/papers/Meraj_2009_AMU.pdf))
- Path between two endpoints from the Flash-Hogan polynomial x(t)=x0+(x0−xf)(15τ⁴−6τ⁵−10τ³)+D. Points at time step Δt become Catmull-Rom controls. Δt = 0.5 up to 200 px (≤5 cm), 0.3 up to 400 px (≤10 cm), 0.2 beyond (≤25 cm).
- The model alone varies too little against their recorded lines, so they add D, a uniform random displacement of ±5 px roughly normal to the path at each control point, independent of length.
- Graphite: grey level falls off as a bell curve across the width; a grey-level co-occurrence matrix from a scanned line reorders random grains until all neighbour pairs are valid; then one Gaussian pass. Needs only a histogram and a matrix per pencil grade, no stroke library.
- Study: 11 participants, 18 images, 3 s each; 42% wrong answers, 69.5% of them calling computer lines hand-drawn. Small sample.
- Limits: straight and dashed lines only; no curves or corners.

**Sketchy straight lines — Wood et al., IEEE TVCG (InfoVis) 2012 [full]** ([paper](https://openaccess.city.ac.uk/id/eprint/1274/1/wood_sketchy_2012.pdf))
- Recipe: jitter both endpoints inside radius r; add a midpoint "bow" within 0.5% of the length; add a point at about 75% of the length (position varied by 10%) displaced within r; Catmull-Rom through the four points; **draw twice** with different random values.
- Rough.js adapts these algorithms under **MIT**. — [README](https://raw.githubusercontent.com/rough-stuff/rough/master/README.md)

**Overdraw and overshoot — Bénard et al., Active Strokes 2012 [full]** ([paper](https://gfx.cs.princeton.edu/pubs/Benard_2012_ASC/Benard_2012_ASC.pdf))
- Coverage-controlled oversketching: target overdraw Ω_t, current Ω_c; each stroke end extends with probability max(0, γ(1−Ω_c/Ω_t)) or trims with max(0, γ(1−Ω_t/Ω_c)). A short target length plus random offsets gives a sketchier look.
- Strokes can also be replaced by fitted straight segments or circular arcs (dynamic programming) with end overshoot, giving construction-line looks.

**Handwriting kinematics — sigma-lognormal, Berio, Leymarie, Plamondon 2021 [full]** ([chapter](https://www.doc.gold.ac.uk/autograff/post/papers/Berio-Lognormality2021.pdf))
- A trace is a sum of aiming sub-movements. Speed of each: Λ(t)=1/(σ√(2π)(t−t0))·exp(−(ln(t−t0)−μ)²/(2σ²)), direction swept along a circular arc of internal angle δ. More time overlap between sub-movements gives rounder corners at the targets.
- Works from **geometry only**: detect curvature extrema, fit spiral segments, then iteratively adjust δ and overlap Δt. Accuracy above 15 dB SNR reported.
- Uses: smoothing that preserves structure, controlled variations, and rendering where deposited paint and texture width are inversely proportional to speed, which resembles marker and spray calligraphy.
- Limits: μ and σ are fixed by hand. No public code or licence found.

**Line weight from geometry**
- **Isophote distance** — Goodwin, Vollick, Hertzmann, NPAR 2007 [full] ([paper](https://www.dgp.toronto.edu/~todd/isophote/npar2007.pdf)): width = image-space distance from the contour point to the nearest isophote in the radial plane, clamped to [Tmin, Tmax]. For a contour with the light at the camera: d ≈ f/(κ·‖p−c‖) · r0²/(2(1−r0²)), κ = radial curvature, f = focal length, r0 = shade threshold.
  - Explains: nearer is thicker, bigger forms thicker, bulges thicker, shadow side thicker, highlights thinner, and tapering only at suggestive-contour ends (occluded contours do not taper).
  - Limits: saturates at the clamps where hand drawings still vary; no rule for creases or boundaries. 13 fps on a 92,864-polygon model.
  - Styles shown: ink; pen overdraw (sine offset with random phase, amplitude ∝ width); brushed ink made of many overlapping sub-strokes, count ∝ width.
- **A Few Good Lines** — Sousa & Prusinkiewicz, Eurographics 2003 [full] ([paper](https://faculty.cc.gatech.edu/~jarek/graphics/papers/11DrawingSousa.pdf)): opposite rule, width ∝ curvature. Random chaining on a feature graph; B-splines fitted to both ribbon edges; raising the spline order smooths and opens gaps at the ends. About 1 s for small models at 1 GHz.
- **Conflict:** Goodwin et al. argue for inverse curvature and note that a hand-drawn example in Sousa & Prusinkiewicz itself fits inverse curvature better. — [Goodwin et al.](https://www.dgp.toronto.edu/~todd/isophote/npar2007.pdf)

### Inferences
- A cheap speed proxy without fitting sigma-lognormals: v ∝ radius of curvature to some power, with ease-in/out at stroke ends, then width, density and wetness as functions of 1/v. The chapter supports the inverse speed-curvature relation; the exact exponent is a tuning choice here.
- Creases need their own weight rule (depth and object identity), since isophote distance does not cover them.

### Gaps
- No paper found with measured spectra of hand tremor applied to line rendering; amplitudes above come from small studies or taste.
- Overshoot length statistics were not found (section 5).

## 5. Where do artists draw lines, and how do they vary them?

### Takeaway
Artists agree strongly on *where* lines go, mainly occluding contours, and much less on the remaining lines. Good evidence on *how* they vary weight, overshoot or pressure is thin; the datasets exist but are not analysed for this.

### Cited Findings
- Cole et al., "Where Do People Draw Lines?", SIGGRAPH 2008 [full]: about 75% of drawn lines lie within 1 mm of all other artists' lines for the same prompt. Exterior and interior occluding contours make up 57% of lines. Canny edges of the shaded image cover 76% at 80% precision; three object-space definitions together 81%; all four 86%. Some choices follow non-local judgement. — [paper](https://gfx.cs.princeton.edu/pubs/Cole_2008_WDP/cole_2008_wdp.pdf)
- Cole et al., "How Well Do Line Drawings Depict Shape?", SIGGRAPH 2009 [full]: contours alone are clearly worse for reading shape; the best computed lines are roughly on par with the human drawing. Error about 15° on a flat-sided model and 35-40° for smooth anatomical shapes. — [paper](https://gfx.cs.princeton.edu/pubs/Cole_2009_HWD/cole_2009_hwd.pdf)
- OpenSketch (Gryaditskaya et al., SIGGRAPH Asia 2019) [abstract]: over 400 design sketches, 12 objects, 7-15 designers; every stroke of 214 sketches labelled by line type; construction lines correlate with accuracy. **CC0**, so it may be used in a BSD-3 project. — [TU Delft](https://repository.tudelft.nl/record/uuid:5121447e-588c-4d59-855f-ce9095659e9e)
- DifferSketching (Xiao et al., 2022) [full]: 3,620 sketches of 362 views by 70 novices and 38 professionals, registered at sketch, stroke and pixel level. Professionals drew more strokes for over 78% of prompts. Mean pressure 0.40 (professional) vs 0.47 (novice) on a 0-1 scale. Local stroke errors in rotation, position and scale are significantly smaller for professionals. — [arXiv](https://arxiv.org/abs/2209.08791)
- Goodwin et al. caution that artists are often inconsistent or deliberately random in stroke width, so no single rule explains a drawing. — [paper](https://www.dgp.toronto.edu/~todd/isophote/npar2007.pdf)

### Inferences
- Default style mapping by line class is justified: outer contour heaviest, interior contour medium, creases and other lines lightest and most variable or droppable. The studies support importance and agreement; the weight ranking itself follows convention (Goodwin et al. on anticipation contours and windows vs. building outline).
- OpenSketch strokes could supply real gesture exemplars (offset, width, pressure signals) under CC0. Using their pressure to drive output pose runs into US 9,013,485; using path offsets or summary statistics is a different operation. Needs legal review.

### Gaps
- OpenSketch full text blocked (HAL). Whether it analyses pressure, speed or overshoot is unverified; I found no overshoot-length figures anywhere.
- DifferSketching dataset licence not checked.

## 6. Coherence of stylized strokes in animation

### Takeaway
Shape noise, texture and stroke layout must all hang on a parameterisation that survives frame changes. Kalnins 2003 is the standard scheme; SLAM textures fix stretching; Active Strokes fixes fragmentation. The authors call the general problem unsolved, and no newer general solution was found up to 2026.

### Cited Findings

**Coherent Stylized Silhouettes — Kalnins et al., SIGGRAPH 2003 [full]** ([paper](https://gfx.cs.princeton.edu/pubs/Kalnins_2003_CSS/kalnins2003css.pdf))
- Samples on the previous frame's strokes carry (arc length, parameter) "votes" to the new silhouettes. Each group of votes becomes a brush path; "trimmed 1-to-1" cover is preferred.
- Parameterisation T(s) is a polyline (knots ~18 px) minimising E = votes + ω_ρ·(deviation from scaled arc length) + ω_b·bending + ω_h·healing; a small linear system.
- Trade-off is a **style property**: phase fitting suits 2D looks such as dots but slides on the object; interpolation sticks to 3D but distorts spacing.
- 15-30 fps on a 2.4 GHz P4. Limit: fragmentation over time, only partly healed.
- "Boiling" line looks: cycle a small set of style variants over a coherent parameterisation instead of re-randomising each frame.

**Self-Similar Line Artmaps (SLAM) — Bénard et al., NPAR 2010 [full]** ([paper](https://gfx.cs.princeton.edu/pubs/Benard_2010_STF/benard-2010-stf.pdf))
- A stack of stroke textures of increasing length where the longest equals the shortest tiled twice. Looping through the stack gives unlimited length and zoom with near-constant screen scale and no cross-fade blur.
- Built from one exemplar with Portilla-Simoncelli synthesis on self-similar noise seeds, with row-wise mean and variance to keep stroke edges. 17 images of 1024x32, 100-300 KB, a few minutes to synthesise.
- Limits: complex scribbles lose detail; popping when paths merge; the authors say neither theirs nor Kalnins' method works well with many overlapping lines. Implementation was offered for download; licence not checked.

**Active Strokes — Bénard et al., NPAR 2012 [full]** ([paper](https://gfx.cs.princeton.edu/pubs/Benard_2012_ASC/Benard_2012_ASC.pdf))
- 2D snakes track image-space line samples (position, tangent, velocity): advect, relax, trim, extend, split at sharp corners, merge. Separate brush paths on top carry shape and parameterisation, so the styled mark may leave the feature line.
- Appearing/disappearing lines fade through a per-vertex lifespan (about 3 frames), mapped to opacity or width. Position changes are rate limited.
- Offset textures use the SLAM scheme, so wiggles also keep their scale.
- 20-30 fps mostly on CPU (Core 2, 2.4 GHz). Limits: 2-3 frames of zigzag at occlusions; suits organic shapes, not architecture.

**Survey and newer**
- Bénard & Hertzmann, "Line Drawings from 3D Models: A Tutorial" [full, chapter 9]: calls coherent line stylization a recurrent and still mostly open problem. Also covers space-time surface parameterisation (Buchholz 2011) and 2D curve matching (Ben-Zvi 2015). Blending advice: "minimum" for graphite and crayon, subtractive for ink and watercolour, replace for oil. — [arXiv](https://arxiv.org/abs/1810.01175)
- Pixar 2023 (section 1) adds temporally coherent curve orientation via a Markov random field, needed for any style with a distinct inner and outer side. — [paper](https://research.pixar.com/docs/2023.Others.WGFMB.pdf)

### Inferences
- An offline vector renderer can seed noise from (object id, feature-line type, quantised rest-space position) rather than from stroke index. That gives still-frame repeatability and partial coherence without tracking. It fails for view-dependent silhouettes, which need vote propagation.
- Creases, boundaries and intersections are fixed on the model and can use exact 3D parameterisation; silhouettes cannot. Two code paths are justified.
- Matching-based raster styles (RealBrush type) flip exemplars under small path changes, so they should be labelled "still images" unless the match is held per brush path across frames.

### Gaps
- No 2024-2026 paper found on temporally coherent parameterisation of stylized 3D lines.
- Buchholz 2011 not opened.

## 7. Ranking for a BSD-3, CPU-first, vector line renderer

### Takeaway
Start with 1D signal synthesis and multi-stroke layout, then a stamp/grain mark model, then scanned strokes. Leave neural methods and recorded-pose transfer out until patents are cleared.

### Cited Findings
- Not a separate evidence section; every item below points to the sourced entry above.

### Inferences
| Priority | Method to build | Effect gained | Basis | Risk |
|---|---|---|---|---|
| 1 | Offset-list primitive (may run back, may have gaps) + bow/jitter/draw twice | loose pencil, technical sketch | Kalnins 2002; Wood 2012; AlMeraj 2009 | none seen |
| 1 | Isophote-distance width with clamps; class and depth weights | inked, shape-aware weight | Goodwin 2007 | none seen |
| 1 | Paper-height alpha transfer + bell-shaped density across width | crayon, pencil, charcoal grain | Kalnins 2002; AlMeraj 2009 | none seen; needs raster or many small vector marks |
| 2 | Overdraw target, overshoot, arc/line abstraction, corner split at ~60° | construction lines, oversketching | Bénard 2012; Lu 2012 | none seen |
| 2 | Speed proxy to width, density and wetness | calligraphy, marker, brush pen | Berio 2021 | no code to reuse |
| 2 | Style from one example curve (patch graph or Markov) | user-made styles, vector output | Minarčík 2025; Lang & Alexa 2015 | own implementation needed |
| 3 | Scanned strokes, piecewise DP matching, drawn in arc-length order | real watercolour, oil, charcoal | Lu 2013 | speed ~0.5-1 s/stroke; flicker; check Adobe patents |
| 3 | Kalnins energy + SLAM-type textures | animation | Kalnins 2003; Bénard 2010 | overlap-heavy models remain weak |
| hold | Neural per-point width/offset | learned artist style | Liu 2021 | US 11,880,913 |
| hold | Pressure/tilt copied from recorded strokes | natural pose | Lu 2012 | US 9,013,485 |
| hold | Automatic removal of all rib crossings | clean art-brush corners | Asente 2010 | US 8,674,995 |

- The priorities are my judgement. "None seen" means no patent surfaced in this research, not a clearance search.

### Gaps
- No freedom-to-operate search was done. Non-US patent counterparts were not checked.
- No method here was run or tested; quality statements are the authors' or are based on their reported studies.
