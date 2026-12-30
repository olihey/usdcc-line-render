# NPR techniques for volumes in the graphics and visualization literature (state: Dec 2026)

**How to read the evidence marks**

- **[V]** I read the relevant passages in the paper's own text.
- **[P]** I read a project page, abstract page or press release, or a tool-made summary of the paper's HTML. The PDF itself was not read.
- **[S]** Known only from search-result snippets or abstracts, or from another paper's description of it.
- Anything under **Inferences** is my own reasoning about the renderer and is not in any source. This includes every "fit for smoke" remark and every effort estimate.

Timings quoted are from the papers' own hardware (mostly 2005-2010 GPUs). None were measured on a CPU ray-marcher.

**Terms used below**

- "Tone map": the existing 2D per-pixel buffers (opacity, lighting, heat, depth).
- "Optical depth" tau: the line integral of density along the ray, tau = -ln(1 - alpha).
- "Mean normal": the opacity-weighted average of the normalized density gradient along the ray. The renderer would need to add it as one extra buffer. Several techniques need it.

---

## 1. Volume illustration (Ebert & Rheingans and followers): what carries over to smoke?

### Takeaway
The whole family is a per-sample modification of color and opacity inside the ray march. It needs only density, gradient, view and light direction, and it has already been shown on a jet-flow volume. Halos, tone shading and matcaps carry over well. Pure boundary and silhouette enhancement works only where the smoke has crisp edges, so it needs a gradient-magnitude guard.

### Cited Findings

**Summary table**

| Technique | Look | Inputs | Primitive | Evidence |
|---|---|---|---|---|
| Boundary enhancement | Hollow shell, X-ray smoke | density, gradient | area (opacity) | [V] |
| Silhouette / sketch lines | Chalk or ink sketch without traced lines | gradient, view | area that reads as line | [V] |
| Contour-only MIP | Ghostly wireframe of folds | gradient, view | area | [P] |
| Distance color blending | Aerial perspective | depth | area | [V] |
| Halos | Puffs cut out from what is behind them | gradient, view, depth slices | area | [V] |
| Tone shading | Warm lit side, cool shadow side | gradient, light | area | [V] |
| Style transfer function (matcap) | Any painted sphere, wrapped on smoke | density, gradient | area | [V] |
| Context-preserving / ghosted | Smoke opens up toward the camera | gradient, shading, depth, accumulated alpha | area | [V] |

