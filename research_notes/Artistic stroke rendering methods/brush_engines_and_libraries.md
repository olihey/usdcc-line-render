# Brush engines, brush libraries, preset formats and vector export

State: 26 December 2026. "[snippet]" marks a claim taken from a search-result summary of the linked page, where the page itself was not opened (often because it returned HTTP 403). Everything else was read at the source: repository file, manual page or patent page. Licence remarks are readings of the texts, not legal advice.

## 1. How do existing brush engines work inside, and what recurs?

### Takeaway
Nearly every engine is the same machine: a **tip** (procedural circle or image) is **placed along a path** at a spacing proportional to size, **modulated by curves** from input signals, **multiplied by a grain texture**, then **accumulated** under a flow/opacity rule. Bristle, sketch and wet engines are the exceptions. For lines from 3D the missing signals (pressure, tilt, speed) have clean stand-ins: arc-length position, curvature, direction, depth, lighting and seeded noise. The best existing model to study is Google Ink (Apache-2.0, C++), which already has "distance remaining as a fraction of stroke length" as an input.

### Cited Findings

**libmypaint (dab engine, ISC)**
- 65 settings and 18 inputs. Inputs: pressure, random, stroke, direction, tilt declination/ascension (plus x/y), speed1 (fine), speed2 (gross), custom, direction_angle (360°), attack_angle, gridmap x/y, viewzoom, brush_radius, barrel_rotation. — [brushsettings.json](https://raw.githubusercontent.com/mypaint/libmypaint/master/brushsettings.json)
- Main settings: opaque, opaque_multiply, opaque_linearize, radius_logarithmic, hardness, softness, anti_aliasing, dabs_per_basic_radius / actual_radius / second, radius_by_random, offset_by_random, offset_angle families, tracking_noise, HSV/HSL colour shifts, smudge family, paint_mode (spectral mixing), elliptical_dab_ratio/angle, posterize, stroke_threshold, stroke_duration, custom_input. — [brushsettings.json](https://raw.githubusercontent.com/mypaint/libmypaint/master/brushsettings.json)
- Each setting = base value + a sum of piecewise-linear curves over inputs. A `.myb` file stores `base_value` and an `inputs` map of point lists. — [2B_pencil.myb](https://raw.githubusercontent.com/mypaint/mypaint-brushes/master/brushes/deevad/2B_pencil.myb)
- Two inputs carry over to 3D lines unchanged: `stroke` (0→1 along a set drawn length, then hold/reset) and `gridmap` (canvas-anchored coordinates). `random` and `direction` also need no stylus. — [brushsettings.json](https://raw.githubusercontent.com/mypaint/libmypaint/master/brushsettings.json)
- **Opacity linearisation**, the key formula for dab engines: with N overlapping dabs per pixel, `alpha_dab = 1 − (1 − alpha)^(1/N)`, N ≈ 2 × dabs per radius, blended by `opaque_linearize` (default 0.9). Without it, spacing changes darkness. The code comments call N a rough estimate that ignores radius change during the stroke. — [mypaint-brush.c](https://github.com/mypaint/libmypaint/blob/master/mypaint-brush.c)
- Dabs are stepped by linear interpolation of position/pressure/tilt/time, with the remaining dab count recomputed after every dab because the radius may change. — [mypaint-brush.c](https://github.com/mypaint/libmypaint/blob/master/mypaint-brush.c)

**Krita (GPL-3 as a whole)**
- 18 engines listed: Bristle, Chalk, Clone, Color Smudge, Curve, Deform, Dyna, Filter, Grid, Hatching, MyPaint, Particle, Pixel, Quick, Shape, Sketch, Spray, Tangent Normal. — [Krita manual](https://docs.krita.org/en/reference_manual/brushes/brush_engines.html)
- Current source tree holds fewer: colorsmudge, curvebrush, defaultpaintops, deform, experiment, filterop, gridbrush, hairy, hatching, mypaint, particle, roundmarker, sketch, spray, tangentnormal. — [plugins/paintops](https://github.com/KDE/krita/tree/master/plugins/paintops)
- Sensors (each with its own curve; several can be combined by multiplication): Fuzzy Dab, Fuzzy Stroke, Speed, Fade (per dab), Distance, Time, Drawing angle, Rotation, Pressure, PressureIn, X/Y tilt, Tilt direction/elevation, Perspective, Tangential pressure. — [KisDynamicSensorIds.h](https://github.com/KDE/krita/blob/master/plugins/paintops/libpaintop/KisDynamicSensorIds.h)
- **Hairy/bristle engine**: every opaque pixel of the tip mask becomes a bristle (kept with probability = density); the mask alpha is the bristle **length**. Per segment each bristle gets random jitter, scale, rotation and a pressure-driven shear, then is drawn as a one-pixel trajectory. A bristle paints only if length ≥ 1 − pressure (threshold option). **Ink depletion** is a curve indexed by a per-bristle counter, driving opacity and saturation. "Connected path" continues from the previous bristle position. — [hairy_brush.cpp](https://github.com/KDE/krita/blob/master/plugins/paintops/hairy/hairy_brush.cpp)
- Ink options: ink amount (default 1024), depletion curve, use saturation/opacity, and four weights (pressure, bristle length, bristle ink, depletion). — [KisHairyInkOptionData.h](https://github.com/KDE/krita/blob/master/plugins/paintops/hairy/KisHairyInkOptionData.h)
- **Sketch engine** (credits Ricardo Cabello / mrdoob): stores all past points; for each new point it links to earlier points inside the brush radius or mask with a probability, optionally falling with distance. Defaults: offset 30 %, probability 50 %, line width 1 px, magnetify on, distance density on. The output is plain line segments, so it is **fully vector**. — [kis_sketch_paintop.cpp](https://github.com/KDE/krita/blob/master/plugins/paintops/sketch/kis_sketch_paintop.cpp), [KisSketchOpOptionData.h](https://github.com/KDE/krita/blob/master/plugins/paintops/sketch/KisSketchOpOptionData.h)
- **Grain/texture option**: scale, brightness, contrast, neutral point, offset (optionally random), invert, cut-off, and 16 combine modes incl. Multiply, Subtract, Darken, Overlay, Hard Mix, Height, Linear Height. — [KisTextureOptionData.h](https://github.com/KDE/krita/blob/master/plugins/paintops/libpaintop/KisTextureOptionData.h)
- **Dual brush** is called "masking brush": a complete second preset combined by a composite op (default multiply), size linked to the main brush by default. — [KisMaskingBrushOptionProperties.h](https://github.com/KDE/krita/blob/master/plugins/paintops/libpaintop/KisMaskingBrushOptionProperties.h)

**Google Ink (Apache-2.0, C++; the closest architectural match)**
- Freehand strokes become mesh-based **vector** shapes with brush effect shaders; the core of Android Jetpack Ink. No hard promise of interface stability. — [google/ink README](https://github.com/google/ink)
- Model: `BrushFamily` → ordered list of `BrushCoat` → one `BrushTip` + a preference list of `BrushPaint` (the first the renderer supports wins). Each coat is drawn entirely over the previous one. — [brush_family.proto](https://github.com/google/ink/blob/main/ink/storage/proto/brush_family.proto)
- Tip = scale_x/y, corner_rounding, slant, pinch, rotation, particle gap (distance or time; zero = continuous extrusion), and behaviours. — [brush_family.proto](https://github.com/google/ink/blob/main/ink/storage/proto/brush_family.proto)
- Behaviour **graph**: sources (pressure, tilt, speed, direction, distance travelled, distance remaining, **distance remaining as fraction of stroke length**, time, acceleration…), ops (product, sum, min, max, lerp, inverse lerp, and-then, or-else), noise, damping by distance/time, out-of-range clamp/repeat/mirror; targets (width, height, size, slant, pinch, rotation, corner rounding, position offsets, hue, chroma, lightness, opacity). — [brush_behavior.h](https://github.com/google/ink/blob/main/ink/brush/brush_behavior.h)
- Textures: tiling or stamping, size in stroke units or brush sizes, origin at stroke-space origin / first / last input, wrap repeat/mirror/clamp, 12 blend modes. — [brush_family.proto](https://github.com/google/ink/blob/main/ink/storage/proto/brush_family.proto)
- **Self-overlap is an explicit setting**: accumulate, discard, any. Discard is what PDF-like output needs; it goes through the path renderer and **cannot** be combined with per-vertex opacity/colour or stamping textures. — [brush_paint.h](https://github.com/google/ink/blob/main/ink/brush/brush_paint.h)
- Stock brushes: marker, pressure pen, highlighter, dashed line, emoji highlighter, each **versioned** so stored strokes keep their look. — [stock_brushes.h](https://github.com/google/ink/blob/main/ink/brush/stock_brushes.h)

**p5.brush (MIT; pencils and charcoal with no stylus)**
- 11 default brushes: pen, rotring, 2B, HB, 2H, cpencil, pastel, crayon, charcoal, spray, marker. Tip types default (pencil-like), spray, marker, custom, image. — [README](https://github.com/acamposuribe/p5.brush)
- Parameters: weight, scatter, grain, opacity, spacing, nib {angle, thickness}, per-stroke noise, and **synthetic pressure**: a small array (start, middle, end) or a Gaussian profile with random variation per stroke. Also vector fields that bend strokes, and hatching. — [README](https://github.com/acamposuribe/p5.brush)

**Blender Grease Pencil (GPL)**
- Material model: stroke mode line / dots / boxes; style solid / texture; mix factor; texture pixel size along the stroke; alignment of dots/boxes to path or object, and rotation. Current main branch adds dot **placement modes** (count, radius spacing, density) and random size, strength, rotation, hue, saturation, value with noise scale and seed. — [DNA_material_types.h](https://github.com/blender/blender/blob/main/source/blender/makesdna/DNA_material_types.h)

**Commercial products**
- **PSOFT Pencil+ 4** (made for 3D lines, so the most relevant parameter list). Brush: type Normal/Multiple/Simple, map + map opacity, stretch, angle, groove + number, size, antialiasing, horizontal/vertical space, reduction start/end, nearly all with a "Random" twin. Stroke: type Normal / **Rake** (follows direction) / Random, full or dashed, extend, line copy, normal/X/Y offset, line split angle, min line length, line link length, line direction angle, loop direction. Distortion: amount, cycles, phase, map. Size and alpha reduction: a curve from stroke start to end. Colour range RGB/HSV. — [Line / Brush Details](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_BrushDetail.html)
- **Procreate Brush Studio**: Stroke Path (spacing, spacing jitter, lateral/linear jitter, fall off), Stabilization, Taper, Shape (scatter, count, roundness, flips), Grain (**Moving** vs **Texturized**, scale, zoom, rotation, depth, depth jitter, offset jitter, blend mode), Rendering (six glaze/blend modes), Blending (flow, wet edges, burnt edges, alpha threshold), Wet Mix (dilution, charge, attack, pull, grade), Color Dynamics (**per-stamp** and **per-stroke** jitter), Dynamics, Apple Pencil, Properties, Materials, Preview, About. — [Procreate handbook](https://help.procreate.com/procreate/handbook/brushes/brush-studio-settings)
- **Photoshop**: groups Tip Shape (diameter, hardness, angle, roundness, spacing), Shape Dynamics, Scattering (both axes, count), Texture (scale, depth, blend mode, texture each tip), Dual Brush, Color Dynamics, Transfer (opacity, flow, wetness, mix), plus Noise and Wet Edges. Every dynamic = control source + jitter % + minimum %. — [ABR format notes](https://github.com/sandyseacastle/brush-converters/blob/main/docs/abr-format.md)
- **Clip Studio Paint** groups: Brush size, Ink, Color jitter, Anti-aliasing, Brush shape, Brush tip, Spraying effect, Stroke, Texture, Dual brush, Watercolor edge, Erase, Correction, Starting and ending, Anti-overflow. Dynamics from pressure, tilt, velocity, random. — [CSP manual](https://help.clip-studio.com/en-us/manual_en/240_brushes/Customizing_brush_tools.htm)
- **Corel Painter** separates **stamp-based** dabs (circular, computed circular, single-pixel, static bristle, captured, erase) from **rendered** dabs (camel hair, flat, palette knife, bristle spray, airbrushes, projected, rendered), plus Liquid Ink, Watercolor, Artists' Oil, particles, Dynamic Speckle. — [Dab types](https://product.corel.com/help/Painter/540111162/Corel-Painter-en/Corel-Painter-Dab-types.html)
- **Rebelle 8**: two engines, Texture brushes (Stroke, Shape & Grain, Paint) and Bristle brushes (Stroke, Shape & Bristles, Paint). — [Brush Creator](https://www.escapemotions.com/products/rebelle/manual/8/interface/panel-brush-creator/)
- **Illustrator bristle brush**: shape, length, density, thickness, paint opacity, stiffness [snippet]. — [Shutterstock guide](https://www.shutterstock.com/blog/create-digital-brushes-adobe-illustrator), [Tuts+](https://design.tutsplus.com/tutorials/how-to-make-use-and-manipulate-a-bristle-brush-in-adobe-illustrator--vector-24949)
- **Affinity vector brush**: a raster image stretched or repeated along the path; it cannot be expanded to vectors [snippet]. — [RetroSupply support](https://support.retrosupply.co/article/82-why-can-i-not-expand-my-affinity-designer-vector-brushes)
- **Cinema 4D Sketch material** tabs: Basic, Main, Strokes, Adjust, Distort, Color, Thickness, Opacity, Render, Clone, Animate, Assign [snippet]. — [Maxon help](https://help.maxon.net/c4d/s22/us/html/MTOONUP-OUTLINEMAT_GROUP_BASIC.html)

### Inferences

**Parameters that recur everywhere (candidate core schema)**

| Group | Common parameters | Seen in |
|---|---|---|
| Tip | shape (round / image), hardness, roundness (aspect), angle, follow-direction flag, flips | all |
| Placement | spacing ÷ size, jitter along, jitter across (scatter), count, continuous vs stamped | all |
| Size / opacity profile | curve start→end, min %, random % | Pencil+, Procreate taper, CSP, Ink, p5.brush |
| Grain | image or noise, scale, depth, contrast, combine mode, **anchor: paper / stroke / dab** | Krita, Procreate, PS, CSP, Painter |
| Build-up | flow vs opacity, self-overlap rule, blend mode | all |
| Second layer | dual brush (mask) or extra coats | PS, CSP, Krita, Ink |
| Path change | wobble (amount, cycles, phase), offset, overshoot, copies, dash | Pencil+, C4D, Freestyle |
| Colour | jitter per dab and per stroke | Procreate, PS, Krita, Grease Pencil |
| Edge | wet edge / burnt edge | PS, CSP, Procreate |
| Bristles | density, length, stiffness, ink depletion | Krita, Illustrator, Rebelle, Painter |

**Stand-ins for missing stylus signals**

| Missing input | Stand-in from 3D |
|---|---|
| Pressure | profile over normalised arc length; or curvature, lighting (heavier in shadow), depth, edge type, crease angle; plus low-frequency seeded noise |
| Speed | curvature and stroke length: long and straight = fast (thin, dry, sparse); tight curves = slow (dark, pooled ink) |
| Tilt | constant pen angle relative to the page, or screen direction of the surface normal (gives side-of-lead shading) |
| Barrel rotation | nib angle fixed, or offset from the tangent |
| Time | arc length |
| Per-stroke random | hash of a **stable edge or feature id**, not of draw order, so it holds still in animation |

- Grain anchored to the paper is right for stills but gives a "shower door" effect in animation; stroke-anchored grain moves with the line. Make the anchor a named setting (paper / stroke / object). Procreate's Moving vs Texturized and Ink's texture origin are the same choice.
- Smudge, wet mix and colour pick-up need a persistent canvas and stroke order. They conflict with vector output and parallel rendering; treat them as a later raster-only tier.

### Gaps
- Adobe's help site returned 403, so Illustrator, Photoshop and Fresco parameters come from secondary pages or file-format keys. Fresco was not examined.
- Krita's watercolour behaviour, Rebelle sub-pages and Painter's algorithm details were not read.
- Cinema 4D: no list of shipped sketch presets found.
- Blender's online manual returned 403; the material list comes from the source header.

## 2. Rendering vector brush strokes: stamps, continuous integrals, speed

### Takeaway
Compute stamps **per pixel, per segment** from arc length (Ciallo) rather than drawing one quad per stamp, or, on a CPU, walk the path and splat. For soft round tips replace stamps with a closed-form integral. Spacing must be proportional to radius. I found no published frame times for Ciallo that I could read.

### Cited Findings
- Ciallo (SIGGRAPH 2024, Ciao, Guan, Liu, Wei, Wang; DOI 10.1145/3641519.3657418) covers three stroke kinds: vanilla, stamp, airbrush, with an open prototype. — [SIGGRAPH history](https://history.siggraph.org/?p=164148)
- The tutorial estimates that over 90 % of brushes in popular paint programs are stamp brushes (author's estimate, no data). — [Stamp chapter](https://github.com/ShenCiao/brush-rendering-tutorial/blob/HEAD/docs/Basics/Stamp/Stamp.mdx)
- **Stamp method**: one quad per polyline edge; the vertices carry cumulative length (prefix sum); each pixel solves a quadratic for the part of the edge whose stamps can reach it, `a = 1 − cos²θ, b = 2(r0 cosθ − xp), c = xp² + yp² − r0²` with `cosθ = (r0 − r1)/L`, then loops only over those stamps. The stamp index seeds rotation and noise. — [Stamp chapter](https://github.com/ShenCiao/brush-rendering-tutorial/blob/HEAD/docs/Basics/Stamp/Stamp.mdx)
- **Airbrush**: stamps → infinite, `A(x,y) = 1 − exp(−∫ α(x−l, y) dl)`. For a constant round tip, `A(y) = 1 − exp(−2 α_c √(R² − y²))`. Stamping the same look needs more than 30 samples per pixel. — [Airbrush chapter](https://github.com/ShenCiao/brush-rendering-tutorial/blob/HEAD/docs/Airbrush/Airbrush.mdx)
- **Proportional spacing** on variable width: fixed intervals fall apart into dots at tapered ends. Stamp count to x is logarithmic, `n(x) = −ln(1 − x cosθ / r0) / (η cosθ)`, inverted in closed form; on a CPU it is just `interval = radius × ratio` per step. Zero radius needs a small epsilon. Page marked not peer-reviewed. — [Proportional interval chapter](https://github.com/ShenCiao/brush-rendering-tutorial/blob/HEAD/docs/Proportional-Interval-Stamp/_Proportional-Interval-Stamp.mdx)
- **Double-coloured joints** in translucent polylines: fix with joint alpha `1 − √(1 − A)`. — [Vanilla chapter](https://github.com/ShenCiao/brush-rendering-tutorial/blob/HEAD/docs/Basics/Vanilla/Vanilla.mdx)
- Large radius change over a short edge breaks the trapezoid set-up (one circle inside the other); the author says this is rare in 2D but **common in 3D** strokes. — [Vanilla chapter](https://github.com/ShenCiao/brush-rendering-tutorial/blob/HEAD/docs/Basics/Vanilla/Vanilla.mdx)
- Ciallo test scene: 698 strokes, 15,578 vertices, 512×512 stamp without mipmaps; the spacing setting strongly affects speed; gains vary with drawing and settings; the prototype is CPU-bound [snippet]. — [ACM full text](https://dl.acm.org/doi/fullHtml/10.1145/3641519.3657418)
- Outline expansion (no texture) as a speed reference: Levien & Uguray's GPU stroke expansion renders the Ghostscript Tiger in 1.69 ms and a 120,000-segment test in 19.86 ms on an Apple M1 Max; arcs instead of lines can cut time by up to 2×. — [arXiv 2405.00127](https://arxiv.org/html/2405.00127v2)

**Patents found** (status as shown by Google Patents, which says it is an assumption)

| Patent | Owner | Covers | Status |
|---|---|---|---|
| [US 10,235,778](https://patents.google.com/patent/US10235778B2/en) | Microsoft | Pencil ink: **touch input** stroke, stamps whose pixels are changed by a **combined paper texture + noise texture**, noise tiled on a grid, scaled by thickness or offset by distance from start | Active, to 2036-12-16 |
| [US 8,605,095](https://patents.google.com/patent/US8605095B2/en) | Adobe | **Vector output from bristle brush**: per-bristle swept path built from transformed unit bristle stamps, filled, combined | Active, to 2032-04-02 |
| [US 8,994,698](https://patents.google.com/patent/US8994698B2/en) | Adobe | Erodible tip as height map with stiffness, driven by stylus data | Active, to 2033-02-13 |
| [US 10,885,681](https://patents.google.com/patent/US10885681B2/en) | Samsung | Path stroking by choosing a plain or gradient texture per segment depending on slope aliasing | Active, to 2037-05-07 |
| [US 8,379,047](https://patents.google.com/patent/US8379047B1/en) | Adobe | Per-bristle opacity from target stroke opacity | Expired, fee related |
| [US 7,158,138](https://patents.google.com/patent/US7158138B1/en) | Microsoft | Bitmap brush warped along a guideline by polygons | Expired 2020 |

### Inferences
- Tight curves: a ribbon (texture mapped along the path) folds and stretches where the radius exceeds the radius of curvature. Stamps never fold but pile up on the inside. Remedies: stamps with linearised opacity, or a distance-field/closest-point parameterisation. This follows from the geometry; no single source was read for it.
- CPU cost is roughly `strokes × (length ÷ spacing) × tip area`. Example: 10,000 lines × 200 px, 2 px radius, 0.5 px spacing, 25-pixel dab box ≈ 100 million samples. That is well suited to tiles and SIMD, and small enough for a CPU-first renderer. (Estimate, not measured.)
- Suggested ladder: (1) analytic outline; (2) analytic soft integral for airbrush/marker; (3) stamps with grain; (4) bristle bundles as many thin sub-strokes.
- **Patent care points**: the Microsoft claims all require a touchscreen input, which a 3D line renderer does not have, but pencil presets that multiply paper and offset noise into stamps sit close to the rest of the claim. The Adobe vector-bristle claim involves a brush tool stroke swept over a canvas; bristles as independent offset curves with their own width, instead of unions of transformed tip stamps, look further away. Get counsel's view before shipping either.

### Gaps
- ACM full text returned 403; no frame times or hardware for Ciallo obtained. No source found for GPU handling of dual brushes; the tutorial itself says replicating the many stamp parameters on a GPU is under-researched.
- The patent list comes from a few keyword searches and is not a freedom-to-operate search.

## 3. Licences: what can be reused in a BSD-3 project?

### Takeaway
Code safe to link or adapt: **libmypaint (ISC), Google Ink (Apache-2.0), p5.brush (MIT), Open Brush (Apache-2.0), ag-psd (MIT)**. Assets safe to ship: **mypaint-brushes, MyPaint paper backgrounds, Krita 3 and 4 default bundles, ambientCG** (all CC0 as declared). Avoid Krita/Blender/Drawpile/Ciallo code, and do not trust Krita's loose source-tree patterns or David Revoy's texture pages without asking.

### Cited Findings

**Code**

| Project | Licence (as read) | Use in BSD-3 |
|---|---|---|
| [libmypaint](https://raw.githubusercontent.com/mypaint/libmypaint/master/COPYING) | ISC text; last push April 2026 | Link or copy, keep notice |
| [google/ink](https://github.com/google/ink) | Apache-2.0; pushed 26 Dec 2026 | Link or copy; keep licence/NOTICE; patent grant included |
| [p5.brush](https://github.com/acamposuribe/p5.brush) | MIT | Copy ideas or code (JavaScript/GLSL) |
| [Open Brush](https://github.com/icosa-foundation/open-brush) | Apache-2.0; "Tilt Brush" name and logo excluded | Shaders usable; do not use the name |
| [ag-psd](https://github.com/Agamnentzar/ag-psd) (has `abr.ts`) | MIT | Reference for an .abr reader |
| [rough](https://github.com/rough-stuff/rough), [perfect-freehand](https://github.com/steveruizok/perfect-freehand) | MIT | Sketchy lines; variable-width outlines |
| [Krita](https://github.com/KDE/krita#license) | GPL-3 as a whole; hairy/sketch files GPL-2.0-or-later, MyPaint wrapper LGPL-2.0-or-later | Study only |
| [Ciallo](https://github.com/ShenCiao/Ciallo) | AGPL-3.0 | Study only |
| [Drawpile](https://github.com/drawpile/Drawpile) | GPL-3.0 | Study only |
| Blender Grease Pencil / [Freestyle SVG](https://github.com/blender/blender-addons/blob/main/render_freestyle_svg.py) | GPL-2.0-or-later | Study only |
| [brush-rendering-tutorial](https://github.com/ShenCiao/brush-rendering-tutorial#license) | CC BY-SA 4.0, yet the README also invites use of code and algorithms in commercial projects and announces a later copyleft licence; the proportional-interval page says all rights reserved | Do not copy shaders; re-derive from the published maths |

**Assets**
- **mypaint-brushes**: repository COPYING is CC0; the policy accepts only public-domain/CC0 brushes. `brushes/*` is CC0 (Revoy, Miranda, Cerviño, Loussarévian, Dieterle); build scripts are GPL-2+. 196 `.myb` files. Policy allows CC BY / BY-SA for **preview images**, so check or regenerate previews. — [README](https://github.com/mypaint/mypaint-brushes), [Licenses.dep5](https://github.com/mypaint/mypaint-brushes/blob/master/Licenses.dep5)
- **MyPaint paper backgrounds**: `data/backgrounds/mrmamurk/*` and `data/backgrounds/ramon/*` are CC0; other files in that repo default to GPL-2+. Best ready-made paper source with clear terms. — [MyPaint Licenses.dep5](https://github.com/mypaint/mypaint/blob/master/Licenses.dep5)
- **Krita 4 default bundle**: its embedded metadata declares licence "CC-0"; authors Deevad with derivations of Miranda, Razvanc, Radian, Wolthera, Storm, Scottyp and others. About 117 presets, 79 tips, 80 patterns. Tips relevant to lines: `graphite_grain.gih`, `chalk*.png/gih`, `bristles_*`, `rake_*`, `oil_bristle.png`, `watercolor.gih`, `chisel_*`. — [bundle, meta.xml](https://github.com/KDE/krita/blob/master/krita/data/bundles/Krita_4_Default_Resources.bundle)
- **Krita 3 default bundle**: also "CC-0"; a 2018 commit corrected a typo ("CC-BY-0") to CC-0. — [bundle](https://github.com/KDE/krita/blob/master/krita/data/bundles/Krita_3_Default_Resources.bundle), [commit e07564975](https://github.com/KDE/krita/commit/e07564975)
- **Krita RGBA bundle** (Miranda, thick paint): licence field says "Same as default brushes in Krita". Only indirect; ask or skip. — [bundle](https://github.com/KDE/krita/blob/master/krita/data/bundles/RGBA_brushes.bundle)
- **Conflict**: Krita's `krita/data/README` says brush tips shipped there are **CC BY 3.0** (Revoy, Blender Foundation, Miranda), with an exception for defaults in open-source software. The loose `patterns/01_canvas.png` … series came in as a Revoy texture pack with no licence in the commit message. Take assets from the CC0 bundles only and record provenance. — [krita/data/README](https://github.com/KDE/krita/blob/master/krita/data/README), [commit c4f86a536](https://github.com/KDE/krita/commit/c4f86a536)
- **David Revoy bundles 2023-01 (38 brushes) and 2025-01**: the licence section says CC-0 for the brushes, CC BY for demo pictures; the page footer says CC BY 4.0 "with additional custom rules". The section naming the brushes is the specific statement, but the footer clash should be cleared with the author. — [2023-01](https://www.davidrevoy.com/article953/krita-brushes-2023-01-bundle), [2025-01](https://www.davidrevoy.com/article1060/krita-brushes-2025-01-bundle)
- **Revoy "Five traditional textures"** (real paint; includes a dry stroke): a search summary called them public domain/CC0, but the page as read shows CC BY 4.0 with custom rules. Treat as **not** CC0. — [page](https://www.davidrevoy.com/article263/five-traditional-textures)
- **ambientCG**: CC0 1.0; raw files may be included in a project; no limits on embedding stated. Has paper materials, no brush strokes confirmed. — [licence](https://docs.ambientcg.com/license/)
- **nylnook-krita-brushes**: CC0-1.0 per GitHub; last push 2016. — [repo](https://github.com/nylnook/nylnook-krita-brushes)
- **Raghukamath's Brush Pack**: 30 texture-based Krita brushes, CC0 [snippet]. — [KDE Store](https://store.kde.org/p/1164756)
- **OpenGameArt**: ~100 grunge brushstrokes and splatters, twelve watercolour textures, both listed CC0 [snippet; site returned 403]. User uploads, so origin needs checking. — [brushstrokes](https://opengameart.org/content/100-grunge-brushstrokes-and-splatters-set), [watercolour](https://opengameart.org/content/cc0-watercolor-textures)
- **GIMP data**: new brushes/patterns are *expected* to be CC0, but the licence file admits older files cannot be clearly licensed. Avoid old files. — [gimp-data LICENSE](https://github.com/GNOME/gimp-data/blob/HEAD/LICENSE)

### Inferences
- Strongest legal position: **make our own**. Generate noise, paper and graphite tips procedurally, and scan our own strokes. A dozen scanned pencil, charcoal, ink and dry-brush strokes on two papers would cover most needs. Use CC0 packs as a supplement.
- Ship an `ASSETS.md` or SPDX/REUSE sidecar per file: source URL, author, licence, date, hash.
- Do not ship tips extracted from Photoshop, Procreate, Clip Studio or paid packs, even when a user's file can be read.

### Gaps
- Individual tips inside the Krita bundles were not traced to their authors; CC0 is the packager's declaration.
- Open Brush: licence of individual texture files not checked beyond the repository licence.
- No CC0 set of clean, high-resolution, scanned pencil/charcoal strokes was confirmed.

## 4. Preset formats, import, and how to describe a stroke style

### Takeaway
Use an **own, small, versioned JSON format** (with textures by relative path, or zipped with them) that maps one-to-one to USD attributes. `.myb` is the only existing format that is open, documented by permissive code and CC0-stocked, so import that first; `.abr` tips second. Nobody appears to have published a USD or MaterialX schema for brush strokes, so a small applied API schema would be new ground.

### Cited Findings

| Format | Container | Documentation | Notes |
|---|---|---|---|
| `.myb` (MyPaint) | JSON: settings → base_value + inputs curves | Open: [brushsettings.json](https://raw.githubusercontent.com/mypaint/libmypaint/master/brushsettings.json) | No images; 2.x brushes can crash libmypaint < 1.5 — [README](https://github.com/mypaint/mypaint-brushes) |
| `.kpp` (Krita) | PNG preview with text chunks `version` ("2.2" or "5.0") and `preset` (XML); 5.0 embeds linked resources | [kis_paintop_preset.cpp](https://github.com/KDE/krita/blob/master/libs/image/brushengine/kis_paintop_preset.cpp) (LGPL-2.0+) | The preview image **is** the file |
| `.bundle` (Krita) | ZIP: mimetype, meta.xml (author, licence, dates), META-INF, brushes, patterns, paintoppresets, preview.png | read from the shipped bundles | Carries a **licence field** |
| `.abr` (Photoshop) | v1/2 records; v6–10 `8BIM` sections `samp` (tips), `patt`, `desc` (descriptor), `phry` (folders) | Adobe published nothing beyond Photoshop 6 — [notes](https://github.com/sandyseacastle/brush-converters/blob/main/docs/abr-format.md); MIT readers [ag-psd](https://github.com/Agamnentzar/ag-psd), [brush-viewer](https://github.com/jlai/brush-viewer) (tips only, v6–10) | Tips are 8/16-bit coverage masks |
| `.brush` / `.brushset` (Procreate) | ZIP with `Brush.archive` (Apple keyed-archive plist) + shape/grain images | [MIT reader](https://github.com/sandyseacastle/brush-converters/tree/main/lib/procreate) | May refer to Procreate's built-in images not in the file |
| `.sut` (Clip Studio) | SQLite database; ~185 columns; images in tar → C2F container | [notes](https://github.com/sandyseacastle/brush-converters/blob/main/docs/csp-internals.md) | First 5,120 bytes of each image layer are **encrypted**; the tool reads the rest without decrypting |
| Pencil+ 4 | 3ds Max presets are text files `pencil+4_preset_line_brush.txt` / `…_stroke.txt`; maps are not saved in brush presets [snippet] | [file list](https://docs.psoft.co.jp/pcl400w/en/latest/install/file.html) | JSON is written by the separate Pencil+ 4 Bridge (earlier project notes) |
| Google Ink | protobuf `BrushFamily`: PNG textures by id, developer comment, `min_version`, fallback families | [brush_family.proto](https://github.com/google/ink/blob/main/ink/storage/proto/brush_family.proto) | Best model for **versioning and fallback** |

- The ABR and SUT notes state that they are AI-generated but tested against real files; treat details as leads, not as a specification. — [abr-format.md](https://github.com/sandyseacastle/brush-converters/blob/main/docs/abr-format.md)
- Converters report that no conversion between engines is exact and list what was lost. — [brush-converters](https://github.com/sandyseacastle/brush-converters)
- EU law: the CJEU held (SAS v WPL, C-406/10, 2 May 2012) that a program's functionality, language and data-file format are not protected as expression under the Software Directive, though a format might qualify under general copyright if it is an own intellectual creation [snippet]. — [WIPO Lex](https://www.wipo.int/wipolex/en/judgments/details/1728), [Kluwer](https://legalblogs.wolterskluwer.com/copyright-blog/decrypting-the-code-cjeu-sas-vs-world-programming/)

**MaterialX, OSL, OpenUSD**
- MaterialX's NPR library is version 2.0 (July 2024) and still holds only `viewdirection`, `facingratio` and `gooch_shade`. Nothing for strokes, lines or outlines. — [NPR spec](https://github.com/AcademySoftwareFoundation/MaterialX/blob/main/documents/Specification/MaterialX.NPRSpec.md), [nprlib_defs.mtlx](https://github.com/AcademySoftwareFoundation/MaterialX/blob/main/libraries/nprlib/nprlib_defs.mtlx)
- The OpenUSD-proposals folder contains no proposal for strokes, brushes or NPR. — [proposals](https://github.com/PixarAnimationStudios/OpenUSD-proposals/tree/main/proposals)
- The nearest attempt is Autodesk's LineStyle proposal (dash-dot patterns, screen-space widths), still an open pull request, last updated 28 October 2025. — [PR #60](https://github.com/PixarAnimationStudios/OpenUSD-proposals/pull/60)
- Blender's USD module has writers for curves and hair; no Grease Pencil writer is present. — [io/usd/intern](https://github.com/blender/blender/tree/main/source/blender/io/usd/intern)

### Inferences
- **Import order**: `.myb` (easy, lawful, 196 CC0 presets) → `.abr` tip images → Krita `.bundle` tips/patterns. Skip `.sut`: the encryption raises circumvention questions that are not worth it. Read files the user supplies; never redistribute them.
- **Clean room**: write readers from permissive sources (ag-psd, brush-viewer) or behaviour, not from Krita or GIMP code.
- **MaterialX as container: no.** It describes shading at a surface point; it has no notion of arc length, stroke neighbours, placement or path change. It is sensible as an **optional pattern input**: a graph evaluated on (u along, v across, paper x/y, seed) returning density or colour. OSL has the same limits plus a heavy dependency. A full node graph is overkill at first; a fixed stage list with curve modifiers covers nearly every product surveyed.
- **Suggested format**

```json
{
  "schema": "linebrush/1", "id": "pencil_2b", "version": 3,
  "name": "Pencil 2B", "medium": "pencil", "tags": ["dry", "grainy"],
  "license": "CC0-1.0", "author": "", "source": "",
  "knobs": { "size": 2.0, "darkness": 0.8, "roughness": 0.5, "wobble": 0.2, "taper": 0.3 },
  "path":  { "wobble": {}, "overshoot": 0, "copies": 1, "splitAngle": 60 },
  "coats": [ {
    "tip":   { "kind": "round|image|nib|bristle", "hardness": 0.4, "aspect": 1, "angle": 0, "follow": true },
    "place": { "mode": "stamp|continuous", "spacing": 0.25, "scatter": 0.1 },
    "grain": { "source": "noise:graphite", "scale": 1, "depth": 0.7, "anchor": "paper|stroke|object" },
    "paint": { "flow": 0.4, "opacity": 0.9, "selfOverlap": "discard|accumulate", "blend": "multiply" },
    "modulate": [ { "from": "arc|curvature|direction|depth|light|noise", "to": "size", "curve": [[0,0.2],[0.2,1],[1,0.3]] } ]
  } ],
  "vector": { "fallback": "outline", "maxShapes": 200 }
}
```
- Design rules taken from the survey: spacing in units of radius (Ciallo, Krita auto-spacing); linearised opacity (libmypaint); coats plus preference list (Ink); version number and minimum engine version (Ink); licence and author fields (Krita bundle); one explicit **vector fallback** per preset (new, needed because SVG cannot hold every look).
- In USD: a codeless applied API schema with an asset path to the preset plus the five knobs as ordinary, animatable attributes. Users override knobs in the scene; the preset file stays untouched.

### Gaps
- Pencil+ JSON structure not seen; no public description found. The preset files are not documented as an exchange format.
- GitHub code search for brush/stroke schemas gave nothing relevant, but it is not exhaustive; studio-internal schemas may exist.
- US law on reading proprietary formats was not researched.

## 5. What do programs write to SVG and PDF, and what survives?

### Takeaway
Variable width always becomes **filled outlines**; texture is **dropped, rasterised or exploded into many shapes**. SVG has no variable-width stroke and none is coming. The safest portable form is plain filled paths plus, for texture, an optional embedded bitmap or mask.

### Cited Findings
- **SVG standard**: a 2013–14 proposal (`stroke-profile-widths`, `-positions`, `-repeat`) was never adopted. — [W3C wiki](https://www.w3.org/Graphics/SVG/WG/wiki/Proposals/Variable_width_stroke). In September 2024 its author explained that browsers invest little in new SVG features and that missing graphics-library support is a hurdle; the issue was closed with "draw the shape and fill it" as the workaround. — [svgwg #953](https://github.com/w3c/svgwg/issues/953)
- **Blender Grease Pencil**: with uniform width → `<path>` with `stroke-width`; otherwise each stroke is turned into an **outline and filled** with the stroke colour, one opacity per stroke, optional resampling length. The code notes that self-overlapping outlines leave holes under the even-odd rule. No image or texture is written. — [SVG exporter](https://github.com/blender/blender/blob/main/source/blender/io/grease_pencil/intern/grease_pencil_io_export_svg.cc), [shared code](https://github.com/blender/blender/blob/main/source/blender/io/grease_pencil/intern/grease_pencil_io.cc). PDF goes through libharu with a constant alpha per stroke. — [PDF exporter](https://github.com/blender/blender/blob/main/source/blender/io/grease_pencil/intern/grease_pencil_io_export_pdf.cc)
- **Freestyle SVG add-on**: `fill:none` paths with **one** `stroke-width` taken from the line style; thickness changes and textures are not written. — [render_freestyle_svg.py](https://github.com/blender/blender-addons/blob/main/render_freestyle_svg.py)
- **Clip Studio Paint**: SVG holds line data only: brush size, main colour, opacity, sharp angles; the brush tip shape is not kept [snippet]. — [CSP Tips](https://tips.clip-studio.com/en-us/articles/5858)
- **Inkscape PowerStroke**: computed outline in the standard `d`, original in `inkscape:original-d`; other programs see the filled result only, Inkscape can still edit it [snippet]. — [PowerStroke wiki](https://wiki.inkscape.org/wiki/PowerStroke), [forum](https://inkscape.org/forums/extensions/triying-to-write-an-extension-that-create-offsets)
- **Illustrator**: brushes become many objects, with user reports of large files and slow-downs; SVG export can rasterise transparent art and strokes with gradients; scatter brushes have shown edge artefacts in PDF [snippets, user forums]. — [slow brushes](https://community.adobe.com/t5/illustrator-discussions/using-brushes-slows-illustrator-way-down/td-p/10998862), [file size](https://community.adobe.com/t5/illustrator-discussions/the-brush-strokes-the-big-file-size-problem/m-p/10735473), [scatter artefacts](https://community.adobe.com/t5/illustrator-discussions/artefacts-outlines-in-scatter-brush/m-p/14777936), [Wikimedia guide](https://commons.wikimedia.org/wiki/User:KDS4444/Help:Illustrator)
- **Affinity Designer**: a user reports rasterised images in SVG export; textured brushes cannot be expanded [snippet]. — [forum](https://forum.figma.com/t/affinity-sig-elements-displacing/40605/4), [RetroSupply](https://support.retrosupply.co/article/82-why-can-i-not-expand-my-affinity-designer-vector-brushes)
- **Pencil+ 4 EPS**: only base colour and size (maps ignored), no random dashes (earlier project notes). — [File Output](https://docs.psoft.co.jp/pcl400w/en/latest/reference/FileOutput.html)
- **Google Ink**: its outline (path) route is meant to match PDF objects and allows only solid colour or tiling texture. — [brush_paint.h](https://github.com/google/ink/blob/main/ink/brush/brush_paint.h)

### Inferences

| Output form | Editable | Survives import elsewhere | File size | Good for |
|---|---|---|---|---|
| `<path>` with stroke-width | best | everywhere | tiny | technical pen |
| Filled outline (nonzero rule) | as shape | everywhere | small | ink, nib, taper, marker |
| Bundle of thin outlines | as shapes | everywhere | medium/large | bristle, dry brush, sketch, hatching |
| Outline minus vector "grain" flecks | as shapes | everywhere | large | pencil, chalk (stylised) |
| Outline + `<pattern>` or `<mask>` with bitmap | partly | browsers and Inkscape well; others uncertain | medium | paper grain |
| `<filter>` (feTurbulence) | live | browsers; often lost or rasterised in editors/PDF | tiny | web preview only |
| Embedded PNG per stroke or layer | no | everywhere | large | watercolour, charcoal |

  The survival column for masks, patterns and filters is judgement from general experience and must be tested.
- Competitive opening: **none of the programs checked writes textured strokes as clean, editable vectors with the centreline kept**. Do what Inkscape does: filled outline in `d`, plus centreline, widths and preset id in a private namespace or `data-*`.
- Offer three export modes: *clean* (outlines), *rich vector* (bristles and flecks with a shape budget), *hybrid* (vector outline + bitmap mask).

### Gaps
- No tested matrix of masks/patterns/filters across Illustrator, Affinity, Inkscape and Figma was found. A half-day test with 6–8 sample files would settle it.
- Illustrator's official statement on bristle brushes, transparency and printing could not be read (403).

## 6. User interface, naming, and a starter library

### Takeaway
Group by **medium first**, show every preset as a **drawn stroke preview**, expose **about five knobs**, and keep the rest in an advanced panel. A starter set of about 16 styles across six media is enough and can be mostly procedural.

### Cited Findings
- Krita 4 groups with a letter prefix that fixes the order: a Eraser, b Basic/Airbrush, c Pencil, d Ink, e Marker, f Bristles, g Dry, h Chalk/Charcoal, i Wet, j Watercolor, k Blender, l Adjust, t Shapes, v Sketching/Experimental, y Texture/Screentone, z Stamp. Names read *medium–number–trait* ("Pencil-3_Large_4B", "Ink-3_Gpen"). — [Krita 4 bundle](https://github.com/KDE/krita/blob/master/krita/data/bundles/Krita_4_Default_Resources.bundle)
- MyPaint groups mostly by **author**: Dieterle, Classic, Deevad, Favorites, Ramon, Experimental, Tanda, Kaerhon. — [order.conf](https://github.com/mypaint/mypaint-brushes/blob/master/brushes/order.conf)
- p5.brush names by real tool and hardness: 2H, HB, 2B, rotring, charcoal. — [README](https://github.com/acamposuribe/p5.brush)
- Painter: libraries → categories → variants; the *method* sets basic behaviour and the *subcategory* refines it [snippet]. — [Methods](https://product.corel.com/help/Painter/540111155/Corel-Painter-en/Corel-Painter-Methods-and-subcategories.html)
- Rebelle's creator shows brush name and stroke preview on top, with reset, save as default and save as new. — [Brush Creator](https://www.escapemotions.com/products/rebelle/manual/8/interface/panel-brush-creator/)
- Procreate keeps author, date, signature and a reset point per brush, and lets the author choose stamp or stroke preview. — [handbook](https://help.procreate.com/procreate/handbook/brushes/brush-studio-settings)
- Clip Studio: a short Tool Property palette in front, the full Sub Tool Detail palette behind a wrench icon [snippet]. — [CSP Tips](https://tips.clip-studio.com/en-us/articles/534)

### Inferences
- **Five knobs for every preset**: Size, Darkness, Roughness (grain/dryness), Wobble (hand), Taper. Each drives several internal values per preset; this is the main job of preset design.
- **Naming**: `medium/tool-hardness-trait`, e.g. `pencil/2b-soft`, `ink/gpen`, `brush/dry-rake`. Plain words for the user, stable ids for files.
- **Preview**: one fixed test card per preset (S-curve with taper, straight line, sharp corner, circle, short ticks, crossing, plus a small cube and sphere). Render it in tests too, as image baselines.

| # | Preset | Technique | Vector export | Effort |
|---|---|---|---|---|
| 1 | Technical pen | constant outline | exact | exists |
| 2 | G-pen | outline, taper + curvature | exact | low |
| 3 | Calligraphy nib | ellipse/angle sweep | exact | low |
| 4 | Brush pen | outline, strong profile + edge noise | exact | low |
| 5 | Rough ink | edge displacement, ink gaps | exact | low |
| 6 | Felt marker | chisel, flat opacity, end build-up | exact, blend mode | low |
| 7 | Sketch lines | copies, overshoot, wobble | exact | low |
| 8 | Hatched/shaded edge | point links or short ticks | exact | medium |
| 9 | Pencil HB | stamps + paper grain | flecks or mask | medium |
| 10 | Pencil 4B, side of lead | wide soft stamps + strong grain | mask | medium |
| 11 | Charcoal | large noisy tip, coarse grain | mask | medium |
| 12 | Chalk / crayon | threshold grain, broken edge | flecks or mask | medium |
| 13 | Dry brush | 20–60 bristles + ink depletion | bundle of outlines | medium |
| 14 | Oil/rake | bristles + colour variation | bundle | medium |
| 15 | Watercolour line | soft body + dark wet edge + slow noise | mask/bitmap | high |
| 16 | Airbrush | analytic integral | gradient/bitmap | low |

- **Suggested order**: (a) format, knobs, preview card, presets 1–7 (all exact vector); (b) stamp + grain raster stage for 9–12 with linearised opacity and paper anchor; (c) bristle bundles 13–14, after a patent check; (d) watercolour edge 15; (e) `.myb` and `.abr` import.
- **Recommendation**: build our own small engine rather than adopt libmypaint. It is raster-only, depends on stroke order and is tuned to stylus input; its curves and opacity formula are the valuable parts, and the ISC licence lets us reuse them. Google Ink deserves a closer look as a design template, with its behaviour graph trimmed to arc-length sources.

### Gaps
- No usability studies on brush browsers were found or searched for.
- Effort ratings are judgement, not measured.
