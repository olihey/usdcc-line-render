# Dry drawing media along a known vector path

Researched 2026-12-26. Evidence tags used below:
- **[full]** = I read the paper, source code or manual page itself.
- **[page]** = read through a page summariser, not word by word (patents, product help).
- **[abstract]** = only an abstract or search summary was available.

Nothing here has been implemented or tested. "Inferences" are mine, not the sources'. Patent remarks are pointers for a lawyer, not legal advice.

## 1. Graphite pencil: which models exist, and what matters visually?

### Takeaway
Three models are worth using, in rising cost: (a) a threshold or transfer function of stroke tone against a paper height field (Durand 2001, Kalnins 2002); (b) Sousa & Buchanan's per-grain "bite" model, with hardness, capacity, saturation and paper damage; (c) a point-cloud tip that wears down (a Disney / ETH patent application, now abandoned), which has the most complete published recipe, including colour. All three run along a fixed path with no stylus. The visible essentials are grain contact driven by pressure, saturation on overlap, valleys that stay white, and slow variation of pressure and width.

### Cited Findings

**A. Sousa & Buchanan 2000, "Observational models of graphite pencil materials" [full]** — [author-hosted PDF](https://ires.cpsc.ucalgary.ca/publ/papers/2000/refs/Costa%20Sousa%20%26%20Buchanan%20'00.pdf). Built from electron-microscope images of real swatches. All items in this block are from that PDF.

- *State per paper pixel:* height `h` in [0,1]; deposited graphite, clay and wax `G, C, W`; capacity `L`. A "grain" is a 2×2 block of heights `h1..h4`.
- *Pencil:* hardness grade, lead thickness (2 mm for 9H to 4 mm for 8B, linear in between), polygonal tip shape (typical, broad, chisel), pressure coefficients in [0,1] at the tip centre and at each polygon vertex, interpolated linearly.
- *Composition by mass (graphite / clay / wax):* 9H .41/.53/.05; 6H .50/.45/.05; 4H .55/.39/.05; 2H .60/.34/.05; H .63/.31/.05; F .66/.28/.05; HB .68/.26/.05; B .71/.23/.05; 2B .74/.20/.05; 4B .79/.15/.05; 6B .84/.10/.05; 8B .90/.04/.05. (The printed 7B clay value, 0.73, is plainly a typo for about 0.07.)
- *Tilt:* the tip polygon is scaled up as slant grows, then rotated by the wrist/arm angle.
- *Steps for each tip position and each grain under the tip:*
  1. Local pressure: `p_c = p*c`, `p_ci = p*ci`, scan-converted over the tip polygon; averaged over the four grain corners to `Pa`.
  2. Grain capacity: `Tv = Fs = 500` units if the grain is flat. Otherwise `Vg = mean(hmax - hk)` and `Tv = Vg * Fv`, with `Fv` in [1000, 3000].
  3. Share per corner: `Dk = hk / sum(h)` (0.25 each if the sum is 0); `Lk += Dk * Tv`. Higher points receive more lead.
  4. Lead depth: `Dl = hmax - hmax*Pa`, clamped to at least `hmin`.
  5. Volume bitten: `Bv = Tv` if every corner is at or above `Dl`; otherwise `Bv = Tv * (h'max - Dl) / (h'max - h'min)`, where `h'k = hmax - hk`.
  6. Hardness: `Bv *= ba(grade)`, `ba` near 1 for very soft and near 0 for very hard.
  7. Distribute: `Bk = Bv * Dk`. If the corner is already full (`Tk >= Lk`), reduce it: `Bk = Bk * M^p` (M to the power p), `M` in [0.97, 0.99], `p` the pressure. This is a very mild reduction per pass.
  8. Deposit: `Gk += Gp*Bk`, and the same for clay and wax; `Tk = Gk + Ck + Wk`.
  9. Paper damage: `Ek = Dl * da(grade) * w`; `hk -= Ek`. `da` is near 1 for hard leads; `w` is 0 for thick paper and 1 for thin.
  10. Tone: `Ak = Gk / (Fs + Fv)`, `I = 1 - Ak`. Only graphite darkens; clay and wax are optically neutral.
- *Speed:* about 2e-5 s per pixel interaction on an SGI Octane, in software; about 30 s per swatch layer.
- *Observation behind it:* a soft pencil at low pressure skids over the top fibres and looks grainy; a hard pencil pressed firmly gives a light, smooth tone because it flattens the grain.
- *Validation:* side-by-side swatches and contour maps, no user study.

**B. Blender and kneaded eraser [full]** — [Sousa & Buchanan, Graphics Interface 1999](https://graphicsinterface.org/wp-content/uploads/gi1999-21.pdf)
- Extra state: a buffer the size of the tool tip holding carried lead.
- Paper to tool: `r = lm(x,y) * (ps * 0.7)`; `lm(x,y) -= r`; `buf += r`.
- Tool to paper: `r = buf * (ps * 0.5)`; `buf -= r * t`; `lm(x,y) += r`. `t` = 0.2 for a tortillon, 0.5 for a stump.
- Eraser: only the first two steps, with no buffer.
- Effect: blending fills the low grains, so tone gets smoother and deeper.

**C. Pencil line primitive for 3D outlines [full]** — [Sousa & Buchanan 1999, Eurographics](https://ires.cpsc.ucalgary.ca/publ/papers/1999/refs/Costa%20Sousa%20%26%20Buchanan%20'99a.pdf). The closest prior work to a renderer that draws lines from a 3D scene.
- A stroke is a path plus a "character function" of path position with seven channels: pressure, tip shape, pressure coefficients, waviness, finger distance, slant, wrist angle. The tip polygon is stamped at every pixel along the path.
- Outline presets (their Table 1): *Uniform* 2B, pressure 0.7, slant 10–45°; *Accent* HB or B, pressure = 1 − edge lightness, slant 30°; *Sketchy* F, HB or 4B, pressure 0.4, 0.8 or 1 − t, slant 20–40°. The tip stays perpendicular to the path.
- Waviness functions include `a*sin(t) + sin(a*t)` and a sine whose amplitude and wavelength carry noise.
- Tone comes from pressure `p = 1 - tone` and number of passes, or from changing grade (6B, 4B, 2B, HB, 2H, 4H, 6H).
- Timing: 7–20 s for church models of 93–298 edges on 1999 hardware.

**D. Threshold strokes [full]** — [Durand, Ostromoukhov, Miller, Duranleau, Dorsey 2001](https://graphics.cs.yale.edu/sites/default/files/strokes.pdf). Strong fit for vector paths: strokes are poly-Bézier skeletons, and the image is regenerated at any resolution.
- State: threshold image `T(x,y)`, coverage count `n(x,y)`, target tone `I`, smudge map.
- Steps: warp a flat-histogram stroke texture along the curve with a random shift per stroke; combine overlaps with MAX; flatten the histogram; compare with tone.
- Flattening: the maximum of `n` uncorrelated uniform strokes has cumulative distribution `x^n`, so apply a power by overlap count `n`.
- Soft threshold: a clamped sine step of half-width `w` (default 0.05), limited to `min(I, 1-I)` so light and dark tones are not biased.
- **Smudging is just a wider `w`**, with no transport.
- They scanned real pencil and charcoal strokes for the textures, and modelled etching strokes. About 20 Hz on an SGI Octane2.

**E. Alpha transfer by paper height [full]** — [Kalnins et al. 2002, WYSIWYG NPR](https://gfx.cs.princeton.edu/proj/wnpr/wnpr-final.pdf)
- `t(a) = h * clamp(2a) + (1-h) * clamp(2a - 1)`, then normal "over" compositing. `h` = 1 at paper peaks.
- Designed to match patterns seen in scans of real crayon and pencil. Works for any stroke colour.

**F. Real-time pencil texture [full]** — [Lee, Kwon, Lee 2006, NPAR](https://faculty.digipen.edu/~gherron/references/References/NPR/npar.pdf)
- Overlap (0 = black, 1 = white): `c' = ct - mu_b * ct * (1 - cs)`, `mu_b` 0.1–0.3. Darkening shrinks as layers build.
- Valleys stay white: where paper is still nearly white, scale the darkening by a further `mu_w` of 0.3–0.5.
- Directional grain: `c' = c + mu_p * dot(d, n)`, `d` = stroke direction, `n` = paper normal, `mu_p` 0–0.1.
- Contours: 3–5 overlaid copies, each displaced by `a*sin(b*x + c) + r`, look best.

**G. Wearing point-cloud tip [full text of the description]** — [US 2011/0249007 A1, Disney; inventors Kuster, Schmid, Sumner, Gross](https://patents.google.com/patent/US20110249007A1/en), listed there as **abandoned**. Input is a stroke as a point sequence, so it maps directly onto a vector path.
- Tip: about 1,000 points sampled on a modified cone (width, angle, flatness). Paper: grid of pixel-sized cells with a height (typically Perlin noise) and colour.
- Footprint: tilt the tip, sort points by depth `d`, add the deepest first until `D >= p * scale` (example scale 0.5), with `D += k * sampleDensity * (d_k - d_k+1)`. The nominal paper surface sits at the last added point.
- Attachment: `mu = mu0*(1 - h/hsat) + mu1*h/hsat` for `h <= hsat`, else `mu1`, where `h` is the existing pigment layer height. Example values `hsat` 0.5, `mu0` 0.2, `mu1` 0.05.
- Layer thickness: `mu * overlap`; `overlap` = share of the cell height that is penetrated, 0 if negative.
- Colour: Kubelka-Munk per RGB channel. The user picks a colour `Rw`; `Rb = alpha * Rw` (default alpha 0.5); derive `S, K`; clamp `K` at 1 because pencil is more opaque than paint. Layers combine as `R = R1 + T1²R2/(1-R1R2)`, `T = T1T2/(1-R1R2)`; over paper `R + T²Rp/(1-R*Rp)`.
- Wear: each touching point moves up by 1/1000 of its depth; that factor stands in for hardness. Lines widen slightly as the tip blunts.
- Stated to cover graphite, coloured and charcoal pencil, chalk, oil chalk and crayon.

**H. Statistics from scanned lines [full preprint]** — [AlMeraj, Wyvill, Isenberg, Gooch, Guy 2009](https://tobias.isenberg.cc/personal/papers/Meraj_2009_AMU.pdf)
- Scanned 2H to 8B; stored a grey histogram and a 256×256 co-occurrence matrix per grade.
- Cross-section is a bell shape: darkest in the middle, lighter outward.
- Synthesis: random greys by that profile, then repeatedly replace neighbour pairs absent from the matrix, then one Gaussian pass.
- Path: minimum-jerk curve `x = x0 + (x0-xf)(15τ⁴ - 6τ⁵ - 10τ³) + D`, `D` random in ±5 px, as Catmull-Rom control points.
- Short lines (up to 10 cm) kept near-constant width and grey; long lines varied more. Line orientation made no noticeable difference.
- The authors report viewers could not tell the synthetic lines from hand-drawn ones ([abstract](https://research.rug.nl/en/publications/mimicking-hand-drawn-pencil-lines/)).

### Inferences
- **Closed-form version for a known path.** For each pixel, get path position `s` and offset `v`, evaluate pressure profile `P(s,v)`, and treat contact as `h(x,y) > 1 - P`, softened by a width `w`. Deposit is contact × dwell length × softness, passed through a saturating curve. This is steps 4–8 of model A without stepping a tip, needs no canvas state for one stroke, and can be evaluated in tiles in any order.
- **State is only needed for** true layering (capacity, wear, damage), smudging and erasing. Those require a fixed stroke order and a paper buffer, which offline final frames can afford.
- **Order of visual value (my judgement):** paper contact; saturation and white valleys; bell-shaped cross-section; pressure and width variation; tip wear; directional grain; damage by hard leads. Clay/wax tracking has no optical effect in model A except diluting graphite, so a single "darkness ceiling" per grade can replace it.
- For determinism, seed every random draw from (stroke ID, arc-length step), not from draw order.

### Gaps
- `ba(grade)` and `da(grade)` are described only as ranges in the sections I read; no numbers. They must be tuned.
- No source ranks the visual importance of the effects; no controlled comparison between these models was found.
- No code by the original authors was found for models A–D, G or H. I did not check whether patent application G has foreign counterparts.

## 2. Wax crayon, charcoal, pastel, chalk, coloured pencil

### Takeaway
Wax crayon has a complete, reproducible algorithm with parameter and colour tables. Pastel, charcoal and coloured pencil have dedicated papers, but their full texts were not reachable; Murakami's two-page note is the exception and gives a very cheap method for soft media.

### Cited Findings

**Wax crayon — Rudolf, Mould, Neufeld 2005 [full]** — [PDF](https://people.scs.carleton.ca/~mould/papers/crayon-cgf.pdf)
- *State:* per paper cell a stack of wax layers (height, colour, transmittance, scattering); the crayon is a 2D height mask that wears, and can also carry picked-up wax. Per-cell area weights prevent stepping on strokes under 20° from an axis.
- *Per point on the line:*
  1. **Height:** find by bisection the crayon height at which `sum(lambda * penetration) = force`.
  2. **Reclaim:** carve existing wax into the cells ahead (3×3 mask from the cosine with the heading, scaled by `gamma * force`).
  3. **Smear:** 3×3 mask `s = alpha*(height difference) + beta*(directional term)`, normalised to `nu`, moves wax to neighbours.
  4. **Deposit:** `mu * overlap * sin(angle between paper slope and force)`, `mu` blended from bare paper to wax by existing wax thickness.
- *Parameters:* `mu_wax` 0.5, `mu_paper` 2, `nu` 0.5, `alpha` 0.2, `beta` 0.8, `gamma` 0.35, `lambda` 0.0005, tolerance `lambda/4`.
- *Colour per layer:* `C = (t*Cl)^h * C + 1 - (1-Cl)^(r*h)`, applied bottom to top from the paper colour (`t` = transmittance, `r` = scattering, `h` = layer height; checked against their Fig. 13).
- *Crayon table (R,G,B,T,S), examples:* red .95 .45 .45 .605 .0425; yellow .95 .9 .2 .869 .0425; blue .3 .5 .9 .77 .045; black .26 .25 .245 .935 .05; white .8 .8 .78 .88 .175.
- *Speed:* 0.1–4 s per stroke on a 2.4 GHz Pentium 4; up to 1 s to colour a 500×500 image; hundreds of bytes per pixel.
- Smearing is called essential; redeposition is "arguably less important" and could be left for the final pass. The authors say pastels need a smear reaching further than 3×3.

**Pastel, charcoal, chalk, crayon by illuminated paper — Murakami, Tsuruno, Genda 2004 [full, 1 page]** — [PDF](https://history.siggraph.org/wp-content/uploads/2022/12/2004-Talks-Murakami_Surfaces-Paper-Illuminated-Using-Drawings-for-Strokes.pdf)
- Photograph the paper lit from 45° elevation in 12 directions, 30° apart. The lit image for the stroke direction acts as the height field, which gives directional grain for free.
- Blend the two nearest images by angle for stroke direction, repeat for the direction of the pressure ridge inside the stroke, and average.
- Threshold = 1 − pressure, with a soft band of 0.02. As printed, pigment is deposited where the threshold is *greater* than the value; that looks reversed against a "peaks catch pigment" convention, so check polarity.
- New pigment is reduced in proportion to pigment already there. Real time on a 2 GHz Pentium 4.
- The CGI 2005 paper extends this ([bibliography](https://isgwww.cs.uni-magdeburg.de/~stefans/npr/entry-Murakami-2005-MIP.html)) [abstract].

**Pastel — Van Haevre et al. 2007, "From dust till drawn" [abstract]** — [record](https://documentserver.uhasselt.be/handle/1942/4048)
- Two-way pigment exchange between stick and paper; dust breaks off the tip; both tip and paper wear. Covers soft and hard pastels and pastel pencils. The search summary also reports up to two seconds per stroke.

**Charcoal — Majumder & Gopi 2002 [abstract]** — [record](https://isgwww.cs.uni-magdeburg.de/~stefans/npr/entry-Majumder-2002-HAR.html)
- For shaded 3D surfaces, not strokes: contrast enhancement on a noise texture. Lee et al. describe it as replacing brightness by its square ([Lee 2006](https://faculty.digipen.edu/~gherron/references/References/NPR/npar.pdf)) [full].

**Coloured pencil [abstract]**
- Takagi, Nakajima & Fujishiro 1999: a volume model of paper microstructure, pigment distribution and redistribution, using line integral convolution ([record](https://isgwww.cs.uni-magdeburg.de/~stefans/npr/entry-Takagi-1999-VMC.html)). Follow-ups add water and eraser.
- Yamamoto, Mao & Imamiya 2004: an image filter that picks a limited pencil set per region and stacks stroke layers with Kubelka-Munk ([record](https://search.isc.ac/Inventory/49/1673573.htm)).

**Learned or by example**
- *RealBrush* (Lu, Barnes, DiVerdi, Finkelstein 2013): strokes synthesised from photographs of real media including charcoal, pastel and marker, with separate examples for overlaps and smudges; about 20–30 strokes per style ([paper](https://gfx.cs.princeton.edu/pubs/Lu_2013_RPW/Lu_2013_RPW.pdf); stroke count from the [university news item](https://phys.org/news/2013-09-beautiful-brushstrokes-drawn.pdf)) [abstract].
- *Neural Brushstroke Engine* (SIGGRAPH Asia 2022): a StyleGAN2-type generator conditioned on a stroke-shape image, trained on about 200 unlabelled media images ([page](https://research.nvidia.com/labs/toronto-ai/brushstroke_engine)) [page]. Its [licence](https://github.com/nv-tlabs/brushstroke_engine/blob/main/LICENSE) allows **non-commercial use only** [full], so it cannot ship in a BSD-3 project.

### Inferences
- One deposition core could cover pencil, coloured pencil, crayon, chalk and charcoal, with presets for contact softness, capacity, particle scatter, tip width and opacity. Model G above claims the same scope.
- Charcoal and pastel need two extras: a wide low-density dust halo that ignores grain, and a longer-range smear. This is reasoning from the crayon authors' remark, not a sourced recipe.
- Coloured pencil is the natural place for Kubelka-Munk layering; graphite is not, since it is close to neutral grey.

### Gaps
- The Hasselt repository now blocks automated access, and the known Majumder PDF address returns 404. I did not work around either. Both need a manual download.
- No chalk-specific model was found, and nothing on haptic or later GPU versions of dry media.
- No paper from 2023–2026 on dry-media stroke rendering turned up in several searches. That is absence from my searches, not proof.

## 3. Paper: height field, grain interaction, and animation

### Takeaway
Every model treats paper as one height value per pixel in [0,1], from noise or a scan. The choice of interaction formula changes the look more than the paper does. Products and patents both keep grain fixed to the page by default.

### Cited Findings
- Curtis et al. 1997 is the common ancestor: a pseudo-random height field scaled to [0,1], with no fibre model ([PDF](https://www.cs.princeton.edu/courses/archive/fall00/cs597b/papers/curtis97.pdf)) [full].
- Sousa & Buchanan use the same, or the grey values of a scanned sheet ([PDF](https://ires.cpsc.ucalgary.ca/publ/papers/2000/refs/Costa%20Sousa%20%26%20Buchanan%20'00.pdf)) [full].
- The crayon paper convolves uniform noise with a 9×9 quarter-arc mask for rough construction paper, and notes that scanned intensity is not a true height ([PDF](https://people.scs.carleton.ca/~mould/papers/crayon-cgf.pdf)) [full].
- p5.brush (MIT) uses `0.55*noise(q) + 0.25*noise(2.1q) + 0.20*noise(rotated q, stretched 0.18 × 1.6)` for tooth, fine tooth and fibres, then `clamp((h-0.5)*2.2 + 0.5)` ([source](https://github.com/acamposuribe/p5.brush/blob/main/src/fill/paper_height.glsl)) [full]. It uses this for watercolour fills only.
- **Counter-evidence:** p5.brush added paper tooth to strokes in 2.4.0 and removed it in 3.0.0, because brushes with their own texture only looked duller ([rendering notes](https://github.com/acamposuribe/p5.brush/blob/main/docs/rendering.md)) [full].

**Interaction formulas** (`d` = stroke alpha, `h` = height with peaks high, `x` = 1 − h, `s` = strength)

| Name | Formula | Source |
|---|---|---|
| Peak/valley transfer | `h*clamp(2d) + (1-h)*clamp(2d-1)` | [Kalnins 2002](https://gfx.cs.princeton.edu/proj/wnpr/wnpr-final.pdf) |
| Soft threshold | sine step of width `w` between `T` and tone | [Durand 2001](https://graphics.cs.yale.edu/sites/default/files/strokes.pdf) |
| Subtract | `max(0, d - (x + 1 - s))` | [Krita design task](https://phabricator.kde.org/T14345) |
| Height | `clamp(d/(1-s') - (1-s') - x)`, `s' = 0.99s` | same |
| Height, Photoshop-like | `clamp(10*s*d - x)` | same |
| Linear Height | max of the Height value and `(d/(1-s') - (1-s')) * (1-x)` | [Krita source, GPL-2.0-or-later](https://github.com/KDE/krita/blob/master/libs/ui/tool/strokes/KisMaskingBrushCompositeOp.h) |
| Hard Mix, Photoshop-like | `clamp(3*d - 2*(1 - tex*s))` | [Krita design task](https://phabricator.kde.org/T14345) |

(In the Krita rows `x` is the texture value being subtracted. Krita is GPL: study only.)

**Grain fixed to the page or moving with the stroke**
- Procreate offers both: *Texturized* stays static like a stencil; *Moving* drags grain with the stroke ([handbook](https://help.procreate.com/procreate/handbook/brushes/brush-studio-settings)) [page].
- Autodesk's vector pencil patent samples noise in page space so strokes share one paper, and the pattern stays put when an element moves ([US 8,081,187](https://patents.google.com/patent/US8081187)) [page].
- Microsoft's pencil patent uses both at once: a fixed paper texture plus a noise texture offset by distance along the stroke ([US 10,235,778](https://patents.google.com/patent/US10235778B2/en)) [page].
- For animation, Bénard, Bousseau & Thollot 2011 is the survey of the trade-off between flat 2D look, motion and continuity ([record](https://diglib.eg.org/handle/10.1111/v30i8pp2367-2386)) [abstract].

### Inferences
- Use two fields: a **page-fixed paper height** and a **path-fixed variation** (pressure flutter, lead specks) indexed by arc length.
- For animation, page-fixed grain is physically right for a drawing on one sheet, but moving lines will appear to slide over it (the "shower door" look). Offer three modes: fixed; fixed but re-seeded every N frames, as on twos; and attached to the stroke.
- Define paper in physical units (mm and dpi) so grain does not change with output resolution. Durand's flat-histogram step is worth applying to the paper, so that pressure maps linearly to covered area.

### Gaps
- No public measured height data set for drawing paper was found, and no fibre-level paper model aimed at drawing beyond Takagi's (abstract only).

## 4. Ballpoint, technical pen, fineliner, marker

### Takeaway
Graphics literature has almost nothing specific to ballpoint or fineliner, but forensics has real measurements. Franke & Rose drew lines with a robot at known force using 30 pens; the three pen classes differ clearly in tone distribution, and that is enough to build presets.

### Cited Findings

**Measured ink deposition — Franke & Rose 2004 [full]** — [PDF](https://rdg.ext.hitachi.co.jp/iwfhr9/AfterWS/IWFHR9-Proceedings/docs/029_x_franke-Ink-Dep.pdf)
- Set-up: 0.2–4.8 N, 16.5 mm/s, 55° pen tilt, 80 g/m² laser paper, scanned at 300 dpi, 10 pens per class.

| Class | Grey mean / std / range (example pen) | Shape | Response to force |
|---|---|---|---|
| Solid (pencil) | 171 / 18 / 83 | symmetric bell | steady, nearly linear darkening |
| Viscous (ballpoint) | 92 / 50 / 162 | skewed, widest | strongly non-linear, then saturates |
| Fluid (fineliner, rollerball, felt tip) | 31 / 12 / 40 | narrow, symmetric | almost none |

- Ballpoint at low force colours only raised fibres, like pencil; at higher force it flattens or grooves the paper and becomes uniform.
- Fluid ink soaks in evenly; under 5% of pixels are lighter, from partly coloured fibres at the edges.
- Fitted curves (relative intensity, 1 = light): solid `-0.0008f³ + 0.0157f² - 0.1498f + 0.7462`; viscous `-0.0011f³ + 0.0027f² - 0.2376f + 0.7537`; fluid `-0.0006f³ + 0.0116f² - 0.0902f + 0.3713`.
- **Do not use these with `f` in newtons.** Evaluated that way they miss the paper's own plot, and the viscous curve goes negative above about 3 N. Using `f` = measurement index 1–9 (for 0.2, 0.8, 1.3, 1.8, 2.5, 3.0, 3.6, 4.2, 4.8 N), solid gives 0.61 to 0.09 and fluid 0.29 to 0.06, matching the plot. Viscous also fits only if its square term is 0.027, not 0.0027 (0.54 to 0.00). This correction is my own calculation.
- Speed effects were not measured reliably.

**Marker**
- Autodesk, [US 7,714,866](https://patents.google.com/patent/US7714866B2/en) [page]: base stroke in a dry colour; a stencil count of overlapping faces builds a mask (example 0.2 per overlap); opacity is added near stroke ends by distance along the path; the mask is blurred; a second "wet" colour is drawn through it. Optional skewed high- and low-frequency noise gives a dry-marker look.
- p5.brush marker (MIT) [full, [vertex](https://github.com/acamposuribe/p5.brush/blob/main/src/stroke/dots.vert) and [fragment](https://github.com/acamposuribe/p5.brush/blob/main/src/stroke/dots.frag) shaders]: closely spaced jittered dots; round or flat nib at a fixed angle; sparse page-fixed pits that take extra ink, stretched 1.2–2.8× along the stroke; extra ink where the nib rests, at 9 end-cap stamps with pressure ramping 0.85 to 1.15.

### Inferences
- **Ballpoint preset:** pencil-style contact at low pressure, blended to full coverage as pressure rises, with a steep saturating curve; narrow width range; slow tone drift along the path; occasional skips and small blobs, most plausibly at tight turns and restarts (the blob part is general knowledge, not sourced here).
- **Technical pen / fineliner preset:** nearly constant width and tone; edge roughness of a fraction of a paper fibre; a slightly larger, darker dot at line ends and pauses. Dwell can be derived from the path: slow at ends and high curvature.
- **Marker preset:** within one stroke, combine by MAX so self-overlap at joints does not darken; across strokes, add in absorbance (log) space. Streaks are noise indexed by (offset across the nib, slow function of arc length).

### Gaps
- No graphics paper on ballpoint blobs, striations or skipping. No quantitative source for ink pooling at line ends. No physical model of alcohol-marker overlap.

## 5. Hatching, shading and stippling, only as reuse of the same strokes

### Takeaway
What transfers to a line renderer is the *nesting* rule (dark tones contain the strokes of lighter ones) and tone control by pressure and pass count, not surface texturing.

### Cited Findings
- Praun et al. 2001: strokes in lighter tone and coarser scale images are subsets of the darker and finer ones, which keeps hatching stable while tone or scale changes ([PDF](https://gfx.cs.princeton.edu/proj/hatching/hatching.pdf)) [skimmed at the relevant sections].
- Sousa & Buchanan's mark-making primitive builds hatching, zigzag and feathering from the same pencil stroke, with parameters for length, angle and spacing ([PDF](https://ires.cpsc.ucalgary.ca/publ/papers/1999/refs/Costa%20Sousa%20%26%20Buchanan%20'99a.pdf)) [full].
- They extended Winkenbach & Salesin's pen-and-ink stroke, which carries waviness and pressure functions along a path (same PDF) [full; the original was not read].
- Kalogerakis et al. 2012 learn hatching level, orientation, spacing, intensity, length and thickness from one artist's drawing, but not waviness or stroke texture ([paper](https://geometry.stanford.edu/lgl_2024/papers/knbh-lhpii-12/knbh-lhpii-12.pdf)) [abstract].

### Inferences
- If hatch paths are ever supplied as curves, give each a fixed priority number and draw it only when tone exceeds that number. That is nesting without textures.
- Stippling is the same deposition evaluated at points instead of along a path.

### Gaps
- Stippling was not researched further, given the lines-only scope.

## 6. What do products do, and what is the simplest accepted pencil?

### Takeaway
The products whose documentation I could read all expose the same scheme: a small shape stamped densely along the path, combined with a grain image, with pressure and tilt curves. Their documentation does not describe a physical pencil simulation. So stamp plus page-fixed grain, using a height-type formula rather than plain multiply, is the baseline to match first.

### Cited Findings
- **Krita:** 16 texture modes including Multiply, Subtract, Height, Linear Height and Hard Mix; pressure can drive texture strength ([manual](https://docs.krita.org/en/reference_manual/brushes/brush_settings/texture.html)) [page].
- **Procreate:** shape stamps plus grain (static or moving), depth, and pressure and tilt curves; tilt settings work best between 30° and 90° ([handbook](https://help.procreate.com/procreate/handbook/brushes/brush-studio-settings)) [page].
- **Clip Studio Paint:** texture density linked to pressure or speed; nine modes including Subtract, Hard mix and Height; a switch applies texture per stamp or per stroke ([manual](https://help.clip-studio.com/en-us/manual_en/810_subtools/T.htm)) [page].
- **Corel Painter:** a Grain value for how deep a stroke reaches into the paper, a minimum, a direction, jitter and random rotation ([help](https://product.corel.com/help/Painter/540111162/Corel-Painter-en/Corel-Painter-Grain-controls.html)) [page]. "Grainy Hard Cover" is the basis of many chalk and charcoal variants ([methods](https://product.corel.com/help/Painter/540111162/Corel-Painter-en/Corel-Painter-Methods-and-subcategories.html)) [abstract].
- **Adobe Fresco:** Photoshop-compatible stamp brushes grouped as Pencil, Pastel, Graphite, Crayon and Chalk ([help](https://helpx.adobe.com/fresco/desktop/draw-paint-animate-and-share/pixel-brushes.html)) [abstract].
- **Microsoft ink pencil** ([US 10,235,778](https://patents.google.com/patent/US10235778B2/en)) [page]: round stamps every 5–20% of their diameter, a fixed paper texture plus path-offset noise, subtract-and-clip by pressure and distance from the centre.
- **Stamps on vector lines:** for an edge of length L with radii r0, r1 and `cosθ = (r0-r1)/L`, the stamps covering a pixel lie between the roots of `(1-cos²θ)x² + 2(r0 cosθ - xp)x + xp² + yp² - r0² = 0`; loop only over those ([tutorial](https://shenciao.github.io/brush-rendering-tutorial/Basics/Stamp/)) [page]. The matching paper is Ciallo, SIGGRAPH 2024 ([record](https://research.adobe.com/publication/ciallo-gpu-accelerated-rendering-of-vector-brush-strokes)) [abstract].
- **p5.brush presets (MIT)** [full, [stroke.js](https://github.com/acamposuribe/p5.brush/blob/main/src/stroke/stroke.js)]: no paper at all; grain is random skipping of tiny dots. Each step draws a dot only if `random < grain * pressure`, scatters it across the line, and sizes it by pressure².

| Preset | weight | scatter | sharpness | grain | opacity (of 255) | spacing |
|---|---|---|---|---|---|---|
| pen | 0.3 | 0.15 | 0.9 | 0.7 | 150 | 0.1 |
| technical pen ("rotring") | 0.15 | 0.05 | 0.7 | 0.9 | 210 | 0.1 |
| 2B | 0.3 | 0.75 | 0.45 | 0.8 | 180 | 0.1 |
| HB | 0.3 | 0.6 | 0.3 | 0.7 | 170 | 0.1 |
| 2H | 0.2 | 0.6 | 0.3 | 0.75 | 120 | 0.1 |
| coloured pencil | 0.35 | 0.55 | 0.8 | 0.7 | 75 | 0.1 |
| crayon | 0.33 | 1.9 | 0.75 | 2 | 159 | 0.07 |
| charcoal | 0.35 | 1.5 | 0.68 | 2 | 120 | 0.03 |

### Inferences
- **Simplest pencil to build first:** dense evaluation along the path, bell-shaped cross-section, page-fixed height field, Kalnins or Height formula, pressure noise along arc length, and darkening that saturates. Acceptance by artists is inferred from how widely products use this scheme; I found no study asking artists.
- For a CPU renderer, replace discrete stamps by an integral over the covering interval (the quadratic above gives its limits). This removes spacing artefacts and the dependence on step size.
- Accumulate deposits as `-ln(1 - alpha)` so order does not matter within one pigment; p5.brush does this for fills.

### Gaps
- Rebelle: the current manual is 21 MB, so I did not download it. Expresii and Tayasui Sketches: nothing useful found. Whether any product simulates graphite internally is unknown.

## 7. Code, licences and patents

### Takeaway
MIT and ISC code exists for study and reuse. Two Autodesk patents and one Microsoft patent are listed as active and touch this exact area, so check their claims before copying those recipes.

### Cited Findings

| Code | Licence | Use here |
|---|---|---|
| [p5.brush](https://github.com/acamposuribe/p5.brush) | MIT (read) | Presets, marker shader, spectral mixing; reusable with notice |
| [libmypaint](https://github.com/mypaint/libmypaint/blob/master/COPYING) | ISC-style text (read) | Stamp engine in C; reusable with notice |
| [mypaint-brushes](https://github.com/mypaint/mypaint-brushes) | CC0-1.0 (GitHub label) | Brush settings |
| [Krita](https://github.com/KDE/krita) | GPL-2.0-or-later (file header) | Study only |
| [Ciallo](https://github.com/ShenCiao/Ciallo) | AGPL-3.0 (GitHub label) | Study only |
| [brush-rendering-tutorial](https://github.com/ShenCiao/brush-rendering-tutorial) | no licence reported by the GitHub API | Study only unless clarified |
| [Neural Brushstroke Engine](https://github.com/nv-tlabs/brushstroke_engine) | NVIDIA, non-commercial (read) | Not usable |

| Patent (all [page]) | Google-listed status | What it covers, in short |
|---|---|---|
| [US 8,081,187](https://patents.google.com/patent/US8081187), Autodesk | active, est. expiry 2029-09-24 | Pencil on vector elements: transparency from the **product of a high-frequency noise map, a low-frequency noise map and a smooth-step edge map** |
| [US 7,714,866](https://patents.google.com/patent/US7714866B2/en), Autodesk | active, est. expiry 2028-10-29 | Vector marker: stencil overlap count, end pooling, blurred mask, wet colour over dry |
| [US 10,235,778](https://patents.google.com/patent/US10235778B2/en), Microsoft | active, est. expiry 2036-12-16 | Touchscreen pencil: stamps with a blend of paper texture and tiled, scaled or distance-offset noise |
| [US 2011/0249007](https://patents.google.com/patent/US20110249007A1/en), Disney | abandoned application | Point-cloud tip with wear |

### Inferences
- A height-threshold contact model in the line of Curtis 1997, Sousa 2000, Durand 2001 and Kalnins 2002 rests on published work that predates the Autodesk filings of 2006. Prefer it over multiplying two noise maps with an edge ramp, which is close to the wording of claim 1 of US 8,081,187.

### Gaps
- Patents were met by chance, not through a systematic search. Status is Google's estimate, and foreign counterparts were not checked.

## 8. Suggested build order (all inference)

### Takeaway
One shared core with presets covers most of the media; add stateful simulation only where it shows.

### Cited Findings
- See sections 1–6; this section adds no new sourced facts.

### Inferences
1. **Paper module:** height field in physical units, flat histogram, noise plus fibres or a user scan; page-fixed, with optional re-seeding per frame.
2. **Stateless core:** path position and offset, pressure and tilt profile, soft contact against paper height, saturating deposit. Presets: pencil grades, coloured pencil, chalk, ballpoint, fineliner.
3. **Pressure model without a stylus:** ramps at the ends, slowdown at high curvature, low-frequency noise by arc length; optionally 3–5 sketchy repeats.
4. **Layer colour:** log-space accumulation for one pigment; Kubelka-Munk for coloured pencil and crayon.
5. **Ordered, stateful mode for final frames:** per-pixel deposit and capacity, tip wear, crayon smearing, stump and eraser. Needs a fixed stroke order.
6. **Marker:** separate compositing rule (MAX within a stroke, absorbance across strokes, end pooling); review US 7,714,866 first.

### Gaps
- No quality comparison between the stateless and stateful versions exists in the sources; a side-by-side against scanned strokes would settle whether step 5 is worth its cost.