**Base framework [V]**
- Volume illustration inserts a color-modification and an opacity-modification step into the normal volume rendering pipeline, using sample value, gradient, view direction and light. The base renderer in the paper already uses gaseous (atmospheric) illumination. — [Ebert & Rheingans 2000](https://userpages.cs.umbc.edu/ebert/npr/volillus.pdf)
- It was applied to a 512x512x128 unsteady slot-jet flow volume. The authors report that vortex shedding and helical structure were much easier to see with boundary enhancement, silhouette enhancement and tone shading. — [Ebert & Rheingans 2000](https://userpages.cs.umbc.edu/ebert/npr/volillus.pdf)

**Boundary enhancement [V]**
- o_g = o_v · (k_gc + k_gs · |grad f|^k_ge). With k_gc = 0 only high-gradient regions remain. Example values: k_gc 0.7, k_gs 10, k_ge 2. — [Ebert & Rheingans 2000](https://userpages.cs.umbc.edu/ebert/npr/volillus.pdf)

**Silhouette enhancement and "sketch lines" [V]**
- o_s = o_v · (k_sc + k_ss · (1 - |n·v|)^k_se). Making everything except the silhouettes transparent gives a black-and-white sketch of the volume. Shadows are still computed from the unmodified opacity. — [Ebert & Rheingans 2000](https://userpages.cs.umbc.edu/ebert/npr/volillus.pdf)
- Plain n·v contours vary uncontrollably in thickness: too thick on flat regions, too thin on fine structures. Kindlmann et al.'s fix marks a sample as contour when |n·v| <= sqrt(T·kv·(2 - T·kv)), where kv is curvature along the view direction and T is the wanted thickness. — [Bruckner & Gröller TR 2007](https://www.cg.tuwien.ac.at/research/publications/2007/TR-186-2-07-02/TR-186-2-07-02-Technical%20Report.pdf)
- A cheap estimate of kv is the angle between the normals of two successive samples on the ray, divided by the step size. It adds almost no cost, because the normals are computed anyway. — [Bruckner & Gröller TR 2007](https://www.cg.tuwien.ac.at/research/publications/2007/TR-186-2-07-02/TR-186-2-07-02-Technical%20Report.pdf)
- Contour-only volume rendering (Csébfalvi et al. 2001) maps gradient magnitude and gradient-view angle to color and opacity, ignores density values, and composites with maximum intensity projection by default. [P] — [authors' page](https://users.cg.tuwien.ac.at/balazs/PAPERS/EG01/link.html)

**Distance color blending [V]**
- c = (1 - k_ds · d^k_de) · c_v + k_ds · d^k_de · c_b, where d is the fraction of the depth through the volume and c_b is a bluish background. The authors cite painters' aerial perspective as the model. — [Ebert & Rheingans 2000](https://userpages.cs.umbc.edu/ebert/npr/volillus.pdf)

**Halos**
- The original version sums, over a neighborhood, the influence of voxels whose gradient points at the current sample and lies perpendicular to the view. The halo region is then made darker and more opaque. View dependence means features do not halo themselves. [V] — [Ebert & Rheingans 2000](https://userpages.cs.umbc.edu/ebert/npr/volillus.pdf)
- Bruckner & Gröller compute halos during rendering, slice by slice, front to back:
  - Seed: s = h(P) · |grad f|^alpha · (1 - n·v)^beta, with alpha = 32 and beta = 0.125 for all figures.
  - Spread: 4 passes of a widening 3x3 Gaussian over the gradient of the seed image, blended with the original seeds so that small features survive.
  - Map: a profile function turns halo intensity into color and opacity.
  - [V] — [Bruckner & Gröller halo TR 2007](https://www.cg.tuwien.ac.at/research/publications/2007/TR-186-2-07-04/TR-186-2-07-04-Technical%20Report.pdf)
- Halo cost: one third of the reference frame rate (10.26 against 29.34 fps, 256^3 volume, 512x512 image), with halo generation run every 4th slice. [V] — [halo TR 2007](https://www.cg.tuwien.ac.at/research/publications/2007/TR-186-2-07-04/TR-186-2-07-04-Technical%20Report.pdf)
- A background-colored smooth halo plus a black contour halo, with no shading at all, gives a stylized cartoon-like effect in their Figure 10d. [V] — [halo TR 2007](https://www.cg.tuwien.ac.at/research/publications/2007/TR-186-2-07-04/TR-186-2-07-04-Technical%20Report.pdf)
- The 2D ancestor is unsharp masking of the depth buffer (Luft et al. 2006): the difference between depth and blurred depth drives local contrast and color. [S] — [SIGGRAPH history entry](https://history.siggraph.org/?p=113615)

**Tone shading [V]**
- A Gooch-style warm-to-cool interpolation on the signed dot product of sample gradient and light, added to the gaseous illumination. Example weights: 0.3 yellow, 0.3 blue, 0.6 directed light. — [Ebert & Rheingans 2000](https://userpages.cs.umbc.edu/ebert/npr/volillus.pdf)

**Style transfer functions / lit sphere [V]**
- Each transfer-function entry holds an image of a shaded sphere in place of a color. The sample looks it up with the x and y of its eye-space normal, and neighboring styles are linearly interpolated over the data value. — [Bruckner & Gröller TR 2007](https://www.cg.tuwien.ac.at/research/publications/2007/TR-186-2-07-02/TR-186-2-07-02-Technical%20Report.pdf)
- Contour samples push the lookup outward toward the sphere's rim, so the contour color comes from the artwork itself. — [Bruckner & Gröller TR 2007](https://www.cg.tuwien.ac.at/research/publications/2007/TR-186-2-07-02/TR-186-2-07-02-Technical%20Report.pdf)
- Cost was about the same as a normal transfer function: 8.1-12.8 fps against 10.1-12.5 fps (256x256x230, GeForce 7900 GTX). — [Bruckner & Gröller TR 2007](https://www.cg.tuwien.ac.at/research/publications/2007/TR-186-2-07-02/TR-186-2-07-02-Technical%20Report.pdf)
- Lighting behaves as a headlight: it turns with the camera. — [Bruckner & Gröller TR 2007](https://www.cg.tuwien.ac.at/research/publications/2007/TR-186-2-07-02/TR-186-2-07-02-Technical%20Report.pdf)
- Their opacity rule includes a (1 - |g|) term so that nearly homogeneous regions, where gradient direction is noise, are not enhanced. — [Bruckner & Gröller TR 2007](https://www.cg.tuwien.ac.at/research/publications/2007/TR-186-2-07-02/TR-186-2-07-02-Technical%20Report.pdf)

**Ghosted and exploded views [V]**
- Context-preserving rendering multiplies opacity by |g|^((k_t · s · (1 - d) · (1 - alpha_prev))^k_s), with shading intensity s, normalized eye distance d and accumulated opacity alpha_prev. k_t acts like a clipping-plane depth and k_s sets the sharpness of the transition. — [Bruckner et al. 2006](https://www.cg.tuwien.ac.at/research/publications/2006/bruckner-2006-ICE/bruckner-2006-ICE-Paper.pdf)
- Exploded views cut the volume into convex parts (split interactively from the bounding box) and move them apart with a rigid-body force model: return, explosion and viewing forces. — [Bruckner & Gröller exploded-view TR 2006](https://www.cg.tuwien.ac.at/research/publications/2006/TR-186-2-06-03/TR-186-2-06-03-Technical%20Report.pdf)

### Inferences
- **Carries over directly:** distance blending, tone shading, matcap, halos. All of them tolerate soft gradients.
- **Carries over only with a guard:** boundary and silhouette enhancement. Smoke has wide soft gradients, so (1 - |n·v|) fires in noise. Weight by |grad f| and use the ray-normal-difference curvature estimate.
- **Weak for smoke:** exploded views and curvature ridge/valley emphasis. There are no nameable parts, and second derivatives of simulated density are noisy.
- **Cheap matcap route:** write one mean-normal buffer during the march, then do a single lookup per pixel and posterize the result. This loses per-layer mixing but makes the style a post-process, and it feeds the existing tone tracer. The per-sample version is the faithful one.
- **Halo shortcut:** if the march also outputs 4-8 depth slabs (section 4), run the seed-spread-map pipeline per slab in 2D. That is close to the published every-4th-slice scheme.
- **Temporal behavior:** all of these are continuous functions of density, view and light, so they inherit the smoothness of the simulation. None places marks, so there is no popping. Silhouette terms shimmer where the gradient is weak.
- **CPU cost:** one gradient per sample (6 extra trilinear lookups with central differences, or a precomputed gradient grid) is the main extra. Everything else is a few arithmetic operations.

### Gaps
- No paper was found that evaluates these enhancements on sparse, animated smoke for artistic use. The jet example is a single still.
- Kindlmann et al. 2003 was not read directly (its PDF exceeded the fetch size limit). The formula above is as reported by Bruckner & Gröller.

---

## 2. Stippling and halftoning, and keeping dots coherent

### Takeaway
Stippling a volume is cheap and very different from the existing looks. The simplest robust recipe is a fixed set of evenly spaced particles, each with a constant random threshold, drawn only when the local tone is darker than that threshold. Coherence comes from advecting the particles and fading them, not from re-optimizing a 2D pattern each frame. No paper was found that does this for animated smoke specifically.

### Cited Findings

**Volume stippling (Lu et al. 2002, 2003)**
- A preprocess builds point lists at all resolutions, and combinations of feature enhancements change the style. The press release claims it is 10 times faster than some conventional methods. [P] — [Purdue news release](https://www.purdue.edu/uns/html4ever/021125.Ebert.stippling.html)
- The number of stipples drawn per voxel is adjusted to control density and shading and to enhance boundaries and silhouettes. Busking et al. criticize the images as often noisy and lacking detail, partly because there is no hidden-surface removal. [V, as described by Busking et al.] — [Busking et al. 2008](https://repository.tudelft.nl/file/File_83323481-10f2-49ed-806f-6ad37b055dc5?preview=1)
- The 2003 follow-up extends the system to both volumes and surfaces. [S] — [bibliography entry](https://isgwww.cs.uni-magdeburg.de/~stefans/npr/entry-Lu-2003-IIS.html)

**Particle framework (VolumeFlies, Busking, Vilanova & van Wijk 2008) [V]**
- Four stages: locate features, redistribute particles, filter (hidden ones out), render. Rules use only information local to the particle, so cost depends on particle count and not on grid size. — [Busking et al. 2008](https://repository.tudelft.nl/file/File_83323481-10f2-49ed-806f-6ad37b055dc5?preview=1)
- Even spacing comes from mutual repulsion of particles constrained to an isosurface. — [Busking et al. 2008](https://repository.tudelft.nl/file/File_83323481-10f2-49ed-806f-6ad37b055dc5?preview=1)
- Two ways to shade: scale dots by the lighting value, or give each particle a constant random number in [0,1] and draw it only if its lighting is below that number. Very bright areas should have no dots at all. — [Busking et al. 2008](https://repository.tudelft.nl/file/File_83323481-10f2-49ed-806f-6ad37b055dc5?preview=1)
- Non-surface variant: particles at random places where the gradient exceeds a threshold, shown or hidden by a density transfer function. — [Busking et al. 2008](https://repository.tudelft.nl/file/File_83323481-10f2-49ed-806f-6ad37b055dc5?preview=1)
- Occlusion without a mesh: splat view-facing cones and keep the particles whose color survives. — [Busking et al. 2008](https://repository.tudelft.nl/file/File_83323481-10f2-49ed-806f-6ad37b055dc5?preview=1)
- Preprocessing took 15-130 s for most figures (about 27,000 to 450,000 particles) and 360 s for the densest one (1.3 million). Drawing ran at 1-30 fps. — [Busking et al. 2008](https://repository.tudelft.nl/file/File_83323481-10f2-49ed-806f-6ad37b055dc5?preview=1)

**Stipples as a lookup-table accident [V]**
- Gerl got a volume stippling renderer as a by-product, by putting dots into a 3D lighting transfer function indexed by curvature. On real data, curvature noise turned intended strokes into dots. — [Gerl 2006](https://www.cg.tuwien.ac.at/research/publications/2006/gerl-2006-vhi/gerl-2006-vhi-pdf.pdf)

**Coherence**
- Frame-coherent stippling (Meruvia Pastor, Freudenberg & Strothotte 2002) fixes a point hierarchy to the model's surface, so dots are not recomputed per frame. [S] — [DOI](https://doi.org/10.2312/EGS.20021002)
- Video stippling (Houit & Nielsen 2010) reuses last frame's points. Points are removed where the image got brighter and added where it got darker, with probability proportional to the change, followed by centroidal Voronoi relaxation. Residual jitter remains. Cost is quadratic in the number of points: 9.5 s for the first frame at 1,000 points, 832 s at 10,000. [P] — [arXiv 1011.6049](https://ar5iv.labs.arxiv.org/html/1011.6049)
- Garcia et al. 2021 work entirely at compositing: an implicit 3D grid built from object positions in a G-buffer gives anchor points, splats are drawn at them, a fractalization step keeps screen density constant, and an order-independent blend avoids popping. [P] — [project page](https://typhomnt.github.io/research/coherent_splat_stylization)
- Instant Stippling on 3D Scenes (Pacific Graphics 2018) uses one precomputed 2D blue-noise sequence. Its static nature is said to help frame-to-frame coherence. [S] — [author copy](http://jianweiguo.net/publications/papers/2018_PG_InstantStippling.pdf)

### Inferences
- **Recipe A, 3D advected dots (best motion):** seed particles in the volume in proportion to density, advect with velocity (the existing stroke carrier already does this), project, look up lit tone at the pixel, and reject by the per-particle random threshold. Fade radius in and out near the threshold so that dots grow rather than pop. Reseed where density of dots falls, delete where it rises. Needs density, velocity, tone map and depth. Cost is linear in particles.
- **Recipe B, 2D threshold map (least work):** compare the tone map with a tiled blue-noise mask, or a clustered-dot screen for a newsprint look. Dots are static on the screen, so tone slides under them (a "shower door" effect), but there is no flicker. Needs the 2D tone map only, and costs one comparison per pixel.
- Centroidal Voronoi relaxation per frame is a poor fit for sequences: it is slow, and moving smoke makes points crawl.
- Dot size and dot count are two separate artist controls. Offer both, because they read differently: size gives halftone, count gives scientific stipple.
- Dot color can come from the heat ramp, which gives pointillist fire at no extra cost.

### Gaps
- Lu et al. 2002 and 2003 could not be opened (the library host refused automated access), so their enhancement formulas and point budgets are unverified.
- No source was found on stippling a time-varying smoke volume with advected dots. Recipe A is an untested combination.

---

## 3. Hatching, engraving and flow-based line looks

### Takeaway
Two very different looks are available. Hatching places separate strokes along a direction field and can reuse the existing stroke engine. Engraving modulates the width of a fixed family of parallel lines and needs almost nothing but the tone map. For smoke the direction field should come from velocity or from iso-depth lines, because curvature is unreliable on noisy or blobby data.

### Cited Findings

**Volume hatching by evenly spaced streamlines (Gerl 2006) [V]**
- Pipeline: ray-cast, estimate principal curvature direction, project it to the screen, then place streamlines with Jobard & Lefer's evenly spaced algorithm in 2D. — [Gerl 2006](https://www.cg.tuwien.ac.at/research/publications/2006/gerl-2006-vhi/gerl-2006-vhi-pdf.pdf)
- Strokes are cut from the streamlines wherever lighting is below a threshold, as if following the line with a pen and drawing only in the dark. Strokes are ordered dark to light and refitted as smooth splines. — [Gerl 2006](https://www.cg.tuwien.ac.at/research/publications/2006/gerl-2006-vhi/gerl-2006-vhi-pdf.pdf)
- Tone comes from four layers with different thresholds and spacings. Cross-hatching adds layers with the direction turned in image space, for the dark layers only. — [Gerl 2006](https://www.cg.tuwien.ac.at/research/publications/2006/gerl-2006-vhi/gerl-2006-vhi-pdf.pdf)
- See-through hatching: hatch one isosurface per opacity peak and overlay them, with sparser strokes for more transparent ones. More than two at once became hard to read. — [Gerl 2006](https://www.cg.tuwien.ac.at/research/publications/2006/gerl-2006-vhi/gerl-2006-vhi-pdf.pdf)
- Time per frame: 1.3-3.4 s with all layers, 0.18-0.3 s with a single pen-and-ink layer. Streamline tracing and filtering dominate. The author concludes that two streamline sets (hatch and cross-hatch) would be enough. — [Gerl 2006](https://www.cg.tuwien.ac.at/research/publications/2006/gerl-2006-vhi/gerl-2006-vhi-pdf.pdf)

**Direction fields [V]**
- One preferred 3D direction projected onto the surface gives a look like wood engraving. It breaks down where the direction is perpendicular to the surface. — [Busking et al. 2008](https://repository.tudelft.nl/file/File_83323481-10f2-49ed-806f-6ad37b055dc5?preview=1)
- Principal curvature directions are undefined on flat or spherical areas. Busking et al. weight each particle by a reliability rho = 1 - |2(|s| - 1/2)|, with s the shape index, and smooth the cross-field with those weights. — [Busking et al. 2008](https://repository.tudelft.nl/file/File_83323481-10f2-49ed-806f-6ad37b055dc5?preview=1)
- Following n x v draws iso-depth lines. They approximate silhouettes, often look sketchy, and also work as a hatching pattern. — [Busking et al. 2008](https://repository.tudelft.nl/file/File_83323481-10f2-49ed-806f-6ad37b055dc5?preview=1)
- Yuan & Chen hatch from a pre-shuffled list of surface points: the first n points for the wanted stroke density, minus those that fail a random test against illumination. They note that tying strokes to surface points helps animation coherence. — [Yuan & Chen 2004](https://cfcs.pku.edu.cn/baoquan/docs/20180621152621466265.pdf)
- Animating evenly spaced streamlines: Jobard & Lefer 2000 compute each frame's set from the previous one and establish correspondences between streamlines. [S] — [Eurographics record](https://diglib.eg.org/handle/10.2312/8827)

**Engraving by line-width modulation**
- Ostromoukhov's digital facial engraving morphs a virtual layer of equidistant straight lines to follow the face, and ties line width to the furrow of a graver. An engraving style is a set of such layers with tone masks. [S] — [SIGGRAPH 1999 paper](https://www.cs.princeton.edu/courses/archive/fall00/cs597b/papers/SIGGRAPH99_FacialEngraving_1200dpi.pdf)
- Rosin & Lai reduce this to ordered dithering. The dither matrix is a V-shaped ramp across rows, so that thresholding gives horizontal lines whose width follows tone. [P] — [arXiv 2008.05336](https://ar5iv.labs.arxiv.org/html/2008.05336)
  - Black cross-lines are added in the darks and white cross-lines in the lights, by combining with a second, vertical matrix.
  - Lines bend because the matrix is displaced vertically by a shading value from a simple proxy shape.
  - Upsampling, dithering and downsampling removes the blocky look.

**Woodcut, charcoal and texture hatching from the tone map (XDoG) [V]**
- S = (1 + p) · G_sigma · I - p · G_k·sigma · I, followed by a soft threshold: 1 above epsilon, 1 + tanh(phi · (S - epsilon)) below. p sets edge emphasis, epsilon the level that turns white, phi the softness. — [Winnemöller et al. 2012](https://users.cs.northwestern.edu/~sco590/winnemoeller-cag2012.pdf)
- The flow-based version blurs across and along edges, following the smoothed structure tensor. — [Winnemöller et al. 2012](https://users.cs.northwestern.edu/~sco590/winnemoeller-cag2012.pdf)
- Woodcut: strong structure-tensor blur (sigma_c about 5) and extreme edge emphasis (p about 100). Pencil shading: sigma about 0.4 and phi about 0.01. Charcoal: a much larger filter (sigma_e about 7). — [Winnemöller et al. 2012](https://users.cs.northwestern.edu/~sco590/winnemoeller-cag2012.pdf)
- Hatching: several thresholds of the same image mask scanned hatch textures of different directions, which are then multiplied. — [Winnemöller et al. 2012](https://users.cs.northwestern.edu/~sco590/winnemoeller-cag2012.pdf)
- Noise in flat regions can be amplified badly at some threshold settings. — [Winnemöller et al. 2012](https://users.cs.northwestern.edu/~sco590/winnemoeller-cag2012.pdf)

**LIC (line integral convolution) looks**
- 3D LIC smears a noise volume along the flow. Interrante & Grosch discuss emphasizing regions of interest, clarifying depth order, and encoding temperature or vorticity in line width and color. [P] — [NASA report 1998](https://ntrs.nasa.gov/archive/nasa/casi.ntrs.nasa.gov/19980234598.pdf)
- Their halos come from a second LIC volume made with larger noise elements, which blocks the view around each thread. [V, as described by Ebert & Rheingans] — [Ebert & Rheingans 2000](https://userpages.cs.umbc.edu/ebert/npr/volillus.pdf)

**Illustrative flow lines and surfaces**
- Depth-dependent halos (Everts et al. 2009): each line is a view-facing strip with a black core and white margins, and the margins are pushed back in depth with distance from the core. Lines at equal depth do not cut each other, and the gap widens with depth difference. Interactive, and shown on simulated water flow. [V, from the authors' two-page poster; the full paper was not read] — [Everts poster](https://tobias.isenberg.cc/personal/papers/Everts_2009_IRD.pdf)
- Smoke surfaces (von Funck et al. 2008): a streak surface of fixed mesh, with triangle opacity k / (area · cos gamma), multiplied by shape-quality, curvature and age terms. Stretched triangles thin out like real smoke, and no remeshing is needed. 50,000 vertices ran at 11 fps. [V] — [von Funck et al. 2008](https://people.kth.se/~weinkauf/publications/documents/vonfunck08a.pdf)
- IRIS (Hummel et al. 2010) makes flow surfaces readable by making them more opaque where they curve away from the viewer. Opacity from the image-space derivative of n_z shows nested rolled-up tubes better than opacity from the view angle. Adds image-space silhouettes and stripe textures with constant screen spacing. More than 15 fps. [V] — [Hummel et al. 2010](https://web.cs.ucdavis.edu/~hamann/HummelGarthHamannHagenJoyVis2010PaperFinal08032010.pdf)
- Hummel et al. warn that hatching on a flow surface can be misread as flow direction. [V] — [Hummel et al. 2010](https://web.cs.ucdavis.edu/~hamann/HummelGarthHamannHagenJoyVis2010PaperFinal08032010.pdf)
- Illustrative Stream Surfaces (Born et al. 2010) combine contour lines, halftoning, surface streamlines, and movable cuts and slabs. [S] — [record](https://hgpu.org/?p=4271)
- The field is surveyed in Brambilla et al., Eurographics STAR 2012 (pp. 75-94). [S] — [survey record](https://vis.uib.no/publications/Brambilla12Illustrative)

**Showing motion in a still (Joshi & Rheingans 2005) [V]**
- Speedlines: smooth curves through a feature's centroid or extreme points over several time steps, simplified by using every 2nd to 4th position. Thick and dark for old times, thin and light toward the feature. — [Joshi & Rheingans](https://www.cs.usfca.edu/~apjoshi/papers/illustration.pdf)
- Flow ribbons: the band between two speedlines. It fades into the background, stops short of the feature, and covers what is behind it, which is hinted by short dashes. — [Joshi & Rheingans](https://www.cs.usfca.edu/~apjoshi/papers/illustration.pdf)
- Strobe silhouettes: keep only the trailing side of earlier frames, tested by grad f · motion < 0, with less detail for older ones. Not suited to motion that retraces its own path. — [Joshi & Rheingans](https://www.cs.usfca.edu/~apjoshi/papers/illustration.pdf)

**Schlieren and shadowgraph looks**
- Schlieren shows the first derivative of refraction as light and dark relief, and color filters turn direction into hue. Shadowgraphs show the second derivative. [V] — [Brownlee et al. 2010](https://www.osti.gov/servlets/purl/982208)
- With e the ray's displacement and k a gain:
  - knife-edge: I = 0.5 - e_x · k (or e_y)
  - circular cutoff: I = 1 - |e| · k
  - color filter: hue from the direction of e, brightness from |e| · k
  - [V] — [Brownlee et al. 2010](https://www.osti.gov/servlets/purl/982208)
- Brownlee et al. trace bent photon paths, at about 13 fps for a 512x512 image with 35 million photons on a GeForce GTX 280. [V] — [Brownlee et al. 2010](https://www.osti.gov/servlets/purl/982208)
- Svakhine et al. 2005 put schlieren and shadowgraph styles into an illustrative volume renderer. [S] — [record](https://experts.arizona.edu/en/publications/illustration-and-photography-inspired-visualization-of-flows-and-/)

### Inferences
- **Engraving is the best ratio of look to work.** Per pixel: phase = (y + displacement(x, y)) / spacing; ink where the triangle wave of the phase is above the tone. For the displacement use depth, mean normal or optical depth, so that lines bulge over puffs. Output can be thresholded areas, or the lines can be traced and drawn with variable width by the ink medium. Needs the tone map plus depth or tau. Cost is a few operations per pixel.
  - In time, a screen-fixed line family never flickers, but the smoke slides under it. Displacement by depth makes lines wobble with the smoke, which reads as intended motion if depth is blurred first.
- **Hatching** can reuse most of what exists: the stroke engine, the velocity-carried strokes, and the tone tests. New parts are evenly spaced placement and the "pen down only in the dark" rule. Directions, in order of trust for smoke: projected velocity; tangent of the tone map (perpendicular to its gradient, smoothed by a structure tensor); iso-depth n x v; one fixed direction; curvature last.
  - Re-placing hatches every frame will flicker. Carry seeds with the velocity as the present strokes do, and only add or retire strokes by spacing.
- **Schlieren is nearly free.** For straight parallel rays, the integral of the density gradient across the view equals the screen gradient of optical depth. So e is approximately the screen gradient of tau, computed from one float buffer. It must be stored as tau, not as 8-bit opacity, which saturates in thick smoke. The Laplacian of tau gives the shadowgraph. It is smooth in time because tau is. It looks like a scientific photograph or a glass relief, unlike anything the renderer has.
- **Woodcut** is a filter on the tone map whose result can go straight into the existing area tracer. Edges can crawl on noisy smoke, so reuse the present 3-frame tone averaging.
- **Smoke sheets** need a seeding curve and integration over many frames of velocity. That is a stateful simulation step, which conflicts with rendering any frame on its own.
- **Strobe silhouettes** need only the tone maps of 2-4 earlier frames, plus velocity to pick the trailing side. The renderer already reads neighboring frames for tone smoothing.

### Gaps
- No academic source was found that hatches animated smoke and reports on coherence.
- Ostromoukhov 1999 and the Brambilla survey exceeded the download limit and were not read.
- Dong & Clapworthy's volumetric hatching and Treavett & Chen's pen-and-ink volume rendering are known only as citations inside other papers.

---

## 4. Contour families: nested isosurfaces, layers, topographic stacks

### Takeaway
The strongest unused idea here is splitting the smoke by depth, not by tone. Peeling the ray into a few layers gives stacked paper cutouts with shadows, and occlusion lines between puffs. The cheapest idea is illuminated (Tanaka) contours, which only change the width and color of the iso-tone lines that are already traced.

### Cited Findings

**Peeling the volume into layers**
- Opacity peeling (Rezk-Salama & Kolb 2006) starts a new layer when accumulated opacity has passed a high threshold and the local opacity has dropped below a low one. [V, as described in the feature peeling paper] — [Feature peeling 2007](https://eprints.cs.univie.ac.at/4958/1/2007_-_feature_peeling.pdf)
- Feature peeling splits each ray at local minima of its density profile. Minima are kept only if the slope to the next maximum exceeds a threshold, after low-pass filtering. [V] — [Feature peeling 2007](https://eprints.cs.univie.ac.at/4958/1/2007_-_feature_peeling.pdf)
- Neighboring rays may split at different depths. The fix is an importance value: 1 minus the normalized difference between a split depth and its 3x3 neighborhood average; low values are dropped. [V] — [Feature peeling 2007](https://eprints.cs.univie.ac.at/4958/1/2007_-_feature_peeling.pdf)
- Feature peeling ran at about 8 fps for the first layer and 5 fps for the fourth, at 512x512; opacity peeling ran at 4.3 and 2.0 fps. [V] — [Feature peeling 2007](https://eprints.cs.univie.ac.at/4958/1/2007_-_feature_peeling.pdf)

**Nested isosurfaces as line drawings**
- Yuan & Chen draw each isosurface's lines separately, write depth only at stroke pixels, and leave the gaps transparent, so several nested shells stay visible at once. [V] — [Yuan & Chen 2004](https://cfcs.pku.edu.cn/baoquan/docs/20180621152621466265.pdf)
- Feature lines are found by filtering a G-buffer of n·v. Perturbing the filter's size and sample positions gives a wobbly felt-pen line. [V] — [Yuan & Chen 2004](https://cfcs.pku.edu.cn/baoquan/docs/20180621152621466265.pdf)

**Lines straight from the volume (Burns et al. 2005; already known, new details only) [V]**
- Coherent extraction reuses the cells that held contours in the previous frame as seeds, then adds seeds by walking along gradients toward the zero set, at most five steps. This also follows a changing iso-threshold. — [Burns et al. 2005](https://pixl.cs.princeton.edu/pubs/Burns_2005_LDF/volines.pdf)
- One example is a hypersonic turbulent flow simulation (150x110x60), so contours of flow data were shown. — [Burns et al. 2005](https://pixl.cs.princeton.edu/pubs/Burns_2005_LDF/volines.pdf)
- Suggestive contours and hidden-line removal cost much more than plain contours, and were left out during interaction. — [Burns et al. 2005](https://pixl.cs.princeton.edu/pubs/Burns_2005_LDF/volines.pdf)

**Illuminated contours (Tanaka)**
- Contour lines are drawn light on the lit side and dark on the shaded side. Tanaka's width follows the cosine of the angle between slope aspect and light azimuth. [S] — [Kennelly & Kimerling 2001 record](https://pure.psu.edu/en/publications/modifications-of-tanakas-illuminated-contour-method/)
- Kennelly & Kimerling base the width on the cosine between surface normal and light instead, as in hill shading. [S] — [same record](https://pure.psu.edu/en/publications/modifications-of-tanakas-illuminated-contour-method/)
- The usual software method splits contours into short segments and styles each by its bearing. [S] — [Manifold example](https://manifold.net/doc/mfd9/example__tanaka_contours.htm)

**Layered illustration of 3D models**
- A TU Delft paper converts a mesh into a 2D layered vector illustration by partitioning it into parts that can be ordered by visibility. [S] — [author copy](https://publications.graphics.tudelft.nl/rails/active_storage/blobs/redirect/eyJfcmFpbHMiOnsibWVzc2FnZSI6IkJBaHBBZ3dLIiwiZXhwIjpudWxsLCJwdXIiOiJibG9iX2lkIn19--eb891493859aaad6e7cf8809bf7a9a909f2c5f54/EPD09.pdf)

### Inferences
- **Layered paper recipe:** during the march, output K = 4-7 layers, each with its own alpha and mean depth. Trace each layer's alpha contour with the present tracer, fill it with one flat color, and draw a blurred, offset copy of the next nearer layer beneath it as a drop shadow. Order far to near.
  - Two ways to split. **Fixed depth slabs** are stable but show cut planes as straight edges on slanted puffs. **Feature peeling** follows puffs, but layer numbers can jump between frames.
  - A middle way is slabs whose borders follow a blurred mean-depth map. This is untested.
  - Input is the full 3D march, but only as extra outputs of the same rays. Time cost is small; memory is K more buffers and K more traces.
- **Puff-over-puff lines:** with layers available, the border of a near layer over a far one is a depth-discontinuity line. It is the "overlapping cauliflower" line of comic clouds, which iso-tone lines cannot give.
- **Tanaka lines need only a width and color function on existing iso-tone lines:** width = w0 · |cos(angle of line normal to light)|, white if facing the light, black if not. On a mid-gray fill the tone stack reads as relief. Use many evenly spaced levels (8-20) of opacity or tau. In time it behaves exactly like the lines that already exist.
- **Topographic stack of tau** (many thin levels, every fifth heavier) is a variant with no new code beyond level choice and line weight.
- Suggestive contours and ridges depend on second or third derivatives, and simulated smoke is rough at grid scale. Expect heavy pre-blur. Low priority.

### Gaps
- No academic paper was found on a paper-cut or layered-paper look for volumes. The recipe is a combination of peeling and halos.
- The Tanaka sources were seen only as abstracts or snippets.

---

## 5. NPR smoke, cloud and fire papers, including 2015-2026

### Takeaway
After 2006 the literature moves away from procedural cartoon smoke toward examples: keyframes drawn over a simulation, and neural style transfer. No non-neural cartoon-smoke rendering paper from 2015-2026 turned up in several differently worded searches. The transferable ideas are drawing over a simulation with advected artwork, and shape goals ("cusps and curves") for fire silhouettes.

### Cited Findings

**Stylized keyframes over a simulation (Browning et al. 2014) [V]**
- The artist draws some frames over a simulation. In-betweens come from patch-based morphing, where patches are advected forward and backward along the simulated velocity and the search window is centered on the advected position. — [Browning et al. 2014](https://gfx.cs.princeton.edu/pubs/Browning_2014_SKA/nprfluid.pdf)
- Simply advecting and blending keyframe pixels follows the motion but distorts the drawing style. — [Browning et al. 2014](https://gfx.cs.princeton.edu/pubs/Browning_2014_SKA/nprfluid.pdf)
- Exact interpolation of keyframes causes pulsing at the keys, so they approximate them over 2-3 neighboring keys. — [Browning et al. 2014](https://gfx.cs.princeton.edu/pubs/Browning_2014_SKA/nprfluid.pdf)
- Cost: roughly 10, 30, 100 or 240 minutes for frames of 200, 400, 600 or 800 pixels square, on a cluster with one node per frame. — [Browning et al. 2014](https://gfx.cs.princeton.edu/pubs/Browning_2014_SKA/nprfluid.pdf)
- They judge that earlier smoke, liquid and fire NPR tends toward one particular cartoon look, largely because of the coherence problem. — [Browning et al. 2014](https://gfx.cs.princeton.edu/pubs/Browning_2014_SKA/nprfluid.pdf)

**Drawing the dynamics (Energy-Brushes, Xing et al. 2016) [V]**
- The user draws strokes (outlines, lines, textures), then sketches "energy brushes" that emit flow particles. Each particle carries a small velocity field of type wind, swirl or smoke, and deforms nearby strokes. — [Xing et al. 2016](https://www.research.autodesk.com/app/uploads/2023/03/energybrushes-interactive-tools-for.pdf_recLZKwlbN9z9hOXd.pdf)
- Anchor, stretch and rigidity constraints keep a drawn shape recognizable while it moves, for example a pointed tip. — [Xing et al. 2016](https://www.research.autodesk.com/app/uploads/2023/03/energybrushes-interactive-tools-for.pdf_recLZKwlbN9z9hOXd.pdf)
- A 2026 follow-up, Elemental Alchemist, generates scene-aware brushes for particle effects. It controls behavior, not rendering style. [P] — [arXiv 2605.10014](https://arxiv.org/html/2605.10014v1)

**Cartoon fire**
- Di Fiore, Claes & Van Reeth 2004 build stylized gaseous animation from single 2D flame shapes under user control. [S] — [CASA 2004 paper](https://documentserver.uhasselt.be/bitstream/1942/7925/1/CASA2004.pdf)
- For *Elemental* (2023), artists asked for the classic "cusps and curves" of drawn flames in the fire characters' silhouettes. [S] — [Pixar ElementalFire paper](https://graphics.pixar.com/library/ElementalFire/paper.pdf)
- The production method transferred such shapes from hand-painted styles onto calmer simulations by neural style transfer. Artists had masks, animated parameters and pattern speed as controls. A feed-forward network replaced the costly optimization. [P] — [SIGGRAPH 2023 talk](https://history.siggraph.org/learning/singed-silhouettes-and-feed-forward-flames-volumetric-neural-style-transfer-for-expressive-fire-simulation-by-kanyuk-azevedo-ortiz-and-tang)

**Neural style transfer for smoke (brief)**
- Transport-based transfer (Kim et al. 2019) finds a velocity field that moves density toward an image style. [S] — [arXiv 1905.07442](https://arxiv.org/pdf/1905.07442)
- The Lagrangian version (2020) stores style on particles, which makes it coherent by construction. It took about an hour for a 200x300x200 simulation, against about a day before. [P] — [arXiv 2005.00803](https://ar5iv.labs.arxiv.org/html/2005.00803)
- A neural cellular automaton version (2025) trains on one frame and reports 0.8 s per frame at inference, against 10 s and 463 s for the two older methods. Its limits are repeated patterns and little variation across the smoke. The abstract calls this real-time, which 0.8 s per frame is not in the usual sense. [P] — [arXiv 2502.09631](https://arxiv.org/html/2502.09631v1)
- The conference poster for the same work states under 10 s per frame, which is looser than the 0.8 s in the paper. [S] — [BMVC 2025 poster](https://bmva-archive.org.uk/bmvc/2025/assets/papers/Paper_18/poster.pdf)

**Appearance and turbulence by example [S]**
- Fluidymation transfers both the look and the motion of a filmed medium, such as watercolor on wet paper, to an animation. — [Eurographics copy](https://diglib7.eg.org/bitstream/handle/10.1111/cgf14398/v40i7pp021-032.pdf)
- Example-based turbulence style transfer (2018) carries the small-scale motion of one simulation to another by patch synthesis on velocity fields. — [Pixar page](https://graphics.pixar.com/library/FluidStyleTransfer)

### Inferences
- **Painted keys as a control, without the patch optimizer:** let the artist paint over the tone map of a few frames (for example "make this darker", "cut a highlight here"), and carry the painted offsets along the velocity between keys. Offsets on a smooth tone map blur far less visibly than advected artwork would. This keeps the useful half of Browning et al. at a tiny part of the cost.
- **Cusps and curves without a network:** sharpen traced contours by moving points along the curvature normal, so that convex bulges get rounder and concave points get sharper. This is a 2D curve operation on the existing outlines, and would suit both flame tips and cumulus puffs. It needs curve correspondence, or a strength tied to a smooth field, to avoid popping.
- Neural transfer does not fit a CPU renderer that must draw any frame on its own. If wanted, it belongs before the renderer, as a modified VDB.

### Gaps
- He & Xu 2005 (smoke), You et al. 2009 and Eden et al. 2007 (liquid) are known only as citations in Browning et al.
- No dedicated academic paper on painterly or cel-shaded volumetric clouds from 2015-2026 was found. Absence from these searches is not proof that none exists.
- The Pixar site now redirects its library pages, so neither Pixar PDF was opened.

---

## 6. Abstraction by few primitives: blobs, filaments, shapes

### Takeaway
Smoke can be reduced to very few primitives, and there is solid mathematics for finding vortex curves in a velocity field. These give the most abstract looks (balls, curls, rings) but need fitting or eigenvalue solves and identity tracking over time, so they are the most work of all groups here.

### Cited Findings

**Vortex filaments**
- Angelidis & Neyret 2005 simulate smoke from closed vortex curves. Simulating filaments alone was almost free and the filament editor ran in real time; nearly all time went into moving the smoke particles. A heavy explosion used 2 rings and 100 noise vortices. [V] — [Angelidis & Neyret 2005](https://www.dgp.toronto.edu/~silex/Publications/AN05.pdf)
- They draw each smoke particle as an ellipse stretched by the flow's deformation (its Jacobian), which costs four times the evaluations. [V] — [Angelidis & Neyret 2005](https://www.dgp.toronto.edu/~silex/Publications/AN05.pdf)
- Smoke Rings from Smoke (Weißmann, Pinkall & Schröder 2014) extracts filaments from any 3D velocity field. They are the zero set of a complex function, found as the eigenvector of the smallest eigenvalue of a sparse, Laplacian-like matrix. The filament strength sets how many appear. [P] — [Caltech page](https://multires.caltech.edu/pubs/SRfS/)
- Spherical Clebsch maps (Chern et al. 2017) give a map of the fluid whose level lines are closed vortex lines. Code is published as Houdini files. [P] — [project page](https://cseweb.ucsd.edu/~alchern/projects/Clebsch/)

**Blobs and Gaussians**
- Condor et al. 2025 represent the Disney cloud with 5,600 Gaussian primitives in 224 KB, against about 4 GB for a 1024^3 grid. [P] — [arXiv 2405.15425](https://arxiv.org/html/2405.15425)
- A smoke asset took about 900 Gaussians in 37 KB, against 550 MB on a 512^3 grid. [S] — [arXiv 2405.15425](https://arxiv.org/pdf/2405.15425)
- Rapid Sketch Modeling of Clouds (Wither, Bouthors & Cani 2008) builds cumulus shapes from sketches with a point-based implicit surface. [S] — [Eurographics record](https://diglib.eg.org/items/32bdeb0e-8efe-4383-b761-c171484dd13f)

**Simple shapes for image regions**
- Arty Shapes (Song et al. 2008) segments a picture and fits circles, rectangles, triangles, superellipses and robust convex hulls to the regions. A trained classifier picks the shape for each region. The authors compare results with late Matisse and Kandinsky. [S] — [Eurographics record](https://diglib.eg.org/items/ad2bd17c-4020-47d6-a0a2-15e0a7ce8f7b)

### Inferences
- **2D shape abstraction (moderate work):** take the traced tone areas, split them into parts, and replace each with a circle, ellipse, superellipse or hull. It works on existing geometry. Coherence is the problem: shapes jump when regions merge or split.
- **3D blob abstraction (more work, better motion):** fit 50-500 spheres to density, advect them with velocity, and refit softly every few frames with the previous solution as the start. Draw each as a disc or scalloped arc with its own shadow crescent, far to near. This gives storybook puffs, and identity over time comes from tracking the blob. Input: density and velocity.
- **Curls from vorticity (cheaper than filament extraction):** find the strongest local maxima of screen-projected vorticity and draw a logarithmic spiral at each, with radius from the core size and handedness from its sign. Track maxima between frames by advection. This gives the ornamental curls of prints and tattoos through the existing stroke engine.
- **Streamlines with depth-dependent halos** (section 3) are the safe entry to this family. They give tangled-thread smoke with no fitting.

### Gaps
- No paper was found that draws fitted blobs or extracted filaments as stylized shapes. The sources give representations; the drawing step is my proposal.
- Fitting time for Condor et al. was not found in the part read.

---

## 7. Patents seen in passing

### Takeaway
Four came up. This is not a patent search and not legal advice.

### Cited Findings
- US 8,115,766 B2 (Purdue Research Foundation; granted 2012): illustrative effects (including contours, schlieren and shadowgraph) from pre-integrated tables with view-dependent gradient masking. Google Patents lists it as expired for unpaid fees, with a lapse around February 2020. [P] — [Google Patents](https://patents.google.com/patent/US8115766B2/en)
- US 10,467,794 B2 (Autodesk; granted 2019): animating graphical objects with velocity fields of flow particles, matching Energy-Brushes. Listed as active with an adjusted expiry of 27 February 2037. The claims themselves were not read. [P] — [Google Patents](https://patents.google.com/patent/US10467794)
- US 8,446,413: computer-generated engravings with line width that follows luminance. Status not checked. [S] — [USPTO copy](https://image-ppubs.uspto.gov/dirsearch-public/print/downloadPdf/8446413)
- US 9,396,580: programmable system for artistic volumetric lighting. Status and claims not checked. [S] — [USPTO copy](https://image-ppubs.uspto.gov/dirsearch-public/print/downloadPdf/9396580)

### Inferences
- The two worth a professional look before building close equivalents are 8,446,413 (engraving) and 10,467,794 (user-sketched flow particles that deform strokes).

### Gaps
- Legal status shown on Google Patents is an assumption by Google, not a legal finding.

---

## 8. Ranking: ten techniques with the most distinct look for the least work

### Takeaway
Start with the four that need only buffers the renderer has or nearly has: engraving, Tanaka contours, stippling and schlieren. Then add one extra march output each for matcap (mean normal) and layered paper (depth layers). The ranking is my judgment, not a finding from any source.

### Cited Findings
Sources for each entry are in the sections named in the last column.

| # | Technique | New look | Inputs | Primitive | New work | In animation | See |
|---|---|---|---|---|---|---|---|
| 1 | Engraving: width-modulated parallel lines, displaced by depth | Banknote, old print | tone map, depth or tau | lines or areas | Very low: one per-pixel formula | No flicker; tone slides under screen-fixed lines | 3 |
| 2 | Stippling with a per-dot threshold | Scientific ink, pointillism | density, velocity, tone map | dots | Low; very low for the static 2D mask | Good if dots are advected and faded | 2 |
| 3 | Tanaka illuminated contours | Relief map, embossed layers | tone map or tau, light direction | lines | Very low: a style on lines that exist | Same as the present iso-tone lines | 4 |
| 4 | Layered paper: depth layers, flat fill, drop shadow | Cut-paper theater | full march, 4-7 layer outputs | areas | Medium-low | Stable with fixed slabs, riskier with feature peeling | 4 |
| 5 | Schlieren / shadowgraph | Scientific photograph, glass relief | float tau only | areas (continuous tone) | Very low | Very good | 3 |
| 6 | Hatching and cross-hatching along flow | Pen and ink | tone map, velocity | strokes | Medium-low: placement rules for the existing engine | Good only if seeds are carried | 3 |
| 7 | Matcap / style transfer function | Any painted sphere | mean normal, or per-sample gradient | areas | Low | Very good; light turns with the camera | 1 |
| 8 | Woodcut by flow-aligned XDoG | Carved black and white | tone map only | areas | Low | Fair; edges crawl on rough smoke | 3 |
| 9 | Threads with depth-dependent halos | Tangled hair, fine line art | velocity, density, depth | lines | Medium | Good if lines are carried by the flow | 3 |
| 10 | Strobe silhouettes, speedlines, ribbons | Comic motion | tone maps of earlier frames, velocity | lines | Medium-low | Made for motion; clutters if motion retraces | 3 |

### Inferences
- **Why this order:** 1, 3 and 5 are per-pixel or per-line formulas. 2 and 6 reuse the advected-stroke machinery. 4 and 7 need new march outputs but no new drawing code. 8 is an image filter in front of the present tracer. 9 and 10 need new geometry.
- **Shared groundwork that unlocks the most:** (a) float optical depth, for 1, 3 and 5; (b) mean normal, for 7 and better displacement in 1; (c) 4-7 depth layers with alpha and depth, for 4, for halos, and for puff-over-puff outlines.
- **Just below the cut:** halos between layers (an add-on to 4 more than a look of its own); fitted blobs and vorticity curls (very distinct, but the most work); warm-cool tone shading and aerial perspective (tiny work, but close to what color ramps already give).
- **Not recommended now:** exploded views, curvature ridges and valleys, suggestive contours, smoke surfaces, neural transfer.
- **Coherence rule that recurs across the sources:** either fix marks to the screen (steady, but the smoke slides under them) or attach them to moving points with fades. Re-solving placement for every frame is what flickers.

### Gaps
- None of the ten was prototyped, so effort and motion quality are estimates.
- CPU cost was not measured. The literature's timings are for GPUs that are 15-20 years old.
