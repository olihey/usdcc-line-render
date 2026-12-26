# Feature lines through transparent, refractive and reflective surfaces (Modes A / B / C) — state as of Dec 2026

Reading conventions used in these notes:

- **Cited Findings** are things read in a source this session (link given). Where only a search-result snippet was read rather than the page itself, the bullet says "(snippet only)".
- **Inferences** are my own engineering extrapolation. Items marked **[SPECULATIVE DESIGN]** are unpublished designs; items marked **[BACKGROUND, unverified this session]** are recalled from general knowledge and were not re-checked against a source.
- Several primary PDFs could not be opened (ACM paywall, 403s, scanned PDFs, timeouts). These are listed under Gaps for each question.

---

## 1. Ray-traced feature lines: Ogaki & Georgiev 2018, Choudhury & Parker 2009, West et al. 2021, follow-ups — how do they detect lines along ray paths, how do they propagate through specular bounces, and what would vectorizing them take?

### Takeaway
All published "lines in reflections/refractions" methods are sample-based and image-space: they compare per-sample attributes (IDs, normal, depth, UV) between neighbouring camera paths and repeat the comparison at each specular depth. None produces vector output, and no 2022–2026 paper was found that does. The Arnold method is covered by a granted Autodesk US patent, which matters for an open-source reimplementation.

### Cited Findings

