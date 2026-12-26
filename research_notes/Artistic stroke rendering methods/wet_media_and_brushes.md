# Wet media and brushes along a given path: watercolour, ink wash, brush-and-ink, gouache, oil

How the sources were checked. **[full]** = I read the relevant part of the paper, patent, README or source file. **[abstract]** = abstract or project page only. **[secondary]** = known only through another document. Unmarked items in "Inferences" are my own reasoning, not published results. Patent status is Google Patents' own assumption, not legal advice. State symbols: `s` = arc length, `v` = position across the stroke in [-1,1], `h` = paper height in [0,1].

## 1. Watercolour: which simulations exist, which effects matter, and how are they faked cheaply?

### Takeaway
Curtis 1997 is still the reference model, and its five visual effects (edge darkening, granulation, dry brush, backruns, glazing) are the target list. For lines, four of the five are cheap closed forms on distance-to-edge, paper height and a pigment-density exponent. Only bleeding and backruns need a real 2D wet simulation, and only where strokes are wet and touch.

### Cited Findings

**Curtis et al. 1997: the full model [full]** — all from [Curtis et al. 1997 PDF](https://www.cs.princeton.edu/courses/archive/fall00/cs597b/papers/curtis97.pdf)
- Three layers: shallow water (velocity u,v; pressure p; pigment in water g_k), pigment deposition (d_k), capillary (saturation s, capacity c). A wet-area mask M confines all flow.
- Paper: height field h in [0,1]; capacity `c = h·(c_max − c_min) + c_min`.
- Loop per step: `MoveWater → MovePigment → TransferPigment → SimulateCapillaryFlow`.
- MoveWater: subtract paper slope from velocity, explicit Euler on a staggered grid with time step set so that no velocity exceeds one pixel per step, then iterative divergence relaxation, then FlowOutward.
- Constants: viscosity 0.1, viscous drag 0.01.
- **Edge darkening** is one line: `p ← p − η·(1 − M')·M`, where M' is the wet mask blurred with a K×K Gaussian; K = 10, η between 0.01 and 0.05.
- **Pigment transfer** per wet cell, per pigment, with granularity γ, density ρ, staining power ω:
  - `down = g·(1 − h·γ)·ρ`
  - `up = d·(1 + (h − 1)·γ)·ρ/ω`
  - clamp so neither layer exceeds 1, then `d += down − up; g += up − down`.
- **Backruns**: water is absorbed into the capillary layer and diffuses to the 4 neighbours up to their capacity; a cell whose saturation passes a threshold is added to the wet mask.
- **Dry brush**: remove from the wet mask every pixel whose paper height is below a threshold.
- Published parameters (ρ, ω, γ) for 12 pigments, e.g. Quinacridone Rose 0.02, 5.5, 0.81; French Ultramarine 0.01, 3.1, 0.91; Phthalo Green 0.02, 1.0, 0.12. K and S per RGB channel are in the same table.
- The discretisation is resolution-dependent, which the authors name as an open problem.
- Cost then: a painting of 11 glazes, 2,750 iterations in total, 640×480, took 7 hours on a 133 MHz R4600.

**Later simulations**
- Small's earlier Connection Machine model is a cellular automaton for flow and pigment; Curtis builds on it with better paper, flow and optics. [secondary] — [Curtis et al. 1997](https://www.cs.princeton.edu/courses/archive/fall00/cs597b/papers/curtis97.pdf)
- Van Laerhoven et al. 2004: same three layers, but a stable Stam-type solver for the surface layer (they found Foster-Metaxas slow and unstable at high viscosity), diffusion for the capillary layer, sub-grids exchanged over MPI. Real-time on 256×256 canvases with 2.4 GHz Xeons; examples at 400×400. [full] — [Van Laerhoven et al. CGI 2004](http://www.cs.ucf.edu/courses/cap6105/fall09/readings/watercolor_sim.pdf)
- Stuyck et al. 2017 covers dilute (watercolour-like) and thick paint in one shallow-water solver; see section 3. — [Stuyck et al. PDF](https://tuurstuyck.github.io/assets/oilpaint_low_res.pdf)
- 2017, IV conference: 2D Navier-Stokes with vorticity inside brush strokes, paper roughness in the viscous term, Kubelka-Munk layering. [abstract] — [DOI 10.1109/iV.2017.10](https://doi.org/10.1109/iv.2017.10)

**MoXi (Chu & Tai 2005), lattice Boltzmann ink**
- Combines spontaneous shape evolution with porous-media flow in one lattice Boltzmann scheme. [abstract] — [DOI 10.1145/1073204.1073221](https://doi.org/10.1145/1073204.1073221)
- The equations are restated in an Adobe patent that builds on it. [full] — [US8296668B1](https://patents.google.com/patent/US8296668B1/en):
  - D2Q9 lattice, three layers: surface (reservoir), flow, fixture (dried).
  - Streaming with partial bounce-back: `f_i(x,t+1) = κ_i(x)·f_k(x,t) + (1 − κ_i(x))·f_i(x − e_i, t)`, f_k being the opposite direction and κ the blocking factor from paper grain and glue.
  - Collision: `f_i ← (1 − ω)·f_i + ω·f_i^eq`; ω = 0.5 normally, up to 1.5 for more fluent flow.
  - `f_i^eq = w_i·{ρ + ρ0·ψ·[3 e_i·u + 4.5(e_i·u)² − 1.5 u·u]}`, w = 4/9, 1/9, 1/36; `ψ = smoothstep(0, α, ρ)` with α 0.2–0.5 stops negative density where water is thin.
  - **Pinning**: a dry site whose 8 neighbours are all below threshold σ (√2·σ on diagonals) is fully blocked. σ modulated by a texture gives ragged fronts.
  - **Pigment**: already-wet sites look back along the velocity, `p(x) = p(x − u)`; newly wet sites take the flux-weighted average of neighbours.
  - Fixture: transfer to dry ink is faster when drier and with more glue, and all pigment settles when dry.
- Whole flow runs on the GPU as four RGBA textures and six passes per step; the CPU only runs the brush. [full] — [MoXi 2005 sketch](https://history.siggraph.org/wp-content/uploads/2023/01/2005-Talsk-Chu_MoXi-Real-Time-Ink-Dispersion-in-Absorbent-Paper.pdf)
- 2024 follow-up: SIGGRAPH poster on ink bleeding with lattice Boltzmann plus advection-diffusion in a porous medium. [abstract] — [NJIT record](https://digitalcommons.njit.edu/fac_pubs/277)

**"Painting with Polygons" (DiVerdi et al. 2013), no fluid at all**
- Vector representation, renders at any resolution, fast enough for tablets; the aim is similar behaviour, not exact duplication. [abstract] — [DOI 10.1109/TVCG.2012.295](https://doi.org/10.1109/tvcg.2012.295)
- Algorithm as given in the matching patent [full] — [US8917282B2](https://patents.google.com/patent/US8917282B2/en):
  - A brush drops groups of semi-transparent pigment polygons, plus invisible water polygons, along the stroke.
  - Each iteration every vertex moves on its own: `P_new = P_old + S·(V + R)`; V = vertex direction (outward normal plus group vector), S = speed, R = random offset.
  - Water polygons are rasterised once to a wet map; a vertex over a wet cell gets a higher S. This is what makes strokes feather into each other.
  - Opacity falls as a polygon grows; each polygon has a lifespan, and when it ends it is rasterised into the dry layer.
  - Boundaries are resampled to even spacing every few iterations.
- Hobbs' generative-art recipe is a related, simpler idea: displace edge midpoints by a Gaussian, about 7 rounds for a base shape, 4–5 more rounds per layer, 30–100 layers at about 4% opacity, per-edge variance for hard and soft edges, about 1,000 small blobs per layer as texture mask. [full] — [Hobbs](https://www.tylerxhobbs.com/words/a-guide-to-simulating-watercolor-paint-with-generative-art)

**Cheap filters (no simulation)**
- **Bousseau et al. 2006 [full]** — [PDF](http://artis.imag.fr/Publications/2006/BKTS06/watercolor.pdf):
  - Pigment density d changes a base colour C by `C' = C − (C − C²)(d − 1)`; d = 1 is nominal, d = 2 is two layers.
  - Three grey textures (Perlin turbulence, multi-scale Gaussian dispersion, scanned paper) each give `d = 1 + β(T − 0.5)`.
  - Edge darkening from an image gradient fed into d; wobble by offsetting lookups by the paper gradient; dry brush by a paper-height threshold (they found it of little use when applied to a whole scene).
  - 25 fps at 25k triangles, 3 fps at 160k, 750×570, GeForce FX 6800.
- **Montesdeoca et al. 2017 (MNPR line) [full]** — [Computers & Graphics paper](https://dr.ntu.edu.sg/server/api/core/bitstreams/81a53675-526a-4be8-bb80-34bea86e872b/content):
  - Edge darkening without edge detection: `I_ed = I^(1 + ctrl·max(I_blur − I))`, a one-sided difference of Gaussians, so it is a gradient and not an outline.
  - Granulation, split so saturated colours still darken: `I_g = I·(I − P) + (1 − I)·I^(1 + ctrl·d·P)`, P = inverted paper height.
  - **Depth-aware bleeding**: two-pass 21-tap Gaussian (σ = 20) with rules: a pixel may bleed over something behind it, but an unbled foreground pixel must not receive colour from a bled background.
  - 90–210 fps at 1920×1080 on a GTX Titan X.
- **Montesdeoca et al., NPAR 2017 [full]** — [Edge- and substrate-based effects](https://dr.ntu.edu.sg/bitstreams/6c99acb3-c341-4797-8d30-d4c5ce801103/download):
  - One signed parameter a in [−1,1] drives both dry brush and granulation. If scaled height `H_r < a`: blend paper to colour, `t_dry·|H_r − a|·(C_s − C) + C`. Otherwise darken, `C^(1 + d_g·H_iv·D)`. The first case leaves the paper's valleys unpainted; the second darkens them.
  - Edge darkening with a per-pixel blur width, `C^(1 + E_d)`.
  - "Gaps & overlaps": march up to 5 px along the edge gradient and either reveal paper or mix the neighbour's colour.
- Luft & Deussen 2006: image-space watercolour for plants using a blurred depth test for smooth depth comparison and frame coherence. [abstract] — [Konstanz page](https://graphics.uni-konstanz.de/publikationen/Luft2006RealtimeWatercolor/index.html)
- Wang et al. 2014: photo watercolourisation with wet-in-wet at borders of different wet pigments, saliency-based detail, hand tremor. [abstract] — [DOI 10.1109/TVCG.2014.2303984](https://doi.org/10.1109/TVCG.2014.2303984)
- Autodesk's vector method: compute proximity to the shape edge, multiply by low-frequency noise and by an edge colour. [full, patent] — [US7777745B2](https://patents.google.com/patent/US7777745B2/en)

**2026: a line-scale wet ink simulation, MIT licence.** The closest match I found to "wet media for lines only". [full README; not independently tested, not peer reviewed; first commit December 2026] — [public/pen](https://github.com/public/pen)
- State per cell: film depth f, paper saturation s, covered share c, dye in film / in paper / settled.
- Film shape: solve `∇²a − a/r² = −1`, a = 0 outside the film, one relaxation per step. This gives an arch across a narrow line and a flat pool in wide areas.
- Film flow: `∂f/∂t = ∇·(κ(f)·a·∇(f/a)) − soak − evaporate`. Dark rims appear on their own because the edge dries first and is refilled from the middle.
- Paper: `∂s/∂t = ∇·(D·g·∇s) + 0.9·soak − e`, g = fibre openness; a cell must be damp enough before liquid crosses into it, so the front stops along a ragged line.
- Deposit under the tip during contact time τ: `Δf = (F − f)(1 − e^(−kτ))`, so slow strokes are darker.
- Wet strokes bridge small gaps (0.29 mm reach).
- 1.0 ms per frame at 2304 cells across A6 on an Apple M5 Pro GPU, 6 steps per frame. Few cells are wet, tracked in 16×16 tiles. Total dye drifted 3 parts in 10 million over 60 simulated seconds.
- It accepts SVG as input and has an SVG fallback that replaces the simulation by filters.

### Inferences
- **Closed-form watercolour line** (no grid). With d = distance to the stroke edge in pixels and seeds fixed per stroke:
  1. outline = width profile + low-frequency wobble;
  2. density `D = D0·(1 + e·exp(−d/w)) · (1 + β_t·(turb(s,v) − 0.5)) · (1 + γ·(0.5 − h))`;
  3. dry-brush mask = smoothstep on `h − threshold(load, speed)`;
  4. colour = `C^D` or Kubelka-Munk with thickness D.
  To conserve pigment, subtract the rim's integral from the interior instead of only adding a rim.
- The film-shape equation has an exact 1D solution for a straight stroke of half-width w: `a(v) = r²·(1 − cosh(v/r)/cosh(w/r))`. It is a one-parameter family from round bead (r large) to flat pool (r small), useful as a wet-ink height profile without any solve. (Checked by substitution.)
- Effect priority for lines: rim > dry brush > slow density variation along s > granulation > bleeding at contacts > backruns. Backruns need a wide wash and are mostly wasted on lines.
- Curtis' run works out at about 0.8 billion cell-steps. That should be seconds, not hours, on a current CPU, and far less if only a band around the lines is simulated. **Not benchmarked.**

### Gaps
- MoXi, "Painting with Polygons", Luft & Deussen and Wang 2014 full texts were not reachable (paywall, dead host; the Luft file fetched turned out to be a film poster, not the paper). Wang's exact edge and wet-in-wet filters are therefore not documented here.
- No peer-reviewed watercolour simulation from 2020–2026 that clearly supersedes these was found; recent hits were image stylisation, robotics or hobby code.

## 2. Ink wash and calligraphy: footprints, flying white, sumi-e strokes from 3D

### Takeaway
A brush reduces to a footprint (droplet or ellipse) with four to seven numbers that lags behind the handle, plus a row of bristles with ink. Both are ordinary differential equations along arc length, so both fit a known path well. Closed forms for the lag exist since 2024.

### Cited Findings

**Strassmann 1986, "Hairy Brushes": already a stroke-space model.** [secondary: a lecture deck summarising the paper] — [slides](https://www.sambuz.com/doc/hairy-brushes-ppt-presentation-699975); concept confirmed by the [SIGGRAPH archive abstract](https://history.siggraph.org/?p=116042)
- Four parts: brush (1D array of bristles, perpendicular to the path), stroke (nodes x, y, pressure, arc length), dip (initial ink and colour per bristle), paper.
- Geometry: spline → nodes → quads with mitred ends. Each pixel gets S (along) and B (across, 0–1) by interpolation, then reads the nearest bristle's state at S. Pixels are sorted by S so bristle state evolves in order.
- Ink falls along the stroke. Scratchiness: a share of bristles is loaded to run out early, and because the stroke length is known the run-out point can be chosen.
- Diffusion between neighbours: `C_i ← C_i(1 − D) + ½(C_{i−1} + C_{i+1})·D`, D from 0.1 (slow) to 0.5 (fast). "Ink stealing" lets bristles take ink from neighbours.
- Anti-aliasing by supersampling the stroke patch. 90–99% of the work is the parallel per-bristle and per-pixel part.

**3D tuft models**
- Chu & Tai 2002: spine of joints with lateral nodes, elliptic cross-sections swept into a surface, state found by constrained energy minimisation (SQP, usually under 10 iterations). Models flattening, spreading, plasticity of wet hair and paper-pore resistance. Bristle splitting is faked with an alpha map of tuft-like shapes on the surface. At most 5 tufts are enough for most work. 25 fps on a 1 GHz Pentium III. [full] — [PG 2002 PDF](https://cse.hkust.edu.hk/VCB/PG02.pdf)
- Their explanation of flying white: as ink leaves, cohesion drops and the tuft splits into several tips, which together with low load leaves white streaks. [full] — [same](https://cse.hkust.edu.hk/VCB/PG02.pdf)
- Baxter & Lin 2004: simulate under ten spines, interpolate up to about 200 bristle strips from them by convex weights. A 3-joint spine takes about 100 µs (5 optimiser iterations) on a 1 GHz Pentium 4. Internal joint friction gives plasticity; bristles are sorted along the mean bend direction instead of colliding. [full] — [PDF](https://gamma.cs.unc.edu/BRUSH/Baxter-Lin-PG04-Submission.pdf)
- Xu et al.: solid-modelling brush made of hair-cluster "writing primitives"; one primitive suffices for most script styles, 50 are more than enough for wild cursive. [full, partly] — [Science in China 2005](https://i.cs.hku.hk/~fcmlau/papers/brush-sic.pdf)
- Girshick 2004: bristles are Bézier curves positioned by a triplet in a control volume; wet hairs clump by moving neighbours' parameters together, dry hairs separate. [full, one page] — [poster](https://history.siggraph.org/wp-content/uploads/2023/01/2004-Poster-022-Girshick_Simulating-Chinese-Brush-Painting-The-Parametric-Hairy-Brush.pdf)

**Reduced footprint models from robotics (best fit for known paths)**
- Wang et al. 2019: 7 state values (x, y, z, width w, drag d, offset o, angle θ). Footprint outline is a quadratic curve from w and d. [full] — [arXiv 1911.08002](https://arxiv.org/pdf/1911.08002v2)
  - `w ← w·K_w + Width(z)·(1 − K_w)`, same for drag, K = 0.02.
  - `o ← min(Offset(z), distance that keeps the root in place)`: the contact sticks to the paper, then slips. θ follows from the root position.
  - Width and drag were almost linear in brush height on a real brush.
- 2024, closed form for the lag: the angle α between brush lag and motion obeys `dα/ds = −sin α / r`, so `α(s) = 2·arctan(tan(α0/2)·exp(−∫ds/r))`, r = lag distance depending on pressure. Contact centre = handle − r·(cos α, sin α). Turns sharper than 90° get a separate "loose" case. [full] — [Robotics 13(6):94](https://www.mdpi.com/2218-6581/13/6/94)

**Learned footprints and strokes**
- Xie et al. 2012: brush = tip plus circle; reinforcement learning picks its motion inside a given shape; six stroke styles (dry, full, and four hollow variants) made by interpolating footprints along the path. [full, partly] — [arXiv 1206.4634](https://arxiv.org/pdf/1206.4634)
- Wu et al. 2018 (GAN trained on an offline WetBrush-type simulator): height and colour networks, 18–22 ms per step against 25–58 ms for the simulator, trained about 113 hours each on a GTX 1080 Ti. Long strokes are cut into overlapping pieces. [full] — [PDF](https://www.cs.cornell.edu/~rundongwu/docs/deepbrush.pdf)

**Sumi-e lines from 3D models**
- Yeh & Ouhyoung: silhouettes → linked into long strokes → width per control point → 2D bristle footprint moved one pixel at a time with interpolated size and angle; pressure raised at sharp turns; dry-brush and turning effects taken from Way & Shih. Recomputing bristle positions per width was their bottleneck, and they suggest precomputed patterns. [full, partly] — [PDF](https://scholars.lib.ntu.edu.tw/bitstreams/7363cd93-c48e-4568-9483-163426fffd39/download)
- Jin et al. 2023: 3D contours → simplified → edited → robot strokes. Scratchiness is modelled as proportional to stroke area and inversely proportional to absorbed ink: `D = c2·Σ(t_i + t_{i+1})·|C_i − C_{i+1}| / (2λ(1 − e^(−c3·T_dip)))`; λ = dipped share of the brush, T_dip = dipping time. [full, partly] — [arXiv 2308.11187](https://arxiv.org/pdf/2308.11187v2)
- 2020–2026 also has 3D ink tools and surveys: InkBrush (CHI 2024), 3DInkGen (CHI 2026) and a 2026 review of 3D ink wash rendering. [titles only, not read] — [InkBrush](https://doi.org/10.1145/3613904.3642128), [3DInkGen](https://doi.org/10.1145/3772318.3791234), [review](https://doi.org/10.51584/ijrias.2026.11060170)

### Inferences
- **Cheapest convincing brush-and-ink line**: width from pressure; lag angle from the closed form above (gives the slightly late corners of real brushwork and a natural tail); footprint = tapered droplet; ink state = Strassmann bristles; flying white = `bristle ink < threshold(h, speed)`.
- Jin's formula is a good artist control: one "ink load" number, automatically normalised by stroke area, decides where dryness begins.
- Real pressure does not exist for 3D lines. Drive it from curvature, depth, line type and distance to ends, with pressure up at sharp turns as Yeh does.

### Gaps
- Strassmann's paper and thesis were behind a bot check, so the details rest on slides. The Way & Shih dry-brush rule was not read. I found no reliable source on a "Chan" sumi-e-from-3D paper.
- GAN calligraphy work was found mostly in robotics and gives no footprint model that is easier to use than the ones above.

## 3. Bristle brushes and paint: what is the cheapest model that gives streaks, splitting, running out and pick-up?

### Takeaway
Fluid simulation is not needed. A row of 50–200 bristles with individual ink, colour and contact threshold gives streaks, splitting and running out. One extra colour value per bristle that exchanges with the canvas gives pick-up. Height written alongside colour gives impasto when lit.

### Cited Findings
- **IMPaSTo (Baxter et al. 2004) [full]** — [PDF](http://gamma.cs.unc.edu/IMPASTO/publications/Baxter-IMPaSTo_Web-NPAR04.pdf)
  - Canvas = height field plus pigment concentrations; one wet layer, any number of dry ones.
  - Paint velocity = half the brush velocity plus `−c·∇(penetration depth)`. The second term squeezes paint sideways and builds the ridges.
  - Conservative advection; at least a minimum amount always stays in a cell, or the canvas looks like Teflon.
  - **Transfer rule**: one direction per cell, from whichever side has more; amount = 0.1 × source, capped at 0.001, faded to zero when both sides are nearly equal (cutoff 1/30) and when speed is under 0.2–0.3 cells per step.
  - The brush advances at most one cell per step. 116 steps/s for a 26×26 footprint, 68 steps/s for 88×88 on a GeForceFX 5900.
  - Authors' erratum: equations 8 and 9 need coth and 1/sinh. — [project page](https://gamma.cs.unc.edu/IMPASTO/)
- Baxter's viscous paint (2004) solves a real 3D fluid: 32×32×16 at 20 fps, or 2D 64×64 at 70 fps. [full, partly] — [PDF](https://gamma.cs.unc.edu/viscous/Baxter-ViscousPaint-CASA04.pdf)
- **DiVerdi et al. 2010, "Industrial-strength painting"**: bristles as strands in a non-inertial frame, aimed at commercial use. [abstract] — [Adobe Research](https://research.adobe.com/publication/industrial-strength-painting-with-a-virtual-bristle-brush). A related Adobe patent describes the mark-making [full] — [US8830242B2](https://patents.google.com/patent/US8830242B2/en):
  - 50–100 bristles, each a few rigid links; each bristle segment below a contact height sweeps a **quad** between two steps, so there are no stamping artefacts; at least a 1 px line is drawn so thin bristles never vanish.
- **Adobe reservoir and pickup buffers**: colour deposited is a mix of paint in the brush belly and paint picked up from the canvas; parameters are wetness, drying rate and mix ratio. [full, patent] — [US8599213B2](https://patents.google.com/patent/US8599213B2/en)
- **Chu, Baxter, Wei, Govindaraju 2010**: keep a flat pickup map at canvas resolution under the brush, not on the bristles, and read from a snapshot of the canvas to avoid repeated exchange. Preserves streak detail. [abstract] — [Microsoft Research](https://www.microsoft.com/en-us/research/?p=159225)
- **WetBrush (Chen et al. 2015) [full, partly]** — [PDF](https://wanghmin.github.io/publication/chen-2015-wgb/Chen-2015-WGB.pdf)
  - Particles near bristles, density grid elsewhere. A bristle's capacity depends on the gap to its neighbours, so squeezing emits paint and spreading absorbs it.
  - 40–600 bristles, 4096×4096×64 grid, up to 2M particles, 30–110 FPS on a GTX Titan X. The liquid parts dominate the cost.
- **Stuyck et al. 2017 [full]** — [PDF](https://tuurstuyck.github.io/assets/oilpaint_low_res.pdf)
  - Implicit shallow water, 4 Jacobi iterations. Gravity term scaled by `1 − Φ(θ)` and viscosity raised with pigment density θ, with a smoothstep between two thresholds. One slider therefore goes from watercolour to shape-holding oil.
  - A few stacked pigment layers per cell; a new stroke takes a new layer; brushing blends neighbours. Artists valued this most, even with two layers.
  - Rendering: Kubelka-Munk colour, spherical-harmonic diffuse, Torrance-Sparrow specular.
  - iPad Air 2, 1024×768 simulation: 8.8 ms, 46 FPS overall.
- **RealBrush (Lu et al. 2013) [full, partly]**: photographs of 20–30 strokes, matched in pieces by curvature and width with dynamic programming, warped by (u,v), plus smear and smudge operators. 0.5–1 s per stroke at 1000×1000; works on the complete stroke, which is a drawback live but not for known paths. — [PDF](https://gfx.cs.princeton.edu/pubs/Lu_2013_RPW/Lu_2013_RPW.pdf)
- **2022**: Neural Brushstroke Engine, a StyleGAN2-type patch generator controlled by stroke geometry. [abstract] — [NVIDIA](https://research.nvidia.com/labs/toronto-ai/brushstroke_engine). Licence is research and evaluation only. — [repository](https://github.com/nv-tlabs/brushstroke_engine)
- **2025**: Birth of a Painting, differentiable stamp renderer for Bézier strokes plus a smudge operator, textures from a StyleGAN-type model. No code found on the paper page. [abstract and introduction] — [arXiv 2511.13191](https://arxiv.org/abs/2511.13191)
- **2025**: AR²O Painter, real-time oil painting with fluid simulation and physically based gloss and relief. [abstract] — [ACM MM 2025](https://dl.acm.org/doi/10.1145/3746027.3756143)
- **2026**: a differentiable stroke planner coupling polylines with Bézier control points. [abstract] — [arXiv 2604.02752](https://arxiv.org/abs/2604.02752)
- **Commercial**: Rebelle 8 (October 2025) draws individual strands with a particle system instead of using bristle textures; parameters include strand density, thickness and per-bristle colour jitter. No algorithm is published. — [Escape Motions](https://www.escapemotions.com/blog/rebelle-8-bristle-brushes). Adobe says only that Fresco's live brushes use a physics-driven engine. — [Adobe help](https://helpx.adobe.com/fresco/using/live-brushes.html)

### Inferences
- **Recommended bristle strip** (cost: bristles × steps along the line, no fluid):
  ```
  init per bristle j, seeded by (stroke id, j):
      b[j] in [-1,1], lift[j], q[j] (ink), c[j] (colour), pick[j] = c[j]
  for each step ds along the known path:
      p, speed, width, lag = profiles(s)
      contact[j] = smoothstep(lift[j], lift[j]+e, p)
      dep   = k * q[j] * contact[j] * paper(h, q[j], speed)   // dry -> peaks only
      q[j] -= dep*ds ;  diffuse q,c between neighbours (D shrinks as q falls)
      when mean q drops: pull b[j] toward cluster centres      // splitting
      pick[j] = lerp(pick[j], canvas_snapshot, wet*rate*ds)
      emit quad(j, s..s+ds): colour = mix(c[j], pick[j]), height = dep
      add ridge height at both stroke edges                    // squeezed paint
  ```
- **Pick-up is the only part that needs the canvas**; the rest is pure stroke space and trivially parallel per stroke. Pick-up forces a drawing order, which for 3D lines should be back to front.
- Gouache = the same strip, opaque, flat height, weak rim, streaks only at low load. Dry-brush ink = same strip, black, low load, paper threshold high.
- Impasto needs a height buffer from the line renderer. Light it from its gradient; provide height as an optional output so a compositor can relight.

### Gaps
- No frame times for DiVerdi 2010 or Chu 2010 (full texts not reached).
- I did not find a published ablation comparing "1D bristle strip" with full simulation, so "cheapest" is my judgement.

## 4. Can the simulation run in stroke space (arc length × width)?

### Takeaway
Partly proven, not as a full method. Strassmann evolves bristles in (s, across) and maps to the path, and texture or example methods use the same parameterisation. I found **no paper that solves wet flow (water, pigment, drying) in stroke space** and maps it to the path. That is a real gap and a plausible contribution.

### Cited Findings
- Strassmann 1986: bristle state evolves in S and is looked up per pixel by (S, B). [secondary] — [slides](https://www.sambuz.com/doc/hairy-brushes-ppt-presentation-699975)
- RealBrush parameterises strokes as u along the spine and v across, and warps exemplars through it. [full] — [PDF](https://gfx.cs.princeton.edu/pubs/Lu_2013_RPW/Lu_2013_RPW.pdf)
- Autodesk's marker patent draws polygons along splines with separate handling of overlaps and of stroke start and end. [full, claims] — [US7714866B2](https://patents.google.com/patent/US7714866B2/en)
- Fluid Brush confines animated particle flow to a stroke. It re-parents particles segment by segment **along the stroke, not by Euclidean distance**, so self-crossing strokes stay consistent. Velocities themselves live on a canvas grid. [full, partly] — [PDF](https://www.cs.utexas.edu/~theshark/fluidbrush.pdf)
- Continuous stamping along an edge has a product-integral form: `A(x,y) = 1 − exp(−∫ α(x − l, y) dl)`, for a hard round tip `1 − exp(−2α√(R² − y²))`. [full] — [brush rendering tutorial](https://shenciao.github.io/brush-rendering-tutorial/Airbrush/)
- Pen's film-shape equation reduces to an arch across a narrow line. [full] — [public/pen](https://github.com/public/pen)

### Inferences
- **Proposed reduced model.** Grid N_s × N_v per stroke, N_v = 16–64. Because flow along a thin line is slow next to flow across it, solve mainly across v:
  - across v: diffusion plus an outward flow driven by drying at the edges (gives the rim, conserves pigment);
  - along s: deposit from the bristle strip, plus weak diffusion to smooth pooling;
  - paper height enters through the mapped canvas position, so grain stays fixed to the paper and not to the stroke.
  - Start with a pure 1D-in-v solve per s-sample; it is independent per sample and unconditionally cheap with an implicit tridiagonal step.
- **Three known limits**, each with a fix:
  1. Curvature: cell area scales with `1 − κ·v`. Weight mass by it, and clamp where `κ·halfwidth > 1`.
  2. Fronts that leave the stroke (feathering, bleeding): give the strip a margin of 1–2 half-widths in v.
  3. Junctions: two strips have no common coordinates. Rasterise wetness to small canvas tiles there and simulate only those (section 6).
- Work estimate: 1,000 px of line × 32 cells × 100 steps = 3.2 million cell updates per line, small for a CPU. **Not benchmarked.**

### Gaps
- Absence of prior work rests on two targeted searches and the reference lists I read, not an exhaustive survey.

## 5. Pigment and colour mixing, licences

### Takeaway
Use Kubelka-Munk written from the published equations, with a small number of spectral bands. Mixbox is out (non-commercial). spectral.js (MIT) and libmypaint (ISC) are usable and need no measured pigments.

### Cited Findings
- **Layer optics (glazing) [full]** — [Curtis et al. 1997](https://www.cs.princeton.edu/courses/archive/fall00/cs597b/papers/curtis97.pdf)
  - Per channel, thickness x: `c = a·sinh(bSx) + b·cosh(bSx)`, `R = sinh(bSx)/c`, `T = b/c`, with `a = (S+K)/S`, `b = √(a² − 1)`.
  - Stack two layers: `R = R1 + T1²·R2/(1 − R1·R2)`, `T = T1·T2/(1 − R1·R2)`.
  - **K and S from two user colours**, the paint over white (R_w) and over black (R_b): `a = ½(R_w + (R_b − R_w + 1)/R_b)`, `b = √(a² − 1)`, `S = (1/b)·coth⁻¹((b² − (a − R_w)(a − 1)) / (b(1 − R_w)))`, `K = S(a − 1)`, needing 0 < R_b < R_w < 1.
- IMPaSTo measured 11 oil paints at 101 wavelengths and renders with 8 bands chosen by Gaussian quadrature. [full] — [PDF](http://gamma.cs.unc.edu/IMPASTO/publications/Baxter-IMPaSTo_Web-NPAR04.pdf)
- **Mixbox (2021)**: RGB → 4 pigment weights plus an RGB residual; latents mix linearly. Lookup table 256³, 48 MB; about 2.3× the cost of RGB mixing on a CPU. Handles mixing of opaque paint only, not transparent glazes, by the authors' own account. [full] — [paper](https://dcgi.fel.cvut.cz/wp-content/wpallimport-dist/publications/pdf/publications-2021-sochorova-tog-pigments-paper.pdf). **Licence: CC BY-NC 4.0**, commercial licence on request. — [LICENSE](https://github.com/scrtwpns/mixbox/blob/master/LICENSE)
- **spectral.js, MIT**: builds a reflectance curve from RGB with 7 base curves, mixes K/S with one constant, `K/S = (1−R)²/2R`, inverse `R = 1 + K/S − √((K/S)² + 2K/S)`; concentration `f²·T²·L`; result via CIE 1931 and D65. [full README] — [repository](https://github.com/rvanwijnen/spectral.js)
- **libmypaint, ISC**: 10 bands; mixes as weighted geometric mean, `R_i = A_i^α · B_i^(1−α)`. The code notes trouble at very low opacity in its integer pipeline. [full source] — [brushmodes.c](https://github.com/mypaint/libmypaint/blob/master/brushmodes.c), [COPYING](https://github.com/mypaint/libmypaint/blob/master/COPYING)
- **Pen's split rule, MIT**: hue of a mixture by Kubelka-Munk per channel in Rec. 2020, depth by filter law `T = R̄ⁿ`. Mean error against five scanned ink mixtures 7.1 (CIE76), against 19.7 for adding dyes. Author's own small test. — [public/pen](https://github.com/public/pen)
- open-km (MIT) shows full Kubelka-Munk in GLSL but with invented pigment data. — [repository](https://github.com/lwander/open-km)

**Code and licences**

| Project | Licence | Use for us |
|---|---|---|
| [public/pen](https://github.com/public/pen) | MIT | Adapt: thin-film line ink (JavaScript, GLSL) |
| [bgyss/wetpaint](https://github.com/bgyss/wetpaint) | MIT or Apache-2.0 | Study or adapt: Rust with a CPU reference solver, scripted runs give the same pixels. Created November 2026, untested by me |
| [MNPR](https://github.com/semontesdeoca/MNPR) | MIT ([LICENSE](https://github.com/semontesdeoca/MNPR/blob/master/LICENSE)) | Adapt: watercolour filters. Last push 2019 |
| [jooooow/wet-on-wet](https://github.com/jooooow/wet-on-wet) | MIT (README) | CUDA shallow water; study |
| [libmypaint](https://github.com/mypaint/libmypaint) | ISC | Adapt: spectral mix |
| [spectral.js](https://github.com/rvanwijnen/spectral.js) | MIT | Adapt: pigment mix |
| [Mixbox](https://github.com/scrtwpns/mixbox) | CC BY-NC 4.0 | Do not use |
| [Neural Brushstroke Engine](https://github.com/nv-tlabs/brushstroke_engine) | NVIDIA, non-commercial | Do not use |
| [Ciallo](https://github.com/ShenCiao/Ciallo) | AGPL-3.0 | Study only |
| [paintwheel](https://github.com/miapritchina/paintwheel), [waterColor](https://github.com/auroraka/waterColor) | none stated | Do not copy |

**Patents found** (status as shown by Google Patents)

| Patent | Owner | Covers | Status |
|---|---|---|---|
| [US6198489](https://patents.google.com/patent/US6198489B1/en) | inventors include Curtis, Salesin | Curtis watercolour | Expired |
| [US8296668](https://patents.google.com/patent/US8296668B1/en) | Adobe | Lattice Boltzmann ink with paper absorption channel | Expired, fee related |
| [US8335675](https://patents.google.com/patent/US8335675B1/en) | Adobe | Lattice Boltzmann with a **height field instead of density**, two paint types | Active to 2031-04 |
| [US8676552](https://patents.google.com/patent/US8676552B2/en), [US8917282](https://patents.google.com/patent/US8917282B2/en), [US8917283](https://patents.google.com/patent/US8917283B2/en) | Adobe | Growing paint polygons vertex by vertex; separate water polygons rasterised to a wet map | Active to 2032 |
| [US8830242](https://patents.google.com/patent/US8830242B2/en) | Adobe | Jointed bristles solved independently, handle split into several bodies | Active to 2032-05 |
| [US8599213](https://patents.google.com/patent/US8599213B2/en) | Adobe | Reservoir plus pickup buffer deposited at the same time | Active to 2031-02 |
| [US9030464](https://patents.google.com/patent/US9030464B2/en) | Microsoft | Pickup map at canvas resolution under a 3D tool | Active to 2031-11 |
| [US7777745](https://patents.google.com/patent/US7777745B2/en) | Autodesk | Edge effects on vector shapes from **proximity to the edge plus outline geometry** | Active to 2028-09 |
| [US7714866](https://patents.google.com/patent/US7714866B2/en) | Autodesk | Vector marker strokes with stencil-counted overlaps | Active to 2028-10 |
| [US10424086](https://patents.google.com/patent/US10424086B2/en) | Adobe | Oil stroke simulation by neural network | Active to 2037-11 |

### Inferences
- Default: 8–10 bands internally, K/S from "over white / over black" colour pairs, full layer equations for transparent media, single-constant K/S for mixing in the brush. All from published formulas, no licence issue.
- Avoid the growing-polygon method in shipped code until 2032 or until counsel clears it. Midpoint displacement on a finished outline is a different operation, but the distinction should be checked by a lawyer.
- For the rim, claim 1 of US7777745 combines fill geometry, separate contour geometry and per-pixel proximity. Computing the rim as a pigment-conserving profile across a stroke strip, or from a blurred coverage mask as in Curtis (1997), is older or different. This also deserves a legal check.

### Gaps
- Patents were found in passing. This is not a freedom-to-operate search.

## 6. What works for lines only, and how do lines bleed into each other?

### Takeaway
Everything in sections 1–3 except wash-specific backruns works on bare lines. Bleeding between lines needs a shared wet map in canvas space, but only in small tiles around contacts, and depth rules so that lines do not bleed across an occlusion.

### Cited Findings
- Pen simulates nothing but lines and hatching: rims, feathering, mixing at crossings and bridging of narrow gaps come out of one film model, with only a few cells in a hundred wet. [full README] — [public/pen](https://github.com/public/pen)
- The minimum mechanism for feathering between strokes: rasterise water to a wet map and raise pigment speed where wet. [full] — [US8917282B2](https://patents.google.com/patent/US8917282B2/en) (patented)
- A purely image-based version with occlusion rules, depth threshold and per-object bleed amount exists. [full] — [Montesdeoca et al. 2017](https://dr.ntu.edu.sg/server/api/core/bitstreams/81a53675-526a-4be8-bb80-34bea86e872b/content)
- Curtis' glazes are independent simulations stacked optically, so strokes on dry paint need no interaction at all. [full] — [Curtis et al. 1997](https://www.cs.princeton.edu/courses/archive/fall00/cs597b/papers/curtis97.pdf)
- Yeh's and Jin's systems show outline strokes from 3D models as stand-alone sumi-e, though Yeh adds interior shading. — [Yeh](https://scholars.lib.ntu.edu.tw/bitstreams/7363cd93-c48e-4568-9483-163426fffd39/download), [Jin](https://arxiv.org/pdf/2308.11187v2)

### Inferences
- **Three levels of interaction**, chosen per style:
  1. *Dry over dry*: Kubelka-Munk layering only. Free.
  2. *Fake wet contact*: blur pigment and wetness with a kernel limited to pixels that are wet in both strokes; add a small fillet at junctions. Cheap, deterministic, no solver.
  3. *Real wet contact*: 16×16 or 32×32 tiles where two wet strokes come within a bridging distance; seed them with the strips' film and pigment, run a fixed number of steps, blend back at the tile border.
- **3D gives information a painter's app does not have**: lines meeting at a real corner may bleed, lines crossing only in projection should not, unless the style asks for it. Use depth and shared vertices to decide.
- Lines need one thing washes do not: enough resolution. Pen's reference is 64 µm cells for lines under a millimetre, roughly 10 cells or more across a line. Simulate at 1–2× output resolution.
- **SVG output**: closed-form effects can be partly expressed as filled outlines, bristle paths and gradients; granulation, pick-up and true bleeding are raster only. A bristle strip exports naturally as many thin filled paths.

### Gaps
- No published work on bleeding between lines extracted from 3D scenes was found.

## 7. Speed and stability in animation

### Takeaway
The wet-paint speeds from the last twenty years are nearly all GPU numbers; the CPU figures found are from 1997–2004. For animation I found no one who stabilises the fluid itself. The documented measures are isolating strokes from each other and attaching pigment noise to objects or layers.

### Cited Findings

| Method | Size | Speed | Hardware |
|---|---|---|---|
| [Curtis 1997](https://www.cs.princeton.edu/courses/archive/fall00/cs597b/papers/curtis97.pdf) | 640×480, 2,750 steps | 7 h | 133 MHz CPU |
| [Van Laerhoven 2004](http://www.cs.ucf.edu/courses/cap6105/fall09/readings/watercolor_sim.pdf) | 256×256 | about video rate | 2.4 GHz Xeon CPU(s) |
| [Chu & Tai 2002](https://cse.hkust.edu.hk/VCB/PG02.pdf) brush | one tuft | 25 fps | 1 GHz CPU |
| [Baxter & Lin 2004](https://gamma.cs.unc.edu/BRUSH/Baxter-Lin-PG04-Submission.pdf) | 3-joint spine | 100 µs | 1 GHz CPU |
| [IMPaSTo 2004](http://gamma.cs.unc.edu/IMPASTO/publications/Baxter-IMPaSTo_Web-NPAR04.pdf) | 88×88 footprint | 68 steps/s | GeForceFX 5900 |
| [Bousseau 2006](http://artis.imag.fr/Publications/2006/BKTS06/watercolor.pdf) | 750×570 | 3–25 fps | GeForce FX 6800 |
| [RealBrush 2013](https://gfx.cs.princeton.edu/pubs/Lu_2013_RPW/Lu_2013_RPW.pdf) | 1000×1000 | 0.5–1 s per stroke | not noted |
| [WetBrush 2015](https://wanghmin.github.io/publication/chen-2015-wgb/Chen-2015-WGB.pdf) | 4096×4096×64 | 30–110 FPS | GTX Titan X |
| [Stuyck 2017](https://tuurstuyck.github.io/assets/oilpaint_low_res.pdf) | 1024×768 sim | 46 FPS | iPad Air 2 |
| [Montesdeoca 2017](https://dr.ntu.edu.sg/server/api/core/bitstreams/81a53675-526a-4be8-bb80-34bea86e872b/content) | 1920×1080 | 90–210 fps | GTX Titan X |
| [GAN strokes 2018](https://www.cs.cornell.edu/~rundongwu/docs/deepbrush.pdf) | per step | 18–22 ms | not noted for inference |
| [Pen 2026](https://github.com/public/pen) | 2304 cells across A6 | 1.0 ms per frame | Apple M5 Pro GPU |

**What people do about flicker**
- *Spider-Man: Across the Spider-Verse* used Rebelle headless on a farm: painting commands grouped by frame, simulation run at each frame, RGBA, water, impasto and mask layers exported in 16 bit. The random generators were reworked so that **changing one stroke does not change others**. The article does not discuss flicker directly. [full] — [Escape Motions](https://escapemotions.com/blog/from-brush-to-big-screen-role-of-rebelle-in-crafting-spider-man-across-the-spider-verse)
- Bousseau 2006 names the "shower door" problem and offers: pigment textures attached to a few 3D points per object (6 are enough for a simple object), drawn in 2D, blended by distance, with an infinite zoom over 4 octaves to keep grain size constant. [full] — [PDF](http://artis.imag.fr/Publications/2006/BKTS06/watercolor.pdf)
- The aquaTree film renderer anchors canvas textures per layer; about 6 s per HD frame on a GeForce 7900 GTX. [full, one page] — [Luft et al. poster](https://kops.uni-konstanz.de/bitstreams/deaddc2e-3ad9-4a9b-9150-576af624340b/download)
- The 2011 state-of-the-art report says the goals conflict, so every method is a trade-off, and treats lines and regions separately. [abstract] — [Bénard et al.](https://doi.org/10.1111/j.1467-8659.2011.02075.x)
- 2025: Morgan et al. compare coherence methods inside one watercolour renderer in terms of flatness, temporal continuity and motion coherence. [abstract] — [Expressive 2025](https://diglib.eg.org/handle/10.2312/exw20251066)
- wetpaint advances its simulation only by explicit steps when scripted, so a script gives the same pixels every time. [README] — [repository](https://github.com/bgyss/wetpaint)

### Inferences
- **Rules for deterministic evaluation**
  1. Every frame starts from dry paper and runs a fixed number of fixed-size steps to dry. No state carries over from the previous frame, so frames can render in any order.
  2. Random numbers come from a hash of (stable line id, bristle index, arc-length cell). Never from draw order or a global generator.
  3. Order strokes by a stable key.
  4. Conservative exchange per cell pair, fixed iteration counts instead of convergence tests, no unordered floating-point sums across threads.
- **What flickers is mostly topology, not fluid**: a line that splits or merges changes its length, ink load and seed. Tie parameters to the 3D edge or curve, and normalise ink run-out by a smoothed length.
- Prefer diffusion-dominated models (closed forms, stroke strips) to advective ones. Small input changes then give small output changes. Free flow and backruns amplify them.
- Keep paper grain fixed to the frame and stroke pigment noise fixed to the stroke. This is a design choice, not a published finding.
- Offer "boil" as a control: reseed every N frames (N = 2 for on-twos) and keep geometry and ink load steady.

#### Recommended build order (synthesis across all questions)

Build the stroke strip first; it covers most of the looks. Add shared wet tiles later, as an option for final frames.

| Step | Adds | Styles unlocked | Effort | Risk |
|---|---|---|---|---|
| 1 | Paper height field, density-exponent colour, rim from edge distance, dry-brush threshold | Watercolour line, wash line, gouache line | Low | Rim patent check |
| 2 | Bristle strip with ink, splitting, run-out; closed-form lag | Sumi-e, flying white, dry brush, streaky gouache | Medium | Low |
| 3 | Banded Kubelka-Munk with layers | Transparent glazes, believable crossings | Low | None found |
| 4 | Height output and lighting, edge ridges, pick-up from canvas | Oil, impasto | Medium | Pick-up patents to 2031 |
| 5 | Implicit 1D drying solve across the strip | Pigment-conserving rims, pooling, feathering | Medium | New ground, no prior paper found |
| 6 | Wet tiles at contacts (thin film plus paper diffusion) | Lines bleeding into each other, fountain pen, wet-in-wet | High | Animation stability |

- Steps 1–4 need no fluid solver and are deterministic by construction.
- Do not pursue: jointed-bristle physics, particle paint, GANs. All cost more; one form of the first is patented, the released code I found for the last is non-commercial, and none is needed when the path is already known.

### Gaps
- No CPU benchmark of any of these methods on current hardware was found.
- The Bénard report and the Morgan poster could not be opened (bot check, server down), so their rankings are missing.
- The visual quality of build steps 1, 2 and 5 against real scans is untested. A small set of scanned reference strokes would settle the parameters.