**Ogaki & Georgiev 2018 (Arnold toon / contour_filter), read via the patent text**
- The paper is "Production Ray Tracing of Feature Lines", SIGGRAPH Asia 2018 Technical Briefs; the same inventors hold US 11,087,523 B2, assigned to Autodesk, whose figures show the method in Arnold — [Google Patents US11087523](https://patents.google.com/patent/US11087523)
- It is a post-process on stored per-pixel samples and traces no extra rays: "Every sample is tested for line intersection by performing a ray-tracing-like operation in image space." — [Google Patents US11087523](https://patents.google.com/patent/US11087523)
- Per-sample feature attributes: object ID, shader ID, texture coordinate, surface normal, depth (ray hit distance), plus an optional shader-supplied "feature color". Shaders can also output per-sample line colour and width that override globals — [Google Patents US11087523](https://patents.google.com/patent/US11087523)
- Detection thresholds: texture-space distance for UVs, an angle for normals, a colour distance for feature colour — [Google Patents US11087523](https://patents.google.com/patent/US11087523)
- Search region is a disc stencil with diameter equal to the maximum line width; an intersection is valid only if the image-space distance to the neighbour is under half the tested line's width — [Google Patents US11087523](https://patents.google.com/patent/US11087523)
- Priority: each target/neighbour pair has a priority sample, by default the one with the shorter hit distance (front silhouettes win). Pairs are visited front to back, the search stops at the first valid intersection, and user per-object priorities can override depth order — [Google Patents US11087523](https://patents.google.com/patent/US11087523)
- Reflection/refraction: each sample stores a **tree of reflection and refraction events** with feature and line attributes at every node; leaves are non-specular hits. Detection runs on the root (primary hit) first, then samples with no line are re-tested with reflection attributes, then refraction attributes. "the attribute trees of all samples are traversed in sync, in breadth-first order", so reflected lines cover refracted ones. Line colours are tinted by cached path throughput — [Google Patents US11087523](https://patents.google.com/patent/US11087523)
- Anti-aliasing comes from the sample density plus the pixel filter; minimum line width is fixed at half a pixel — [Google Patents US11087523](https://patents.google.com/patent/US11087523)
- Stated limitations: lines can be missed "when a no-line object is placed in front of a thick-line object and their silhouettes overlap" (the proposed fix, multiple intersections per ray, is not implemented); per-sample attribute caching costs memory at high sample rates (mitigated by tiles); dashed or distance-varying lines would need endpoint/distance measurement and are not delivered — [Google Patents US11087523](https://patents.google.com/patent/US11087523)
- The paper itself states the method "supports ray-traced reflection and refraction" but is "incompatible with blurry effects like glossy reflection/refraction, depth of field, and motion blur" (snippet only; the PDF returned 403) — [Ogaki & Georgiev PDF, Autodesk](https://blogs.autodesk.com/media-and-entertainment/wp-content/uploads/sites/162/sa2018_feature_line_drawing.pdf)
- The patent's view of prior art: Choudhury & Parker is "limited to constant line width and color" and assumes a sample lies near at most one straight edge; Bauer 2017 accumulates a sub-pixel contour image with "sub-optimal contour fidelity"; Kim et al. 2008 handles only single reflection and double refraction; Grabli et al. 2004 (Freestyle) uses object-space edge extraction, which is hard to extend to reflection and refraction — [Google Patents US11087523](https://patents.google.com/patent/US11087523)

**Choudhury & Parker 2009**
- "Ray Tracing NPR-Style Feature Lines" (NPAR 2009) renders silhouette edges, crease lines and primitive intersection lines with controllable on-screen width, using a variant of cone tracing that measures distances in screen space — [Utah project page](https://www.sci.utah.edu/~roni/website/research/projects/NPR-lines)
- It uses extra probe ("stencil") samples per pixel, which the Arnold patent calls redundant and costly at high sample rates — [Google Patents US11087523](https://patents.google.com/patent/US11087523)

**Bauer 2017 (mental ray)**
- "A New Contour Method for Highly Detailed Geometry" (SIGGRAPH 2017 Talks) uses sub-pixel sub-sampling for flicker-free contours, is implemented in mental ray Unified Sampling, and "supports contours in transparency, reflection and refraction" — [SIGGRAPH History Archive](https://history.siggraph.org/?p=84262)

**West et al. 2021**
- "Physically-based Feature Line Rendering", ACM TOG 40(6), SIGGRAPH Asia 2021, article 246. Key idea: feature lines are modelled as **view-dependent light sources** that are sampled as part of ordinary light paths, so they integrate into existing physically based renderers — [CGEngLab page](https://cgenglab.github.io/en/publication/sigga21_featureline)
- Motivation: earlier methods render lines only "on immediately visible surfaces or in specular reflections"; the path-based method targets glossy reflection, depth of field and dispersion — [SIGGRAPH History Archive](https://history.siggraph.org/?p=214164)
- Authorship conflict in sources: the SIGGRAPH archive title lists only West, while the ACM record is reported to list West, Georgiev, Gruson, Hachisuka (snippet only) — [SIGGRAPH History learning page](https://history.siggraph.org/learning/physically-based-feature-line-rendering-by-west/)

**2022–2026 follow-ups**
- West & Mukherjee, "Stylized Rendering as a Function of Expectation" (SIGGRAPH 2024): a generalized rendering equation covering realistic transport and a class of stylized visuals, so glossy reflections and colour bleed can affect stylized shading and vice versa. It is about stylized shading, not line geometry — [SIGGRAPH History Archive](https://history.siggraph.org/?p=164273)
- Tong & Hachisuka (arXiv 2506.00870, 2025) treat stylized rendering as nonlinear light transport and note that branching into exponentially many paths gives exponential render and storage cost (snippet only) — [arXiv 2506.00870](https://arxiv.org/html/2506.00870v1)
- Bénard & Hertzmann's tutorial covers ray-traced feature lines only briefly in its overview chapter, as a route that accounts for reflections and refractions; its visibility chapter does not mention transparency, reflection or refraction — [Bénard & Hertzmann, ar5iv](https://ar5iv.labs.arxiv.org/html/1810.01175)

### Inferences
- The common mechanism is "compare the hit records of neighbouring camera paths at equal path depth and equal interaction type". Ogaki & Georgiev make this explicit with attribute trees; that data structure is effectively a "specular G-buffer" and is the natural starting point for our Mode C backward approach (see Q4).
- Vectorizing such a result needs three things the papers do not provide: (a) exact sub-pixel localisation of the discontinuity (bisection with extra camera rays between two samples that disagree), (b) chaining localized points into curves with consistent topology, and (c) an object-space identity and arclength parameter for each curve so that dashes, tapering and stroke textures are stable. The patent itself lists dashed lines as needing endpoint and distance measurement that the method does not have.
- **Patent caution:** US 11,087,523 is granted and assigned to Autodesk. A design that stores per-sample attribute trees and runs a disc-stencil, priority-ordered image-space line test per specular level sits close to what it describes. This is not legal advice; the project should get the claims reviewed before adopting approach (i) of Q4 in that exact form.
- [BACKGROUND, unverified this session] My recollection of West et al. 2021 is that each path segment gets a query region whose width follows the line width, extra samples in that region are compared on mesh ID / normal / depth / albedo, and a detected line terminates the path and returns the line colour as emission. Glossy bounces then blur lines naturally. Treat as unconfirmed.
- [BACKGROUND, unverified] Choudhury & Parker's edge strength is the fraction of stencil rays that hit a different primitive or have a foreign depth/normal, peaking when half the stencil disagrees.

### Gaps
- The West et al. 2021 PDF and project page (lines.rexwe.st) could not be opened (connection reset), so the detection region, the features compared and the specular propagation rule are unverified.
- The Choudhury & Parker PDF downloaded as binary and no PDF text tool was available locally; whether stencils are traced for secondary rays is unverified.
- The Ogaki & Georgiev paper PDF returned 403; performance numbers were not obtained. The patent text was used instead.
- No neural or denoiser-aware feature-line paper for 2022–2026 was found in the searches run; this is absence of evidence from a limited search, not proof none exists.

---

## 2. Production tools: how do they handle lines in reflections/refractions and behind semi-transparent objects?

### Takeaway
Every production renderer that shows lines in reflections or refractions does it per ray depth in image space and exposes a small, consistent set of controls: a trace-depth limit, per-depth width taper, colour/alpha modification of transmitted or reflected ink, and per-material visibility toggles. The object-space tools (Blender Line Art, Freestyle, Pencil+) do not refract lines at all: they offer per-material occlusion overrides, and Pencil+ re-renders lines into 3ds Max reflection/refraction maps.

### Cited Findings

**Arnold**
- The toon shader is an NPR solution "provided in combination with the contour_filter" — [Arnold for Houdini docs](https://help.autodesk.com/cloudhelp/ENU/AR-Houdini/files/shaders/shading/arnold_for_houdini_shading_ah_Toon_html.html)
- Docs advise switching Edge Detection to Shading Normal when the edge has bump — [Arnold for Maya docs](https://help.autodesk.com/cloudhelp/ENU/AR-Maya/files/am-Arnold_for_Maya_User_Guide/shaders/surface/arnold_for_maya_surface_am_Toon_html.html)
- Mechanism for reflection/refraction is the attribute tree described in Q1 — [Google Patents US11087523](https://patents.google.com/patent/US11087523)

**V-Ray (VRayToon)** — from third-party mirrors of the Chaos docs, not the official page
- VRayToon is an atmospheric effect giving outlines only. "Do reflections/refractions" makes outlines appear in reflections and refractions and "might increase render times"; "Trace bias" is the ray bias used when outlines are traced in reflections/refractions and depends on scene scale — [VRayToon mirror](https://initdc.github.io/VMAX_docs/VRayToon.html)
- Other controls: Normal threshold, Overlap threshold, Hide inner edges, Opacity (with map). Line quality depends on the image sampler; it does not work properly on objects with Cast Shadows off — [VRayToon mirror](https://initdc.github.io/VMAX_docs/VRayToon.html)

**Softimage / mental ray Toon Ink Lens**
- "Trace Depth" on the Toon Ink Lens shader sets how many levels of contour detection are computed; each level adds ink for surfaces seen through or reflected in others. Seeing a transparent object's front and back ink needs Trace Depth ≥ 2, and the renderer's ray depth is a hard ceiling — [Softimage 2014 docs](https://download.autodesk.com/global/docs/softimage2014/en_us/files/toon_npr_CreatingTransparencyandReflections.htm)
- "Taper" thins reflected/transmitted ink progressively per depth (negative values thicken); primary rays are unaffected — [Softimage 2014 docs](https://download.autodesk.com/global/docs/softimage2014/en_us/files/toon_npr_CreatingTransparencyandReflections.htm)
- Material side: Index of Refraction distorts what is seen through the surface, a Detection Threshold decides when a surface counts as transparent, and "Modify Surface Ink" / "Modify Refracted Ink" change ink colour, compositing and alpha for ink on the surface versus ink seen through it — [Softimage 2014 docs](https://download.autodesk.com/global/docs/softimage2014/en_us/files/toon_npr_CreatingTransparencyandReflections.htm)

**Redshift**
- Contours are shading-based, so they work with reflections, refractions, depth of field and motion blur, but are confined to the inner bounds of an object. Per-material "Visible in Reflection" / "Visible in Refraction" toggles hide contours in reflections/refractions including self-reflection (snippet only) — [Redshift Contour docs](https://help.maxon.net/r3d/maya/en-us/Content/html/Utility+Contour.html)

**RenderMan Stylized Looks**
- Works as a pixel-level post-process through display filters on NPR AOVs (NPRoutline, NPRsections, NPRlineNZ, NPRcurvature). A PxrStylizedLinesControl node (introduced in 27.2) has "Lines in Reflections", which writes line data into reflection-only surfaces, intended for stylized chrome, glass and mirrors (snippet only; exact page not opened) — [RenderMan 27 docs](https://rmanwiki-27.pixar.com/space/REN27/869007361.md)

**PSOFT Pencil+ 4 (3ds Max)**
- The "Pencil+ 4 Reflection/Refraction" map draws Pencil+ lines inside 3ds Max's standard Reflect/Refract, Flat Mirror and Thin Wall maps — [Pencil+ 4 Reflection/Refraction reference](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Material_ReflectionMap.html)
- Controls: Line Size Scale (%) to thicken reflected/refracted lines that come out too thin; line colour blend/replace with amount; **Output Edges** (choose which edge types appear in the reflection, e.g. outline only); colour range variation — [Pencil+ 4 Reflection/Refraction reference](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Material_ReflectionMap.html)
- Limitation stated: because the lines are drawn while rendering the standard 3ds Max maps, distance-dependent parameters such as Line Reduction "may not yield the expected results" — [Pencil+ 4 Reflection/Refraction reference](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Material_ReflectionMap.html)
- "Output to Render Elements Only" does not support Reflection/Refraction lines — [Pencil+ 4 Line Set reference](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html)
- Visible Lines and Hidden Lines have identical parameter sets with separate values, intended for industrial-drawing looks. Line sets higher in the list take precedence — [Pencil+ 4 Line Set reference](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html)
- Per-material "Draw Hidden Lines as Visible Lines": lines hidden behind objects with this material are drawn as visible, described as "Useful for drawing Lines on objects inside glass-like, transparent materials." Also "Draw Hidden Lines of Targets as Visible Lines" and "Mask Hidden Lines of Targets" with object and material lists — [Pencil+ 4 Line Related Functions](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Material_Line_Functions.html)
- No setting called "See-through" exists on that page — [Pencil+ 4 Line Related Functions](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Material_Line_Functions.html)

**Blender Line Art**
- Material Mask: "Material masks are a way to provide Line Art extra information about faces that caused the occlusion. So edges occluded by those faces can be selected to have different styles." "Levels" makes faces with the material behave as a set number of occlusion layers. Intersection Priority on a material overrides object/collection priority — [Blender manual source, material Line Art](https://projects.blender.org/blender/blender-manual/raw/branch/main/manual/render/materials/line_art.rst)
- Modifier side: Occlusion Level 0 is visible, 1 is "occluded by exactly one layer of faces", or a start/end range. Material Mask selects lines occluded by faces with chosen mask bits, with Exact Match requiring the exact bit combination. Intersection lines can be filtered by collection mask bits — [Blender manual source, Line Art modifier](https://projects.blender.org/blender/blender-manual/raw/branch/main/manual/grease_pencil/modifiers/generate/line_art.rst)
- In Blender 2.93 the same feature was called "transparency mask" with a "Use Transparency" toggle (snippet only) — [Blender manual 2.93 (de)](https://docs.blender.org/manual/de/2.93/render/materials/line_art.html)
- "Overlapping Edges as Contour" treats coincident edges as contour to avoid incorrect occlusion; "Force Backface Culling" speeds things up but can change occlusion levels — [Blender manual source, Line Art modifier](https://projects.blender.org/blender/blender-manual/raw/branch/main/manual/grease_pencil/modifiers/generate/line_art.rst)

**Blender Freestyle**
- QI Range: lines occluded by a number of surfaces between Start and End are rendered. Face marks include or exclude edges based on marked faces (One Face / Both Faces, Inclusive / Exclusive) (snippet only) — [Blender manual, Freestyle line set](https://docs.blender.org/manual/en/5.2/render/freestyle/view_layer/line_set.html)

### Inferences
- Pencil+ does not ray-trace line refraction with IOR. It re-renders its lines from whatever viewpoint the 3ds Max map uses. [BACKGROUND, unverified] Reflect/Refract is a cube-map render from the object pivot, Flat Mirror is a planar mirror re-render, and Thin Wall is an offset approximation of refraction through a pane. This is the "virtual camera" family of Q3, and explains the too-thin lines (hence the Scale control) and the missing render-element support.
- Blender's "transparency" is not physical: a material is assigned mask bits and an occlusion level count, and line sets select on those. This is a good storage model for our Mode A/B overrides.
- Style controls that recur across tools, and that our delegate should therefore expose:
  - maximum line trace depth, separately for reflection and transmission
  - per-depth width taper and a global scale for lines seen via specular paths
  - colour/alpha modification of lines seen through or reflected (and a switch for tinting by path throughput)
  - choice of which edge types survive into reflections/refractions
  - per-material "lines visible in reflection / in refraction" toggles
  - per-material "do not occlude lines" (hidden drawn as visible), occlusion level count, and mask bits
  - target lists (object/material) for exceptions

### Gaps
- finalToon, Cinema 4D Sketch and Toon, and Octane toon outline behaviour were not researched; one search for Octane returned nothing relevant.
- Official Arnold documentation for edge behaviour in reflections/transmission (and parameters such as priority or ignore-throughput) was not found on the pages opened; only the patent describes the mechanism.
- The official Chaos VRayToon page was not opened; mirrors may be outdated.
- I found no statement on whether Blender Line Art or Freestyle supports reflected/refracted lines; I believe neither does, but that is unverified.
- The PSOFT tutorial on line reflections returned 503.

---

## 3. Object-space / geometric approaches for specular paths: virtual cameras for planar mirrors, and specular path solving for curved reflectors/refractors

### Takeaway
Planar mirrors are exactly solvable in object space (virtual camera plus 2D clipping, recursively), and this is decades-old prior art. For curved surfaces, finding where a 3D point appears via a specular chain is the same mathematical problem as rendering caustics from a point light to a pinhole camera; solvers exist and are public, but complete solution-finding is practical only for one or two specular vertices, and nobody has published their use for line drawing.

### Cited Findings

**Planar and near-planar: beam tracing and virtual objects**
- Heckbert & Hanrahan, "Beam Tracing Polygonal Objects" (SIGGRAPH 1984): beams are swept through the scene instead of rays; this suits polygonal models because reflections are linear transformations and refractions are often approximately linear. Child beams are redirected with a 4×4 matrix; beam–surface intersection uses 2D polygon set operations with an occlusion method similar to Weiler–Atherton (snippet only; the PDF is a scan) — [CMU RI publication page](https://www.ri.cmu.edu/publications/beam-tracing-polygonal-objects)
- Ofek & Rappoport, "Interactive reflections on curved objects" (SIGGRAPH 1998): transform potentially reflected scene objects per reflector into **virtual objects** rendered as ordinary geometry; virtual vertices come from a "reflection subdivision", with an "explosion map" as an approximate accelerator for general polygonal reflectors (snippet only) — [SIGGRAPH History Archive](https://history.siggraph.org/?p=116564)
- Roger & Holzschuch, "Accurate Specular Reflections in Real-Time" (CGF 2006): exact computation of the reflection of **each scene vertex** on curved reflectors, handling arbitrary proximity and parallax (snippet only) — [Eurographics DL](https://diglib.eg.org/handle/10.2312/CGF.v25i3pp293-302)
- Kim, Yu, Yu, Lee, "Line-Art Illustration of Dynamic and Specular Surfaces" (SIGGRAPH Asia 2008): renders reflections/refractions in line-art style by propagating stroke directions from nearby opaque objects onto specular surfaces using multiperspective projections; GPU, real time (snippet only) — [SIGGRAPH History Archive](https://history.siggraph.org/?p=195186)
- The Arnold patent characterizes Kim et al. as limited to single reflection and double refraction — [Google Patents US11087523](https://patents.google.com/patent/US11087523)

**Specular path solving (endpoint-to-endpoint)**
- Walter, Zhao, Holzschuch, Bala, "Single Scattering in Refractive Media with Triangle Mesh Boundaries" (SIGGRAPH 2009): find the boundary point where the η-weighted half-vector opposes the normal, by Newton's method. With geometric normals it is a 1D solve converging in about 2–4 iterations; with interpolated shading normals it becomes a 2D solve using a pseudoinverse (slides, snippet only) — [Walter et al. talk slides](https://www.graphics.cornell.edu/~bjw/refractSiggraph09TalkFinal.pdf)
- Zeltner, Georgiev, Jakob, "Specular Manifold Sampling" (SIGGRAPH 2020): a unified manifold sampling strategy for reflective and refractive caustics and glints that revises the specular manifold constraints of Jakob & Marschner 2012 for robustness (snippet only) — [EPFL RGL page](https://rgl.epfl.ch/publications/Zeltner2020Specular)
- Wang, Hašan, Yan, "Path Cuts" (SIGGRAPH Asia 2020): targets **multi-bounce pure specular paths between a point light and a pinhole camera**, which earlier methods cannot find. It prunes path space with a hierarchy over triangle tuples and interval arithmetic; a path is admissible when at each bounce the normal aligns with the reflective/refractive half vector (snippet only; PDF too large to fetch) — [SIGGRAPH History Archive](https://history.siggraph.org/?p=213910)
- Fan et al., "Specular Polynomials" (SIGGRAPH 2024): fixed endpoints, k specular vertices each on a given triangle, reflection or refraction per vertex, 2k unknowns. Constraints become polynomials; a hidden-variable resultant reduces them to a univariate problem. Triangle tuples come from Path Cuts pruning — [arXiv 2405.13409](https://arxiv.org/html/2405.13409v1)
- Polynomial degrees: per-vertex constraints with interpolated normals reach degree 4 (reflection) and 6 (refraction); bivariate systems are degree 10–16 for two reflections, 10–24 for mixed, 18–48 for two refractions — [arXiv 2405.13409](https://arxiv.org/html/2405.13409v1)
- Chain length: one bounce is the main case (CPU solver); two bounces use a GPU bisection solver that is about an order of magnitude slower than Newton but finds many more solutions. Longer chains hit a combinatorial explosion that "makes finding all chains infeasible" — [arXiv 2405.13409](https://arxiv.org/html/2405.13409v1)
- Limits: bisection with finitely many pieces is not guaranteed to find all solutions for two or more bounces; refraction uses a piecewise rational approximation of the square root (error below 1e-3) that can be inaccurate for distant surfaces; superfluous roots are common (in one scene 52,285 resultant solutions gave 6,710 valid paths) — [arXiv 2405.13409](https://arxiv.org/html/2405.13409v1)
- On Newton methods: MNEE with fixed initialization "can only identify at most one specular chain connecting a given pair of endpoints"; SMS has unbounded variance because convergence basins can be very small; Newton with heuristic seeds can miss solutions when a triangle tuple holds several admissible paths — [arXiv 2405.13409](https://arxiv.org/html/2405.13409v1)
- "Bernstein Bounds for Caustics" (SIGGRAPH 2025, arXiv 2504.19163): bounds position and irradiance of caustic paths with rational functions in the Bernstein basis to pick contributing triangle tuples; scope is a single small light and purely specular surfaces, reported efficient for at most two specular vertices; code is public — [arXiv 2504.19163](https://arxiv.org/abs/2504.19163)
- Hong et al. 2025 (sample-space partitioning) note the substantial cost of repeated Newton iterations and describe convergence basins of initial guesses (snippet only) — [NVIDIA research PDF](https://research.nvidia.com/labs/rtr/publication/hong2025partition/hong2025partition_paper.pdf)
- Code: [mollnn/spoly](https://github.com/mollnn/spoly) and [mollnn/bound-caustics](https://github.com/mollnn/bound-caustics) — [arXiv 2405.13409](https://arxiv.org/html/2405.13409v1)

### Inferences

**Mapping to our problem.** "Point light → specular chain → pinhole camera" is exactly "3D feature-line point → specular chain → camera". Path Cuts, Specular Polynomials and Bernstein Bounds therefore answer "where in the image does point P appear?" directly, including multiple images. This mapping is my observation; none of those papers mentions line drawing.

**Planar mirrors (Mode C1) — exact, moderate effort. [Engineering extrapolation from beam tracing]**
1. Reflect the camera across the mirror plane (or equivalently reflect the scene).
2. Run the full object-space pipeline for that virtual camera. Occluding contours must be re-extracted because the viewpoint changed; view-independent lines can be reused.
3. Clip geometry to the mirror's front half-space, and for visibility ignore occluders behind the mirror plane.
4. Clip the resulting 2D strokes to the mirror's *visible* image region: its projected polygon minus anything in front of it, which is the mirror face's cell in the planar map.
5. Reflection flips handedness, so front/back-face tests and winding invert.
6. Recurse for mirror-in-mirror as a beam tree with a depth limit; clip regions intersect at each level.

**Flat refractors.** A thin-walled pane does not deviate rays, so it is pure Mode B. A thick parallel slab shifts rays laterally by an angle-dependent amount; that is not a projective map, and a linear approximation is good only near normal incidence. [BACKGROUND, unverified] Heckbert & Hanrahan make that same approximation.

**Curved reflectors/refractors — forward solve per point is possible but is the wrong primary tool.**
- Multiplicity: one 3D point can have zero, one or many images. The count changes when the point crosses a caustic surface of the camera's ray bundle, where two images merge and vanish.
- A glass solid needs at least two refractions (enter, exit), which is the hardest published case (degree 18–48, GPU bisection, not guaranteed complete).
- Cost scales with triangle-tuple count per feature point; for a line with many sample points this is large even with hierarchical pruning.
- Meshes with interpolated normals give continuous but only C0 images, so image curves kink at triangle edges; face normals break images apart.
- **[SPECULATIVE DESIGN] Continuation along the line.** Rather than solving independently per sample, solve once and track: differentiate the specular constraints with respect to the endpoint (the manifold-walk derivative of Jakob & Marschner) to predict how the image point moves as the 3D point slides along the feature edge, then correct with Newton. A branch ends when the specular vertex leaves the surface, at total internal reflection, when either leg becomes occluded, or at a fold where two branches meet (needs arclength continuation instead of stepping in the edge parameter). Seeds for the branches are the open problem, which is why Q4's backward pass is attractive.

**View-dependent contours do not transfer.** A silhouette as seen through a refractor is where n·ω = 0 for the direction ω of the *last path segment arriving at the surface*, not the direction to the camera. For a planar mirror ω comes from a single virtual viewpoint, so standard contour extraction works. For curved specular surfaces the effective camera is non-central (multiperspective, as Kim et al. exploit), so contour extraction would need a specular solve at every mesh vertex, per image branch. View-independent lines (creases, boundaries, material borders, marked edges, intersection curves) only need the point mapping and are far easier.

**Feasibility summary for the forward approach.** Planar mirrors: proven, exact, recommended. One-bounce curved reflection of view-independent lines: feasible with published solvers. Two-refraction glass with complete image finding: research-grade, expensive, incomplete. Three or more specular vertices: not practical by forward solving.

### Gaps
- Jakob & Marschner 2012 (Manifold Exploration), Hanika et al. 2015 (MNEE) and Loubet et al. 2020 (slope-space integrals) were not opened; statements about them above are either quoted from Fan et al. or background knowledge.
- The SMS PDF returned 403, so solver iteration counts, the two-stage normal-map solver and failure statistics are unverified.
- The Path Cuts PDF exceeded the fetch size limit; runtime numbers and maximum bounce counts are unverified.
- The Heckbert & Hanrahan PDF is a scan without a text layer; the exact refraction approximation and its validity range were not read.
- No publication was found that applies specular path solvers to feature lines or vector graphics.

---

## 4. Backward (camera-side) alternatives: specular G-buffer detection + vectorization, and warp-field inversion

### Takeaway
I found no published method that inverts the ray-traced pixel→surface map to place object-space lines in a refracted or reflected image. Both backward variants are therefore our own designs: (i) is a vectorized version of what Arnold already does and is the lower-risk route; (ii) keeps the unknown count at two regardless of chain length and yields true vector lines, but is unproven.

### Cited Findings
- The closest prior art for a per-sample record of the specular chain is Arnold's attribute tree, with breadth-first, per-level line detection — [Google Patents US11087523](https://patents.google.com/patent/US11087523)
- That same source states object-space edge extraction (Grabli et al. 2004) is hard to extend to reflection and refraction — [Google Patents US11087523](https://patents.google.com/patent/US11087523)
- An extended search for vector line drawing through refraction, curved-mirror silhouettes or inverse mapping of the refraction image returned only the image-space and ray-traced papers already listed (Ogaki & Georgiev, Kim et al., West et al., Choudhury & Parker) and nothing matching approach (ii) — [Ogaki & Georgiev PDF](https://blogs.autodesk.com/media-and-entertainment/wp-content/uploads/sites/162/sa2018_feature_line_drawing.pdf)
- Multiperspective projection as a model for curved reflection/refraction in line art is used by Kim et al. 2008 (snippet only) — [SIGGRAPH History Archive](https://history.siggraph.org/?p=195186)
- The tutorial literature recommends tracking visibility and topology carefully "rather than using heuristics", and notes that one erroneous test can make an entire curve disappear — [Bénard & Hertzmann, ar5iv](https://ar5iv.labs.arxiv.org/html/1810.01175)

### Inferences (all of this section is [SPECULATIVE DESIGN] unless noted)

**Common first step: the specular G-buffer.** Trace camera rays (grid plus adaptive refinement) through specular interactions only. Per sample store:
- a path signature: ordered list of (prim/material ID, interaction type R or T, front/back facing)
- the terminal non-specular hit: prim ID, face ID, barycentrics, world position, normal, arriving direction, path length
- throughput (for tinting and for a visibility weight)

A surface counts as specular for this purpose when roughness is under a user threshold; above it, lines are faded or dropped. Refraction needs a medium stack for nested or touching dielectrics, and a thin-walled flag where the material provides one.

**Approach (i): detect in the G-buffer, then vectorize.**
1. Within regions of equal signature, mark sample pairs whose terminal hits differ in ID, depth or normal beyond thresholds, or that straddle a known feature edge. The last test can be exact: look up the two terminal face IDs in the mesh's feature-edge table.
2. Localize each crossing by bisection with extra camera rays between the two samples, to a tolerance well below a pixel.
3. Chain crossings into polylines (multi-label marching squares over the signature/ID field), then fit curves.
4. Attach object-space identity: each crossing knows which 3D edge or contour it belongs to and its parameter along it, so dashes and tapering are stable.

Strengths: handles any chain length, contours in the refracted view come for free (they are ID/depth discontinuities), and signature boundaries themselves are drawable lines (facet edges in a gem, total-internal-reflection borders). Weaknesses: topology comes from sampling, so images thinner than the sample spacing are missed; creases need a normal threshold; cost grows with resolution. It is also the variant closest to the Autodesk patent.

**Approach (ii): invert the warp for each object-space line.**
1. Build an inverse index from terminal prim ID to the pixels that see it, per signature.
2. For a feature point P on an edge, take seed pixels whose terminal hit lies near P.
3. Solve F(x, y) = P by damped Newton in image coordinates, where F is "trace this camera ray through the chain and return the terminal hit". The Jacobian comes from ray differentials through the specular chain or from two offset rays. Each iteration costs one camera path.
4. Step along the edge with predictor–corrector continuation; choose step size from an image-space flatness tolerance.
5. End a branch on signature change (locate the exact end by bisection), on a terminal hit that is not the expected surface (occlusion), or on a fold; merge duplicates reached from several seeds.

The key property is that the unknowns stay at two (image x, y) for any number of bounces, whereas the forward formulation of Q3 has 2k unknowns. [BACKGROUND, unverified] This is the "shooting" form of two-point ray tracing known from seismology and from ray aiming in optical design, as opposed to the "bending" form that manifold methods use.

**Contours in the refracted view under (ii).** The contour's image is the set of image points whose camera path grazes the surface, i.e. the zero set of n·ω at the terminal hit. That is a curve in the image plane and can be traced directly by 2D continuation, seeded from G-buffer ID discontinuities. For polyhedral meshes with face normals it reduces to mapping the mesh edges whose two faces disagree in facing with respect to the arriving direction.

**Failure modes common to both.**
- Folds and caustics: near them the image of a short edge stretches without bound or compresses to nothing; expect long thin smears near the silhouette of a glass object.
- Multiple images: every seed region is a candidate, and sub-sample images are lost.
- Discontinuities: Newton can jump across a signature boundary and diverge; confine iterations to the seed's region.
- Bump and normal maps shatter the image; an option to ignore them for line paths is advisable.
- Rough surfaces have no sharp image.
- Dispersion is ignored (single IOR).
- Non-watertight or single-sided "glass" meshes in USD assets break medium tracking.

**Recommendation.** Implement the G-buffer once and use it for both: (ii) for view-independent edges where exact vector geometry and stable parameterization matter, and (i)-style discontinuity tracing for contours and signature borders. Keep planar mirrors on the exact virtual-camera path of Q3.

### Gaps
- No published prior art for approach (ii) was found. The search covered NPR/line-drawing terms; optics and seismology literature on two-point ray tracing was not searched, so the "shooting method" analogy is uncited.
- No measurements exist for either design; convergence rates, seed density needed and failure frequency on production glass assets are unknown until prototyped.
- Whether approach (i) infringes US 11,087,523 needs a claims-level legal read that was not done here.

---

## 5. Mode B details: transmittance accumulation, sampling density, transition points, relation to QI, and how tools expose it

### Takeaway
Mode B is Mode A with a weight per occluder instead of a count. The exact places where the occluder set changes along a line are the same events Appel-style QI propagation already finds, so sampling can be event-driven rather than dense, with extra adaptive samples only where opacity varies smoothly (textures, Fresnel).

### Cited Findings
- QI is defined as the number of occluders of a point; the initial value comes from a ray test "counting the number of mesh faces that intersect the line segment", excluding the point's own face — [Bénard & Hertzmann, ar5iv](https://ar5iv.labs.arxiv.org/html/1810.01175)
- "Two points that are connected by a curve that does not pass through any singularities must have the same visibility." Visibility changes only at image-space intersections (T-junctions), surface intersections, curtain folds (cusps) and bifurcations — [Bénard & Hertzmann, ar5iv](https://ar5iv.labs.arxiv.org/html/1810.01175)
- At an image-space intersection the far edge gets QI q+2, or q+1 if the occluder is a boundary; "at most one ray test is necessary for each connected component" — [Bénard & Hertzmann, ar5iv](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Embree's argument filter functions are designed for exactly this: "to accumulate opacity for transparent shadows, count the number of surfaces along a ray, collect all hits along a ray" — [Embree README](https://raw.githubusercontent.com/RenderKit/embree/master/README.md)
- Softimage exposes a transparency Detection Threshold (when a surface counts as transparent), separate modification of ink seen through a surface, and per-depth tapering — [Softimage 2014 docs](https://download.autodesk.com/global/docs/softimage2014/en_us/files/toon_npr_CreatingTransparencyandReflections.htm)
- Arnold tints line colour by cached path throughput — [Google Patents US11087523](https://patents.google.com/patent/US11087523)
- Pencil+ exposes a per-material binary override ("Draw Hidden Lines as Visible Lines") aimed at glass — [Pencil+ 4 Line Related Functions](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Material_Line_Functions.html)
- Blender exposes per-material mask bits plus an occlusion "Levels" count — [Blender manual source, material Line Art](https://projects.blender.org/blender/blender-manual/raw/branch/main/manual/render/materials/line_art.rst)
- Diepstraten et al. derive a view-dependent transparency model for technical illustration from hand-drawing rules, with an image-space depth-sorting algorithm — [Eurographics DL](https://diglib.eg.org/items/00285899-4c2f-4fa6-b039-682d49e0014a)

### Inferences
**Weighted QI.** For each interval of a line, keep the ordered occluder list (prim, material, facing, distance) rather than only its length. Then Mode A reads the count, Mode B reads the product of per-occluder transmittances, and both come from one all-hits ray. I found no source using the term "weighted QI"; it is my framing.

**Per-hit transmittance from the allowed material models [SPECULATIVE DESIGN; parameter names are BACKGROUND, unverified this session].**
- Cutout: if UsdPreviewSurface `opacityThreshold` > 0, the hit is binary (ignored or fully opaque) after texture lookup.
- Presence/alpha: UsdPreviewSurface `opacity`, standard_surface `opacity`, OpenPBR `geometry_opacity` give α directly; transmittance is 1 − α.
- Specular transmission: standard_surface `transmission` / OpenPBR `transmission_weight` with `transmission_color`; per interface multiply by (1 − Fresnel) and the tint. With a transmission depth, apply distance attenuation between paired entry and exit hits.
- Thin-walled flag: one hit stands for both interfaces.
- Metalness or zero transmission: opaque.

**Interface counting.** A closed glass solid is two interfaces, so it attenuates twice and counts as two faces in raw QI. Offer "count closed solids once" using front/back pairing; it fails on open or inconsistent meshes, so fall back to per-face counting there.

**Fresnel.** Including Fresnel makes lines behind glass fade toward the glass's silhouette. That is physically motivated and, as far as I recall, coincides with the illustration rule that transparency falls off near edges (see Q7), so it should be a style toggle rather than always on.

**Colour.** Multiply line colour by accumulated transmission tint, with an "ignore tint" switch, mirroring Arnold's throughput tinting and Softimage's refracted-ink modifiers.

**Deterministic, not stochastic.** The all-hits product is exact and noise-free, which suits vector output. Stochastic transparency belongs to rasterizers and would force temporal filtering.

**Sampling and transitions.**
1. Take event parameters from the planar map / view graph: image-space crossings of the line with occluder contours and boundaries, and 3D piercings of surfaces.
2. Cast one all-hits ray at the midpoint of each interval for robustness instead of trusting propagation alone.
3. Where an occluder has textured opacity or Fresnel variation, subdivide adaptively while the transmittance difference between samples exceeds a tolerance, and bisect to place cutout edges.
4. Quantize transmittance into user-defined bands (or keep it continuous for gradients), then merge adjacent intervals in the same band.

**Deep line output.** Storing the occluder list per interval gives a "deep" stroke record that a compositor can re-style without re-rendering. I found no existing tool that outputs this for lines.

**Limit of Mode B.** It ignores ray bending, so it is exact only for thin-walled or IOR ≈ 1 materials. For solid glass it is a ghosted stylization: the line is drawn where the object is, not where its refracted image is.

### Gaps
- UsdPreviewSurface, standard_surface and OpenPBR specifications were not opened this session; the parameter names and semantics above (including any `opacityMode` input in newer UsdPreviewSurface revisions) must be checked against the specs.
- No tool documentation was found that grades line style by continuous opacity of the occluder; all tools found use binary or layer-count overrides.
- Cinema 4D Sketch and Toon's handling of transparency was not researched.

---

## 6. Mode A details: robust occluder counting and CAD conventions

### Takeaway
Mode A is established practice (Appel's quantitative invisibility; Freestyle and Blender Line Art ship it). The hard part is numerical robustness at grazing rays, coincident geometry and open meshes, plus a product decision on whether a "layer" means a face or an object.

### Cited Findings
- Back-faces and concave contours always have QI greater than zero; "Only convex edges can produce visible contours"; a boundary edge on a back-face is invisible — [Bénard & Hertzmann, ar5iv](https://ar5iv.labs.arxiv.org/html/1810.01175)
- "In practice, any of these tests can be corrupted by numerical errors"; suggested mitigations are ignoring tests near a threshold and voting among multiple tests — [Bénard & Hertzmann, ar5iv](https://ar5iv.labs.arxiv.org/html/1810.01175)
- For interpolated contours on smooth surfaces it is unclear whether QI can be propagated safely, so multiple ray tests per curve are the simplest choice; contour-consistent tessellation gives accurate visibility but is complex and slow — [Bénard & Hertzmann, ar5iv](https://ar5iv.labs.arxiv.org/html/1810.01175)
- An item-buffer approach can compute QI too, "allowing hidden line rendering with different styles, e.g., dotted lines" (attributed to Kaplan) — [Bénard & Hertzmann, ar5iv](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Planar maps generalize the view graph with 2D regions; CGAL provides a 2D arrangement implementation; BSP-based maps are costly and numerically sensitive — [Bénard & Hertzmann, ar5iv](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Blender Line Art selects by occlusion level or range, lets a material count as several layers, and warns that forced back-face culling changes occlusion levels — [Blender manual source, Line Art modifier](https://projects.blender.org/blender/blender-manual/raw/branch/main/manual/grease_pencil/modifiers/generate/line_art.rst)
- Freestyle selects lines by a QI range (the manual's demo uses 3 to 7) (snippet only) — [Blender manual, Freestyle line set](https://docs.blender.org/manual/en/5.2/render/freestyle/view_layer/line_set.html)
- Embree: with high build quality "the filter functions may be called multiple times for the same primitive hit", hits exactly on an edge may be reported twice, and the docs suggest collecting reported geomID/primID pairs and ignoring duplicates — [Embree README](https://raw.githubusercontent.com/RenderKit/embree/master/README.md)
- Pencil+ separates Visible and Hidden line styles and lets one line set mask the hidden lines of others — [Pencil+ 4 Line Set reference](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html)

### Inferences
- **Counting rule.** Count per face crossing by default (matches Appel, Freestyle, Blender), and offer per-material "levels" (0, 1, n) plus an optional "closed solids count once" mode. With back-face culling on, counts roughly halve; document that rather than hide it.
- **Self-hit filtering.** Exclude by identity, not by epsilon alone: skip the faces incident to the edge (and for a vertex sample, its one-ring), then apply a scale-aware origin offset. At silhouettes both incident faces graze the ray and must both be excluded.
- **Duplicates and coincident geometry.** De-duplicate hits by (geomID, primID). For coplanar duplicates, merge hits closer than a tolerance from different prims only if the user opts in, since stacked decals are legitimate geometry. Blender's "Overlapping Edges as Contour" is the analogous edge-side fix.
- **Open meshes.** Parity-based reasoning fails; use raw counts.
- **Belt and braces.** Combine propagation (few rays, consistent topology) with a midpoint all-hits ray per interval and flag disagreements; rays are cheap relative to a wrong stroke.
- [BACKGROUND, unverified] CAD convention (ISO 128 / ASME Y14.2–Y14.3) uses continuous thick lines for visible edges and thin dashed lines for hidden ones, normally a single hidden style regardless of depth, with a precedence rule that a visible line wins over a coincident hidden line, which wins over a centre line. This supports the user's requested priority/overlap-cut feature and suggests "all hidden layers share one style" as the default preset.

### Gaps
- ISO 128 / ASME standards were not consulted; the CAD convention statement is from memory.
- Appendix C of the Bénard & Hertzmann tutorial (numerical robustness detail) was beyond the portion read.
- No source was found on how production tools treat exactly coplanar overlapping faces for occlusion counting beyond Blender's edge option.

---

## 7. NPR and perceptual literature: how illustrators draw transparent and reflective objects, and the style controls that follow

### Takeaway
The literature on depicting transparency in line art is thin: one directly relevant paper (Diepstraten et al. 2002) plus adjacent work on highlight lines and on line art for specular surfaces. Illustration practice favours simplification (outline plus sparse cues, selective show-through) over physical refraction, which argues for making Mode B the default and Mode C an opt-in.

### Cited Findings
- Diepstraten, Weiskopf, Ertl, "Transparency in Interactive Technical Illustrations" (CGF 21(3), Eurographics 2002, pp. 317–325): evaluates traditional manual methods of showing transparency, extracts a small set of rules, and proposes a view-dependent transparency model with a hardware-accelerated image-space depth-sorting algorithm for scenes mixing opaque and non-opaque objects — [Eurographics DL](https://diglib.eg.org/items/00285899-4c2f-4fa6-b039-682d49e0014a)
- The same paper notes that plain line or sketch drawings lose the detail of transparent objects because only outlines are drawn, and names Hamel et al. as the only earlier NPR work specifically on transparency (snippet only) — [Diepstraten et al. PDF, Duke](https://courses.cs.duke.edu/spring03/cps296.8/papers/eg02-diepstratenTrasparencyInInteractiveIllustrations.pdf)
- DeCarlo & Rusinkiewicz (NPAR 2007) define suggestive highlights and principal highlights: lines depicting the brightest regions, drawn light on dark, and cite Weidenbacher et al. 2006 for illustrating specular reflections of the environment (snippet only) — [Highlight lines paper, Princeton](https://gfx.cs.princeton.edu/pubs/DeCarlo_2007_HLF/highlights_npar07.pdf)
- Gooch et al. 1998 keep shading in mid-tones so edge lines and highlights remain prominent in technical illustration (snippet only) — [Gooch et al. 1998](https://www.cs.princeton.edu/courses/archive/fall00/cs597b/papers/gooch98.pdf)
- Kim et al. 2008 orient strokes on specular objects according to the reflected or refracted surfaces rather than the reflector itself (snippet only) — [SIGGRAPH History Archive](https://history.siggraph.org/?p=195186)
- Production tools encode the same simplifications: thinner ink per depth (Softimage Taper), choice of edge types in reflections such as outline only (Pencil+ Output Edges), glass that simply does not hide lines (Pencil+) — [Softimage 2014 docs](https://download.autodesk.com/global/docs/softimage2014/en_us/files/toon_npr_CreatingTransparencyandReflections.htm), [Pencil+ 4 Reflection/Refraction reference](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Material_ReflectionMap.html)

### Inferences
- [BACKGROUND, unverified this session] As I recall Diepstraten et al.'s rules (after Hodges' illustration handbook): faces of transparent objects never shine through other transparent objects; opaque objects occluded by two transparent objects do not shine through; transparency falls off close to the edges of a transparent object and increases with distance from them. If confirmed, these translate directly into controls:
  - a maximum number of transparent layers a line may be seen through (default 1)
  - a switch for whether transparent objects' own lines show through other transparent objects
  - edge falloff of show-through, which Fresnel weighting in Mode B reproduces
- Style controls suggested by the combined evidence:
  - per path type styles: direct, hidden behind opaque (per layer), behind transparent (by transmittance band), reflected (per bounce), refracted (per bounce)
  - width taper and opacity fade per depth
  - edge-type filter per path type (for example outlines only in reflections)
  - halo gap where a nearer line crosses a farther one, for depth legibility
  - optional highlight lines on reflective/transparent objects as a separate line type
  - "glass convention" preset: own outline solid, contents drawn lighter or thinner, no refraction
- Mode C matters mainly for mirrors, chrome and hero glass shots; for instruction-manual and CAD looks, bending lines through glass is usually unwanted.

### Gaps
- The Diepstraten PDF timed out twice and the EG digital library returned 403, so the rule list is recalled, not quoted.
- I found no reliable source on manga/anime conventions for glass and mirrors (for example broken or lighter lines behind glass, diagonal highlight strokes). Statements about them would be anecdotal.
- Interrante's work on transparent surfaces, haloed lines (Appel, Rohlf, Stein 1979), and cutaway/ghosted-view papers (Li et al. 2007; Diepstraten et al. 2003; Viola et al. on importance-driven transparency) were not opened; they appeared only as titles in results.

---

## 8. Ray tracing infrastructure for a CPU/GPU delegate

### Takeaway
Embree 4 covers everything Modes A and B need on CPU (all-hits through argument filters, robust traversal, curve primitives), with documented caveats about duplicate callbacks. Ordered all-hit traversal on GPU APIs is still an active topic in 2026, so a CPU-first design for final-frame quality is the safer choice.

### Cited Findings
- `RTC_SCENE_FLAG_ROBUST`: "Uses acceleration structures that allow for robust traversal, and avoids optimizations that reduce arithmetic accuracy", typically to avoid rays passing through edges of neighbouring primitives — [Embree README](https://raw.githubusercontent.com/RenderKit/embree/master/README.md)
- Argument filter functions require the scene flag `RTC_SCENE_FLAG_FILTER_FUNCTION_IN_ARGUMENTS`, are invoked for geometries enabled via `rtcSetGeometryEnableFilterFunctionFromArguments` or for all with `RTC_RAY_QUERY_FLAG_INVOKE_ARGUMENT_FILTER`, and are meant to change query semantics (accumulate opacity, count surfaces, collect all hits) — [Embree README](https://raw.githubusercontent.com/RenderKit/embree/master/README.md)
- "To reject a hit, the filter callback function just has to write `0` to the integer valid mask of the corresponding ray."; rejecting every hit makes traversal continue — [Embree README](https://raw.githubusercontent.com/RenderKit/embree/master/README.md)
- Duplicate callbacks for the same primitive are possible with high build quality and for hits exactly on an edge; de-duplicate by geomID/primID — [Embree README](https://raw.githubusercontent.com/RenderKit/embree/master/README.md)
- Embree ships a `next_hit` tutorial with a single-pass all-hits mode, a multi-pass fixed next-hits mode (default) and a multi-pass optimal mode, plus a `--verify` option (snippet only) — [Embree next_hit source, Debian](https://sources.debian.org/src/embree/4.3.3%2Bdfsg-1/tutorials/next_hit/next_hit.cpp)
- Curves: flat, round and normal-oriented, with linear, Bézier, B-spline, Hermite and Catmull-Rom bases; flat curves have a self-intersection avoidance factor (default 2.0) — [Embree README](https://raw.githubusercontent.com/RenderKit/embree/master/README.md)
- Build quality: MEDIUM is the default; HIGH builds better structures for final-frame rendering at slower commit — [Embree README](https://raw.githubusercontent.com/RenderKit/embree/master/README.md)
- GPU: Embree's SYCL path supports only Intel Xe HPC/HPG GPUs, requires callbacks to be passed via `RTCIntersectArguments`, and lacks subdivision surfaces — [Embree README](https://raw.githubusercontent.com/RenderKit/embree/master/README.md)
- Multi-hit traversal literature: Gribble, Naveros, Kerzner, "Multi-Hit Ray Traversal" (JCGT 2014); Amstutz & Gribble (JCGT 2015) define multi-hit as returning the N closest intersections in ray order using existing first-hit/any-hit kernels (snippet only) — [Amstutz & Gribble 2015 PDF](https://www.sci.utah.edu/~wald/Publications/2015/multihit/mh.pdf)
- "Node Culling Multi-Hit BVH Traversal" (EGSR 2016 E&I) — [Eurographics DL](https://diglib.eg.org/handle/10.2312/sre20161213)
- A 2026 arXiv paper titled "Ordered Front-to-back Any-Hit Traversal in RTX" exists (title only) — [arXiv 2605.16697](https://arxiv.org/pdf/2605.16697)
- Woop, Benthin, Wald, "Watertight Ray/Triangle Intersection" (JCGT 2(1), 2013): watertight at edges and vertices of adjoining triangles at the performance of non-watertight tests; Blender Cycles adopted it to address missed-triangle reports (snippet only) — [JCGT paper](https://jcgt.org/published/0002/01/05/paper.pdf)

### Inferences
- **Recommended CPU setup:** Embree 4, robust scene flag, argument filter collecting hits into a small per-ray buffer with (geomID, primID) de-duplication, then sort by distance. Use the single-pass all-hits pattern for Modes A/B (hit counts are small) and ordinary closest-hit queries for the Mode C path tracing.
- **Workload size:** Modes A/B need on the order of one to a few rays per visibility interval, so even dense scenes are far below a path tracer's per-frame ray budget. Mode C's G-buffer is one specular path per image sample plus bisection and Newton rays, comparable to a low-sample-count render. No benchmark was run; this is an order-of-magnitude expectation.
- **Interactive mode:** a rasterized ID/depth pass (the item-buffer route to QI noted in Q6) is the natural fast path for Mode A; planar mirrors can reuse it with a virtual camera.
- [BACKGROUND, unverified] OptiX, DXR/Vulkan RT, Metal and HIPRT expose any-hit programs that can ignore hits to visit all intersections, but without ordering guarantees, so per-ray sorting or iterative next-hit is needed. madmann91/bvh and tinybvh are lightweight header-only BVH libraries that leave multi-hit logic to the caller. Embree's own traversal incorporates the watertight test in robust mode.
- Hydra side [SPECULATIVE DESIGN]: Mode B and C need opacity/transmission evaluated at arbitrary hits, so the delegate needs a small material evaluator for the supported networks (constants plus texture lookups at the hit UV), not a full shading system.

### Gaps
- OptiX, HIPRT, Metal, madmann91/bvh and tinybvh documentation was not consulted; all statements about them are background knowledge.
- No throughput numbers for Embree all-hits queries were obtained; performance claims above are estimates.
- The portion of the Embree README covering `rtcOccluded` semantics and ray interval handling was beyond what was read.
- The 2026 RTX any-hit ordering paper was not opened.
