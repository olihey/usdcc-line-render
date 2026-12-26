# Object-space line extraction and line visibility for a vector line-drawing renderer (state: Dec 2026)

Reading notes for the report writer:

- "Tutorial" below always means Bénard & Hertzmann, *Line Drawings from 3D Models: A Tutorial*, Foundations and Trends in Computer Graphics and Vision 11(1-2), 2019, arXiv 1810.01175. It was read in full through the ar5iv HTML mirror. Older papers (Appel 1967, Markosian 1997, Northrup & Markosian 2000, Kalnins 2003, etc.) are cited *as reported by the Tutorial*; I did not open those papers themselves.
- Blender Line Art and Freestyle statements marked "(source)" come from reading the current `main` branch source files directly, not from documentation. Blender's developer wiki and manual returned HTTP 403 to my fetches, so only search-result snippets were available for those.
- Anything I could not back with a fetched source is listed under **Gaps**, labelled "background knowledge, unverified this session" where I still think the writer should know about it.

---

## 1. What feature line types exist, how is each detected on a mesh, and which are view-dependent?

### Takeaway
Lines split into view-independent "intrinsic" edges (boundary, crease, material/ID border, user-marked, surface-surface intersection) that can be precomputed per mesh, and view-dependent curves (occluding contour, suggestive contour, apparent ridge, light/shadow lines) that must be re-extracted per camera. The occluding contour is the only one whose *detection* interacts with visibility; every type needs per-view *visibility*.

### Cited Findings

**Occluding contour / silhouette (view-dependent)**
- Occluding contours ("contour generators") are "surface curves that separate visible parts from invisible parts"; the apparent contour is their visible 2D projection. "Silhouette" strictly means only the subset separating object from background, though pre-2003 literature used it loosely for all contours. — [Tutorial §1.1](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Mesh contour: an edge shared by a front-facing and a back-facing face; a face is front-facing if (c−p)·n > 0 (perspective) or v·n < 0 (orthographic). Assumes orientable manifold meshes in generic position. — [Tutorial Ch. 3](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Brute-force detection tests every edge's two face normals against the view direction. Contour length grows roughly as n√n (Glisse 2006) or n^0.8 empirically (McGuire 2004), so contours are sparse relative to edge count. — [Tutorial Ch. 3](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Interpolated (smooth) contour, Hertzmann & Zorin 2000: compute g(p) = (p−c)·n at vertices using area-weighted vertex normals, interpolate linearly over each face, and take the zero crossing inside faces. No bifurcations are possible by construction, but about half of the resulting curve lies on mesh back-faces, which causes visibility errors. — [Tutorial Ch. 6](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Smooth-surface definition (Marr 1977): zero set of g(u) = (p(u)−c)·n(u). A contour can only be visible where radial curvature κ_r > 0; κ_r = 0 marks a curtain fold, which projects to a cusp. — [Tutorial Ch. 7](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Only convex contour edges can be visible; a contour on a concave edge is never visible on an orientable mesh where back-faces are never visible (Theorem B.0.1). This removes the need for any ray test on concave contour edges. — [Tutorial §4 and Appendix B](https://ar5iv.labs.arxiv.org/html/1810.01175)

**Boundary / border edges (view-independent detection)**
- Boundaries of open surfaces; usually drawn when visible. — [Tutorial §1.1](https://ar5iv.labs.arxiv.org/html/1810.01175)

**Crease edges (view-independent detection)**
- Sharp creases are an intrinsic-property curve type (Saito & Takahashi 1990). — [Tutorial Ch. 1](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Blender Line Art (source) flags a crease when `dot(n1, n2) < crease_threshold` for the two adjacent triangle normals, and by default skips the test when neither adjacent face is marked sharp and auto-smooth is off, unless a "force crease" option is set. — [lineart_cpu.cc](https://github.com/blender/blender/blob/main/source/blender/modifiers/intern/lineart/lineart_cpu.cc)
- Freestyle's crease selection shows only edges whose adjacent faces form an angle sharper than the view map's Crease Angle. — [Blender manual, Freestyle line set](https://docs.blender.org/manual/en/2.82/render/freestyle/parameter_editor/line_set.html)

**Material boundaries (view-independent detection)**
- Blender Line Art (source) flags a material edge when the two adjacent faces have different material indices. Separately, if exactly one of the two materials has occlusion weight 0 (does not occlude), the edge is promoted to a *contour*, because the non-occluding side behaves like empty space. — [lineart_cpu.cc](https://github.com/blender/blender/blob/main/source/blender/modifiers/intern/lineart/lineart_cpu.cc)

**Surface-surface intersection lines (view-independent geometry, but scene-dependent)**
- Arise where separate surface sections interpenetrate, common in animation models; detectable with standard triangle-triangle intersection. The Tutorial does not analyse them further. — [Tutorial §1.1](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Blender Line Art (source) computes triangle-triangle intersection segments inside the leaves of its image-space tile hierarchy (`lineart_triangle_intersect_in_bounding_area`), i.e. only triangle pairs that overlap in screen space are tested. — [lineart_cpu.cc](https://github.com/blender/blender/blob/main/source/blender/modifiers/intern/lineart/lineart_cpu.cc)

**Suggestive contours, apparent ridges, and relatives (view-dependent)**
- Suggestive contours (DeCarlo et al. 2003, 2004), apparent ridges (Judd et al. 2007), abstracted-shading lines (Lee et al. 2007), Laplacian lines (Zhang et al. 2009), DoG lines (Zhang et al. 2012/2014) and principal highlights (DeCarlo & Rusinkiewicz 2007) are grouped as view-dependent, perceptually motivated generalisations of contours. — [Tutorial Ch. 1](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Freestyle exposes a suggestive-contour-like type: lines "which would form the Silhouette of the mesh if the view point was shifted", controlled by the view-map settings Kr Derivative Epsilon and Sphere Radius. — [Blender manual, Freestyle line set](https://docs.blender.org/manual/en/2.82/render/freestyle/parameter_editor/line_set.html)

**Ridges, valleys, demarcating curves (view-independent)**
- Ridges and valleys are curvature extrema and "do not typically correspond to artist-drawn curves"; demarcating curves (Kolomenkin et al. 2008) are a variant. — [Tutorial Ch. 1](https://ar5iv.labs.arxiv.org/html/1810.01175)

**Shading / light lines (view- and/or light-dependent)**
- Shading-change curves (Xie et al. 2007) are listed as an intrinsic-property type; the shading reading of a contour as n·v ≈ 0 motivates suggestive contours and isophote-based thickness (Goodwin et al. 2007). — [Tutorial Ch. 1 and Ch. 7](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Blender Line Art ships a dedicated shadow module (`lineart_shadow.cc`) and runs shadow generation as the first pipeline step, then projects shadow edges and cuts them into intersection lines. — [Blender source directory](https://github.com/blender/blender/tree/main/source/blender/modifiers/intern/lineart), [lineart_cpu.cc](https://github.com/blender/blender/blob/main/source/blender/modifiers/intern/lineart/lineart_cpu.cc)
- Blender Line Art supports a second "contour" computed from a secondary camera or view vector (`CONTOUR_SECONDARY`), which is the mechanism behind light-direction contours. — [lineart_cpu.cc](https://github.com/blender/blender/blob/main/source/blender/modifiers/intern/lineart/lineart_cpu.cc)

**Classification used by a practical drafting tool**
- The open-source Rhino plug-in HL (Nov 2026) classifies each output line as outline, ground contact, drop edge, step, crease, or seam, and sets line weight from class plus distance. — [McNeel forum post](https://discourse.mcneel.com/t/hl-a-free-open-source-make2d-alternative-for-rhino-8-mac-and-windows/224337)

### Inferences
- View-independent types (boundary, crease, material, mesh/prim ID, UV seam, user-marked) can be cached per Hydra rprim and invalidated only on topology/normal/primvar dirtiness; only contours and light-dependent lines need per-camera extraction. This split is what makes an interactive mode feasible.
- "Drop edge" vs "step" vs "outline" in HL is a classification by *depth relationship of the two sides in image space*, not by mesh property. That is useful for technical and LEGO-style looks (heavier outer silhouette, lighter interior contours) and falls out naturally if the renderer records what lies on the far side of each visible contour.
- Material-boundary-to-contour promotion in Line Art is directly relevant to the planned transparency modes: an edge between an occluding and a non-occluding material has to behave as a contour for visibility bookkeeping.

### Gaps
- No fetched source covered detection formulas for suggestive contours (zeros of radial curvature with positive derivative), apparent ridges (view-dependent curvature maxima) or demarcating curves in detail. The Tutorial names them but treats them briefly. Background knowledge, unverified this session: all three need per-vertex curvature tensors (and curvature derivatives for suggestive contours and ridges), are noise-sensitive on coarse or CAD-tessellated meshes, and the reference implementation is Rusinkiewicz/DeCarlo's `rtsc` on `trimesh2` (I believe GPL, not checked).
- UV-seam / texture-island boundaries and object/prim-ID boundaries: no source found that treats them as their own line type in an object-space renderer. Background knowledge, unverified: they are trivial per-edge tests (differing face-varying UV indices across an edge; differing prim/instance IDs across an image-space adjacency) and commercial tools such as Pencil+ 4 Line expose them. Object-ID boundaries between *separate* meshes are not edges of either mesh; they appear as contours of the nearer object or as intersection lines.
- User-marked edges: Blender Line Art's "edge mark" and Freestyle edge marks exist per the manual pages returned by search, but I could not fetch the manual text. How to store forced edges in USD (the coordinator's open question) was outside this brief and I found nothing on it here.
- The Blender manual's full edge-type list for Line Art (contour, silhouette, crease, intersection, material, edge mark, loose, light contour, cast shadow) is background knowledge; only contour, secondary contour, crease, material, intersection and shadow were confirmed from source.

---

## 2. State of the art for robust contour extraction on smooth / subdivision surfaces

### Takeaway
Extracting contours from a tessellation of a smooth surface is the central unsolved-in-general problem: the tessellation's contours have the wrong topology, and smooth (interpolated) contours are inconsistent with the tessellation's visibility. ConTesse (2023) gives the first validity theory and a slow proof of concept; Algebraic Smooth Occluding Contours (2023) is the practical state of the art at roughly 0.4–0.5 s per view, but its reference code is under a non-commercial Adobe licence.

### Cited Findings

**Why it is hard**
- Converting a smooth surface to a mesh and extracting mesh contours yields extra bifurcations and flicker; the authors argue heuristics cannot give perfect topology because information is lost in the conversion. — [Tutorial Ch. 6](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Interpolated contours fix the bifurcations but about half the curve lies on back-faces of the mesh, so ray tests against that mesh give wrong visibility. Heuristic repairs: Hertzmann & Zorin 2000 vote over several ray tests per chain; Grabli et al. 2010 (Freestyle) ignore occluders adjacent to the contour's face. The Tutorial states these are not robust in every configuration. — [Tutorial Ch. 6](https://ar5iv.labs.arxiv.org/html/1810.01175)
- "Halo region" (Bénard et al. 2014): the mesh silhouette lies outside the smooth contour, so mesh faces can occlude curves they should not. — [Tutorial Ch. 6](https://ar5iv.labs.arxiv.org/html/1810.01175)
- The Tutorial's conclusion: a single wrong visibility test "at a seemingly-insignificant little triangle can cause enormous visibility errors", and no provably correct, foolproof system for smooth contours existed as of 2019. — [Tutorial Ch. 10](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Hertzmann's 2023 framing: every smooth-contour algorithm discretises the contour into polylines, and the polylines often form invalid shapes (e.g. figure-8s) that no consistently oriented mesh could produce, so they have no meaningful visibility. — [Hertzmann blog, 2023](https://aaronhertzmann.com/2023/07/31/occluding-contours-part-2.html)

**Bénard, Hertzmann, Kass 2014 — "Computing Smooth Surface Contours with Accurate Topology" (ACM TOG)**
- Contour-consistent tessellation: produces a mesh whose mesh contours are topologically equivalent to the smooth contours; cusps are located by recursively bisecting triangles where both g and κ_r change sign. The Tutorial calls it complex and slow. — [Tutorial Ch. 7](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Measured against ConTesse: 120–170 s per view with 2.3–14 residual inconsistent faces on Bunny / Angela / Walking Man; not guaranteed to find a valid mesh. — [ConTesse paper](https://arxiv.org/abs/2111.06006)

**Liu, Bénard, Hertzmann, Hoshyari 2023 — "ConTesse" (ACM TOG, DOI 10.1145/3544778)**
- Defines validity: a sampled contour is valid when each region it bounds is "weakly self-overlapping with holes" (WSOH) and entirely front- or back-facing. Theorems 1 and 2 show a consistent front/back triangulation exists if and only if this holds, giving necessary and sufficient conditions. — [ConTesse paper](https://arxiv.org/abs/2111.06006)
- Pipeline: subdivide the base mesh and root-find contour vertices and cusps; check WSO (Weber & Zorin) and apply five heuristic twist-removal cases, subdividing further on failure; cut regions to disks; WSO-triangulate in 2D; lift with constrained Delaunay triangulation; stitch. Visibility is then ordinary mesh-contour ray testing on the output mesh. — [ConTesse paper](https://arxiv.org/abs/2111.06006)
- Results: 0 inconsistent faces at 12–28 s per view on the three comparison models (6–13× faster than Bénard 2014), single-threaded on a MacBook Pro. All 1,580 model/view test cases succeeded within four subdivision levels, most under two minutes. A genus-131 stress model succeeded on 21 of 26 views at about 62 minutes per view. — [ConTesse paper](https://arxiv.org/abs/2111.06006)
- Limitations: heuristics tuned on the test set; self-intersections not handled; no guarantee on how to sample to reach WSOH; output mesh quality uncontrolled. — [ConTesse paper](https://arxiv.org/abs/2111.06006)
- Code: `squidrice21/ConTesse`, Apache-2.0, last pushed July 2023. — [GitHub](https://github.com/squidrice21/ConTesse)
- Hertzmann calls it a theoretical contribution with a proof-of-concept algorithm, "not yet practical or efficient". — [Hertzmann blog, 2023](https://aaronhertzmann.com/2023/07/31/occluding-contours-part-2.html)

**Capouellez, Dai, Hertzmann, Zorin 2023 — "Algebraic Smooth Occluding Contours" (SIGGRAPH 2023)**
- Approximates the input triangle mesh with a C1 piecewise-quadratic surface (Powell-Sabin, 12 quadratic sub-patches per triangle). The mesh is projectively transformed first, so orthographic formulas apply; the contour condition is then quadratic in the parameter domain and contours are conics with closed-form rational parameterisations (quartic rational curves in the image). — [Algebraic contours paper](https://arxiv.org/abs/2306.01973)
- Needs a conformal UV parameterisation with cone vertices and a thin-plate fit; the system matrix is Cholesky-factored once and each view needs only a back-substitution. — [Algebraic contours paper](https://arxiv.org/abs/2306.01973)
- Visibility: QI with one ray test per segment between singularities. Interior cusps come from a two-quadratic system reduced to a cubic; image-space intersections via Bézier clipping; ray tests are ray-vs-quadratic-patch with bounding boxes and a spatial grid. QI is not propagated through cone points or patch-boundary cusps. — [Algebraic contours paper](https://arxiv.org/abs/2306.01973)
- Performance: 0.4 s per view after 4.4 s preprocessing (Fertility) and 0.5 s per view after 3 s (Killeroo), versus ConTesse's 16 s and 33 s for mesh generation alone; serial, unoptimised code; one "car" model needed over a million ray-patch tests per frame. The authors flag the comparison as imperfect (different machines, different stages timed). — [Algebraic contours paper](https://arxiv.org/abs/2306.01973)
- Limitations: assumes general-position view, no self-intersections, manifold input cleaned by boolean union and short-edge removal; sharp features and non-manifold surfaces are listed as unimplemented extensions. — [Algebraic contours paper](https://arxiv.org/abs/2306.01973)
- Hertzmann recommends it as the state of the art for efficient smooth contours from a triangle mesh, and suggests triangulating a subdivision surface and running this method on the result. — [Hertzmann blog, 2023](https://aaronhertzmann.com/2023/07/31/occluding-contours-part-2.html)
- Code: `geometryprocessing/algebraic-contours` is under the **Adobe Research License**, whose grant is limited to non-commercial research use. A community Python port `mk39-png/py-algebraic-contours` is labelled MIT and a Blender add-on `mk39-png/Ranato` is GPL-3.0 (both active in 2026). — [algebraic-contours LICENSE](https://github.com/geometryprocessing/algebraic-contours/blob/main/LICENSE.md), [py-algebraic-contours](https://github.com/mk39-png/py-algebraic-contours), [Ranato](https://github.com/mk39-png/Ranato)

**Newer work (2024–2026)**
- Tsiapkolis & Bénard, "Patch Decomposition for Efficient Mesh Contours Extraction", Computer Graphics Forum 43(4), July 2024 (EGSR 2024 issue), DOI 10.1111/cgf.15154. I confirmed title, authors and date through Crossref only. — [Crossref record](https://api.crossref.org/works/10.1111/cgf.15154), [EG digital library PDF](https://diglib.eg.org/bitstream/handle/10.1111/cgf15154/v43i4_10_cgf15154.pdf)

**Alternatives that guarantee consistency but not accuracy**
- Planar-map methods (Winkenbach & Salesin 1994/1996; Stroila et al. 2008; Eisemann et al. 2008) give consistent visibility but not accurate contours, and may add extra geometry. Karsch & Hart 2011 (snaxels) is topologically robust but hard to initialise and does not compute visibility from a single consistent representation. — [Tutorial Ch. 6](https://ar5iv.labs.arxiv.org/html/1810.01175), [ConTesse paper](https://arxiv.org/abs/2111.06006), [Hertzmann blog, 2023](https://aaronhertzmann.com/2023/07/31/occluding-contours-part-2.html)

### Inferences
- For this delegate the pragmatic baseline is **mesh contours on the refined mesh**, with visibility computed against that same mesh. That is self-consistent by construction (the mesh is the surface), which is what the Tutorial and ConTesse identify as the property that matters; the cost is jagged, bifurcating contours on coarse tessellations. Refining with OpenSubdiv until contour jaggedness is sub-pixel, then cleaning up short chains, is the route Freestyle and Line Art effectively take.
- Interpolated contours are tempting for the manga/anime look (smooth lines on low-poly characters) but should be treated as an opt-in mode with voting-based visibility, since both the Tutorial and ConTesse document that they are not consistent.
- The algebraic method is the only published approach combining smooth contours, consistent QI and sub-second timing, but the reference code cannot be reused in a permissively licensed or commercial-friendly project. A clean-room implementation from the paper would be needed; the MIT label on the Python port of Adobe-licensed code is legally questionable and should not be relied on without checking provenance.
- None of the 2014–2023 smooth-contour methods handle creases, boundaries, non-manifold input or self-intersection, all of which are routine in USD production assets. That limits them to "hero" character meshes even if implemented.

### Gaps
- I could not read the Tsiapkolis & Bénard 2024 paper (403 from the EG library). Background knowledge, unverified: it is a preprocessing-based acceleration for mesh contour extraction on animated meshes, not a new correctness result.
- Searches for 2025–2026 work on robust occluding-contour visibility returned nothing beyond the 2023 papers. I cannot say whether that is true absence or search-engine coverage; treat "nothing newer than 2023–2024 on correctness" as likely but unconfirmed. Part 3 of Hertzmann's blog series (open problems) was not read.
- No source quantified how much subdivision is needed before mesh-contour artifacts become invisible at a given resolution.

---

## 3. How is visibility computed for vector lines, and how do Freestyle, Line Art, OpenCascade and Rhino do it?

### Takeaway
Three families exist: (a) point sampling by ray casting, optionally reduced by QI propagation between singularities; (b) analytic edge-versus-triangle interval clipping in image space (Blender Line Art, OpenCascade PolyAlgo); (c) buffer-based hybrids (item/ID buffer, depth test, segment atlas). Family (b) gives exact per-segment occluder counts without propagation and is the most robust published production design for polygon meshes; family (a) with propagation is cheaper but one bad test corrupts a whole chain.

### Cited Findings

**Ray casting and Appel's Quantitative Invisibility**
- A point on an edge is visible if the segment to the camera hits no other surface; accelerate with grids or BVHs. Brute-force hidden-line removal dates to Roberts 1963 and Weiss 1966. — [Tutorial §4](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Visibility along a curve can only change at singularities: image-space intersections (T-junctions), on-surface intersections such as contour meeting boundary (Y-junctions), curtain folds/cusps (a convex contour edge meeting a concave one), and bifurcations (more than two contour edges at a vertex). — [Tutorial §4](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Reference algorithm (§4.6): detect and project edges; mark concave contours and back-face-only curves invisible; insert curtain-fold singularities; detect on-surface intersections; compute image-space intersections with a Bentley-Ottmann sweep in O(n log n); ray-test one point per remaining edge and propagate through non-singular shared endpoints. — [Tutorial §4.6](https://ar5iv.labs.arxiv.org/html/1810.01175)
- QI (Appel 1967; Markosian et al. 1997) is the number of surfaces between a point and the camera. With propagation, at most one ray test is needed per connected component, and known lower bounds can resolve some components with none. — [Tutorial §4.7](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Robustness measures: ignore tests near a threshold, vote across several ray tests on a chain, and use constraint violations (e.g. a concave contour found visible) as error signals. — [Tutorial §4.7](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Non-orientable surfaces: front/back is undefined, back-faces cannot be assumed invisible, and contour tests must use locally consistent normal pairs per edge. — [Tutorial §4.9](https://ar5iv.labs.arxiv.org/html/1810.01175)

**Planar maps / 2D arrangements**
- A planar map can replace the view graph and lets stylisation reason about the regions curves enclose; it also keeps fills and simplified strokes consistent (Winkenbach & Salesin 1994/1996; Eisemann et al. 2008). Eisemann et al. build an approximate planar map from the view graph plus hardware buffers; their hybrid with back-projection is prone to plane-triangle numerical issues. — [Tutorial Ch. 5, 6, 9](https://ar5iv.labs.arxiv.org/html/1810.01175)
- If only visible faces are inserted in the planar map, occluded contours are discarded, so a pure planar map does not give hidden-line layers. — [Tutorial (via search excerpt)](https://ar5iv.labs.arxiv.org/html/1810.01175)

**Buffer-based and GPU hybrids**

| Method | Idea | Trade-off as reported |
|---|---|---|
| Depth-buffer test (Isenberg et al. 2002; "spine test", Cole & Finkelstein 2010) | Compare line depth to depth buffer, with a neighbourhood or higher-resolution depth | Pixel-level aliasing and depth fighting; hard to stylise |
| Item / ID buffer (Northrup & Markosian 2000; Kaplan 2007; Cole & Finkelstein 2008) | Draw each line with a unique ID, read back which IDs survive | Cannot anti-alias; partial-visibility variant costs about 12–16× memory |
| Segment atlas (Cole & Finkelstein 2010) | Store visibility samples per segment, resolution-independent | Up to 4× slower than plain OpenGL lines on small models, at most 2× on complex ones |

— [Tutorial Ch. 5](https://ar5iv.labs.arxiv.org/html/1810.01175)

**Blender Freestyle (view map; GPL-2.0-or-later)**
- Pipeline (source): feature-edge detection on a winged-edge structure, then `ComputeIntersections` with a sweep line for image-space intersections, then `ComputeEdgesVisibility`. — [ViewMapBuilder.cpp](https://github.com/blender/blender/blob/main/source/blender/freestyle/intern/view_map/ViewMapBuilder.cpp)
- Visibility (source) is ray casting through a grid from a sample on each feature edge toward the viewpoint, incrementing `qi` per occluding face. Occluders are explicitly rejected for "face adjacency", "face concurrency" (sharing a vertex with the edge's face) and "target coincidence", which is the Grabli heuristic in code. — [ViewMapBuilder.cpp](https://github.com/blender/blender/blob/main/source/blender/freestyle/intern/view_map/ViewMapBuilder.cpp)
- One QI is assigned per ViewEdge (chain between singularities) by sampling its FEdges and voting. Variants: "detailed" takes the most frequent QI; "cumulative" takes "the lowest x such that the majority of FEdges have QI <= x"; "fast" samples fewer; "very fast" tests a single FEdge. Edges outside the culling region get QI 255. The set of occluding shapes is stored per ViewEdge, kept only if seen in at least half the samples. — [ViewMapBuilder.cpp](https://github.com/blender/blender/blob/main/source/blender/freestyle/intern/view_map/ViewMapBuilder.cpp)
- Culling uses a view "proscenium" plus a separately grown "occluder proscenium" so off-screen occluders are not inserted in the grid; the algorithm enum includes traditional/cumulative and culled/adaptive variants. — [ViewMapBuilder.cpp](https://github.com/blender/blender/blob/main/source/blender/freestyle/intern/view_map/ViewMapBuilder.cpp), [Blender commit adding grid visibility](https://projects.blender.org/archive/blender-archive/commit/4569f9ae4e6cf60beadd082128629763bbae7462.patch)
- The user-facing selector is a QI range: "Min/max number of occluding surfaces for a line to be rendered." — [Blender manual, Freestyle line set](https://docs.blender.org/manual/en/2.82/render/freestyle/parameter_editor/line_set.html)
- Culling to the image border "reduces render times but increases continuity problems when geometry is moved out of and into camera view." — [Blender manual, Freestyle line set](https://docs.blender.org/manual/en/2.82/render/freestyle/parameter_editor/line_set.html)

**Blender Line Art (Grease Pencil modifier, successor of LANPR; GPL-2.0-or-later)**
- Pipeline order (source): optional shadow pass; compute view vector; load geometry and detect feature lines; build initial 2D bounding areas; clip triangles against near then far plane; perspective division; discard out-of-frame edges; insert triangles into the tile hierarchy and find intersections in its leaves; re-link tiles; occlusion; link lines; chain. — [lineart_cpu.cc](https://github.com/blender/blender/blob/main/source/blender/modifiers/intern/lineart/lineart_cpu.cc)
- Acceleration is an adaptive image-space tile tree ("bounding areas", described in the source as "a lot like BVH in 3D"), with a triangle-count limit per tile before splitting and a recursion cap, because with an orthographic camera at a straight angle many triangles line up and cannot be separated. — [lineart_cpu.cc](https://github.com/blender/blender/blob/main/source/blender/modifiers/intern/lineart/lineart_cpu.cc), [Blender commit list](https://lists.blender.org/pipermail/bf-blender-cvs/2021-June/159307.html)
- Occlusion (source): for each edge, march through the tiles its 2D projection crosses and, for each triangle linked to those tiles, call `lineart_triangle_edge_image_space_occlusion`, "the main function to calculate the occlusion status between 1(one) triangle and 1(one) line"; it returns the occluded parametric interval along the edge, and the edge is then cut at those two values. Triangles from which an intersection line directly originates are skipped. Work is distributed over worker threads. — [lineart_cpu.cc](https://github.com/blender/blender/blob/main/source/blender/modifiers/intern/lineart/lineart_cpu.cc)
- The author's own TODO in that function: it "uses a convoluted method that needs to be redesigned"; the segment-segment and point-triangle predicates are separate calls that "would potentially return results that doesn't agree", and an "edge aligned" fix addresses most precision issues "especially in orthographic camera mode". — [lineart_cpu.cc](https://github.com/blender/blender/blob/main/source/blender/modifiers/intern/lineart/lineart_cpu.cc)
- Known issues and plans: the 2D structure "couldn't utilize machine's full capacity", with much duplicated iteration; triangle intersection was hard to thread; a rewrite on Embree was proposed. A BVH-based intersection test was benchmarked "a little bit faster" than the legacy one, and threading intersection gave about 50% speed-up in that stage. — [Line Art improvement list T87739](https://developer.blender.org/T87739), [Yiming Wu dev log](https://wiki.blender.org/wiki/User:Yiming/LineArt_Modifier_Continued)
- Without the cache option each Line Art modifier reruns the whole occlusion calculation. — [Blender manual, Line Art](https://docs.blender.org/manual/en/dev/grease_pencil/modifiers/generate/line_art.html)
- A 3.0 fix series improved numerical accuracy in intersection tests and discards short "zig-zag" chains before linking so they do not flicker. — [Blender commit rB51b8e34f](https://developer.blender.org/rB51b8e34fb7a5c2c17b2803d006ab2df1824c59c0)

**OpenCascade HLR (LGPL-2.1 with exception)**
- `HLRBRep_Algo` works on the exact B-rep shape and gives an exact result; `HLRBRep_PolyAlgo` works on a polyhedral simplification, is faster, and outputs polygonal segments. — [OCCT reference manual](https://dev.opencascade.org/doc/refman/html/class_h_l_r_b_rep___poly_algo.html)
- PolyAlgo requires a pre-triangulated shape and works by comparing each edge with each triangle and computing the visible and hidden parts of each edge. "Superimposed lines are not eliminated by this algorithm." — [OCCT reference manual](https://dev.opencascade.org/doc/refman/html/class_h_l_r_b_rep___poly_algo.html)
- Licence: LGPL-2.1. — [OCCT GitHub](https://github.com/Open-Cascade-SAS/OCCT)

**Rhino Make2D**
- The engine is RhinoCommon's `HiddenLineDrawing`, which outputs curves from edges, silhouettes and cutting-plane intersections; it is CPU-computed and proprietary. — [RhinoCommon API](https://developer.rhino3d.com/api/rhinocommon/rhino.geometry.hiddenlinedrawing), [McNeel forum](https://discourse.mcneel.com/t/make2d-in-rhinocommon/45113)
- User-reported failure modes span a decade: missing visible lines, visible lines classified hidden, wrong segment visibility, mesh edges hidden wrongly after mesh support was added. — [McNeel forum: missing lines](https://discourse.mcneel.com/t/make-2d-leaving-gaps-missing-lines/3360), [McNeel forum: visible treated as hidden](https://discourse.mcneel.com/t/rhino-6-make2d-visible-lines-treated-as-hidden-lines/74959), [McNeel forum: mesh edges](https://discourse.mcneel.com/t/v6-make2d-of-mesh-hides-visible-edges/10217)
- HL (MIT, Nov 2026) takes exact curves from `HiddenLineDrawing`, then re-verifies visibility itself by rasterising the meshes into a nearest-triangle buffer at 4 pixels per printed point and testing each line every 0.25 pt; its author reports Make2D doubles lines where surfaces meet and omits ground-contact lines. — [McNeel forum post](https://discourse.mcneel.com/t/hl-a-free-open-source-make2d-alternative-for-rhino-8-mac-and-windows/224337), [HL GitHub](https://github.com/kenny-t-vo/hidden-lines)

**Libraries**
- Embree (ray tracing kernels): Apache-2.0. — [Embree GitHub](https://github.com/RenderKit/embree)

### Inferences
- **Accuracy/performance ranking for polygon meshes, final-frame mode:** analytic edge-vs-triangle clipping (Line Art / OCCT PolyAlgo style) is the most direct route to correct, sub-pixel-exact segment endpoints *and* exact occluder counts, at a cost proportional to (edges × overlapping triangles) mitigated by a 2D tile tree or BVH. Ray-sample-plus-vote (Freestyle) is simpler and cheaper but assigns a single QI to a whole chain, so it cannot represent a chain that is partly occluded between singularities it failed to detect. QI propagation is the cheapest but most fragile.
- A design that combines the two is plausible and matches the Tutorial's advice: split all curves at exact 2D intersections and cusps (so visibility is constant per piece in exact arithmetic), then evaluate each piece with *several* BVH rays and vote, rather than propagating. Embree makes the many-rays variant cheap and thread-friendly; this is what the Blender developers themselves proposed as the fix for Line Art's scaling.
- Line Art's own TODO shows the main hazard of the analytic approach: two floating-point predicates disagreeing on a degenerate configuration (edge leaving a triangle's own vertex, collinear overlaps, orthographic axis-aligned views). CAD and LEGO-style models are full of exactly these coplanar, axis-aligned cases, so robust predicates (exact or filtered arithmetic) and explicit adjacency exclusion are worth the cost for this project.
- OCCT's note that superimposed lines are not eliminated, and HL's complaint about doubled lines in Make2D, confirm that overlap removal is a separate post-pass in existing tools. The coordinator's "cut the lower-priority line where two overlap" requirement therefore needs its own 2D collinear-overlap stage; nothing surveyed provides it for free.
- For interactive mode, an ID/depth-buffer visibility test (HL-style, or segment-atlas style) is the realistic choice; it trades anti-aliased exactness for speed and loses hidden-line depth beyond "visible/hidden" unless depth peeling is added.

### Gaps
- Internal algorithm of `HLRBRep_Algo` (exact) and of Rhino's `HiddenLineDrawing`: no public description found; only the class-level documentation and forum reports.
- CGAL 2D Arrangements licence: the GitHub API reports the repository licence as mixed ("NOASSERTION"). Background knowledge, unverified this session: `Arrangement_on_surface_2` is GPL-3.0-or-later with a commercial alternative, which would be incompatible with a permissive licence for the delegate unless isolated or a commercial licence is bought.
- No benchmark comparing Freestyle, Line Art, OCCT and Embree-based ray casting on common scenes was found, other than the StrokeGen author's claim (section 6).
- Whether the proposed Embree rewrite of Line Art ever shipped: not found. The current source still contains the bounding-area marching code, which suggests it did not replace the occlusion stage.

---

## 4. How do you get the hidden-line depth (QI) per segment for per-layer styling?

### Takeaway
Two workable ways: count occluders directly per segment (Line Art's interval accumulation, or Freestyle's ray count with voting), or ray-test once and propagate using fixed increments at singularities (+2 across an occluding contour, +1 across a boundary). Direct counting is the robust choice and extends naturally to weighted or material-aware "depth".

### Cited Findings
- QI of a point is the number of mesh faces intersecting the segment from the point to the camera, excluding the point's own face; QI = 0 means visible. — [Tutorial §4.7](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Propagation rules: at an image-space intersection where the near curve is a contour with QI q, the occluded part of the far curve gets q+2 (it passes behind a front and a back layer); if the near curve is a boundary the far curve gets q+1. At a contour ending on a boundary, the far boundary edge is q or q+1 by a local overlap test. At a curtain fold the far edge has QI ≥ q+1, and spiralling one-rings ("fusilli") can raise it further, requiring a local overlap count. — [Tutorial §4.7](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Hard constraints usable as checks: back-face points and concave contour edges must have QI > 0. — [Tutorial §4.7](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Algebraic contours uses the same scheme on rational curves: QI increases by 2 on the occluded side of an image-space intersection, with one ray test per segment. — [Algebraic contours paper](https://arxiv.org/abs/2306.01973)
- Blender Line Art (source) stores each edge as a list of segments, each with an integer `occlusion` and `material_mask_bits`. Every triangle that covers part of the edge cuts the list at the covered interval and does `seg->occlusion += mat_occlusion; seg->material_mask_bits |= material_mask_bits`. Adjacent segments with equal occlusion and mask are merged afterwards. — [lineart_cpu.cc](https://github.com/blender/blender/blob/main/source/blender/modifiers/intern/lineart/lineart_cpu.cc)
- `mat_occlusion` is a per-material weight defaulting to 1; a triangle with weight 0 and no mask bits is skipped entirely. So a material can count as zero, one or several occlusion levels, and can tag what it covers through mask bits without occluding. — [lineart_cpu.cc](https://github.com/blender/blender/blob/main/source/blender/modifiers/intern/lineart/lineart_cpu.cc)
- Line Art stops testing an edge as soon as its minimum occlusion exceeds the configured maximum level, "because no level more than set value is going to show up in the rendered result". — [lineart_cpu.cc](https://github.com/blender/blender/blob/main/source/blender/modifiers/intern/lineart/lineart_cpu.cc)
- Freestyle counts occluders along a ray per sample, votes per ViewEdge, and also records *which* shapes occlude the edge. Users select lines by a QI start/end range. — [ViewMapBuilder.cpp](https://github.com/blender/blender/blob/main/source/blender/freestyle/intern/view_map/ViewMapBuilder.cpp), [Blender manual, Freestyle line set](https://docs.blender.org/manual/en/2.82/render/freestyle/parameter_editor/line_set.html)
- ConTesse considered QI for its validity check but did not adopt it, noting QI would need generalising for holes and cusps. — [ConTesse paper](https://arxiv.org/abs/2111.06006)

### Inferences
- QI counts *surfaces*, not objects: a line behind one closed solid has QI 2 (front and back wall), behind an open sheet QI 1. For "CAD hidden line" styling users usually think in objects or in "visible / hidden", so the delegate should expose both the raw surface count and a derived layer index (for example, number of distinct occluding prims, or front-facing occluders only). Freestyle's per-edge occluder set is the precedent for the latter.
- Line Art's per-material occlusion weight plus mask bits is a ready-made model for the coordinator's mode 2 (opacity-based lines): replace the integer increment with accumulated opacity from the bound UsdPreviewSurface/MaterialX material, and carry a list of occluder material IDs per segment. The interval-cutting data structure is unchanged; only the accumulated payload differs.
- With a BVH, the equivalent of direct counting is an "all hits" ray query per sample (Embree supports collecting every intersection along a ray through an intersection filter; stated from background knowledge), followed by a vote per piece. This yields count, ordered occluder list and distances in one pass, which mode 2 and mode 3 both need.
- The early-out at a maximum occlusion level is an important performance control: "visible plus one hidden layer" is far cheaper than full depth counting in deep scenes.

### Gaps
- No source discussed QI for non-closed, non-manifold or double-sided geometry beyond the Tutorial's non-orientable section; how to count a zero-thickness double-sided card (1 or 2) is a design decision with no published convention found.
- No source addressed QI through refraction or reflection (the coordinator's mode 3). Background knowledge, unverified: Ogaki & Georgiev 2018 (Arnold toon shader, cited by the Tutorial under image-space/ray-stencil edge detection) is the closest production precedent for lines seen through reflective and refractive surfaces, and it is an image-space sampling method, not a vector one.

---

## 5. Chaining segments into strokes, splitting at intersections and T-junctions, and temporal coherence

### Takeaway
Chaining is a greedy walk over a view graph whose nodes are singularities, with rules for which chain continues through a junction; the hard part is cleanup of short, spurious chains. Temporal coherence for stylised strokes has no robust general solution: published methods are either heuristic or offline, and production tools mostly rely on stable geometry-attached parameterisation plus chain cleanup.

### Cited Findings

**View graph and chaining**
- The view graph stores, per segment, 2D/3D endpoints, curve type, source mesh element and visibility, with head/tail links to the next segment or to a singularity object recording its type and connected segments. Curves are drawn by starting at a visible segment and walking until an invisible one. — [Tutorial §4](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Chaining is greedy. At a T-junction the foreground chain continues through and the background chain stops. At a Y-junction silhouette chains continue and boundary chains stop. Freestyle (Grabli et al. 2010) lets users program chaining rules, and an edge may belong to several chains. — [Tutorial §9.1](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Image-space intersections are found with a sweep line (Bentley-Ottmann, O(n log n)); Freestyle does the same in `ComputeIntersections`. — [Tutorial §4.6](https://ar5iv.labs.arxiv.org/html/1810.01175), [ViewMapBuilder.cpp](https://github.com/blender/blender/blob/main/source/blender/freestyle/intern/view_map/ViewMapBuilder.cpp)
- Smoothing strokes independently can break T-junctions, so smoothing must be constrained or post-corrected. — [Tutorial §9.1](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Stroke geometry: rib vectors along the angle bisector scaled by half the thickness (Hsu & Lee 1994), with special handling where the curvature radius is below half the thickness (Asente 2010). — [Tutorial §9.2](https://ar5iv.labs.arxiv.org/html/1810.01175)

**Cleanup and simplification**
- Northrup & Markosian 2000 merge overlapping, nearly parallel segments; Isenberg et al. 2002 simplify in object space; Foster et al. 2007 use reverse subdivision to separate coarse path from detail. — [Tutorial §9.3](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Bénard et al. 2014 classify view-graph vertices as dead-ends, connectors or junctions and hide a junction-free chain shorter than a pixel threshold in four cases: junction-to-dead-end, dead-end-to-dead-end, self-loop, or 2D overlap. — [Tutorial §9.3](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Density control: Wilson & Ma 2004 drop excess curves by image-space density; Grabli et al. 2004 distinguish a-priori from causal density; priority ordering follows Winkenbach & Salesin 1994 and Preim & Strothotte 1995. — [Tutorial §9.3](https://ar5iv.labs.arxiv.org/html/1810.01175)

**Blender Line Art chaining (source)**
- Three passes, all single-threaded: (1) chain only lines that share the *exact* same endpoint; (2) split chains wherever occlusion changes inside an edge's segment list; (3) connect chains whose endpoints are within an image-space distance threshold. Optional follow-ups: smoothing, clipping at the image border, splitting at an angle threshold, offsetting toward the camera, and finding the backdrop object behind silhouettes. — [lineart_cpu.cc](https://github.com/blender/blender/blob/main/source/blender/modifiers/intern/lineart/lineart_cpu.cc)
- Short zig-zag chains are discarded before linking to prevent visibility flicker. — [Blender commit rB51b8e34f](https://developer.blender.org/rB51b8e34fb7a5c2c17b2803d006ab2df1824c59c0)

**Temporal coherence**
- Frame coherence depends on stroke style; "wild" styles cause popping or sliding (Masuch et al. 1997). Meier 1996 identified coherence as the core NPR animation problem. — [Tutorial §9.5](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Kalnins et al. 2003 ("Coherent Stylized Silhouettes") propagate the stroke *parameterisation*: samples from the previous frame are reprojected and matched in image space (after Bourdev 1998). Interactive, but only for contours with simple topology; complex contours need topological simplification first. — [Tutorial §9.5](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Bénard et al. 2012 ("Active Strokes") track contours with active contours (snakes) that update position, arrangement and topology; heuristic, with no guarantee of faithful contours at junctions. — [Tutorial §9.5](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Buchholz et al. 2011 parameterise the space-time surface swept by contours; less distortion and popping, but minutes of compute per seconds of animation. Ben-Zvi et al. 2015 match vertices between frames by constrained bipartite optimisation; scales poorly with curve count. — [Tutorial §9.5](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Bénard et al. 2010 synthesise arbitrary-length stroke textures to avoid tiling and stretching. — [Tutorial §9.5](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Open problem: a space-time planar map with correspondences and complete curve topology has not been built. — [Tutorial Ch. 10](https://ar5iv.labs.arxiv.org/html/1810.01175)
- The StrokeGen GPU prototype ships without temporal coherence; its author says strokes can change quickly during animation and that a fuller optimiser exists but was not released. — [StrokeGen GitHub](https://github.com/JiangWZW/Realtime-GPU-Contour-Curves-from-3D-Mesh)
- Freestyle's image-border culling is documented to increase continuity problems as geometry enters or leaves the frame. — [Blender manual, Freestyle line set](https://docs.blender.org/manual/en/2.82/render/freestyle/parameter_editor/line_set.html)

### Inferences
- Most popping in practice comes from three sources, each with a cheap mitigation visible in the surveyed tools: tiny spurious chains near cusps and on coarse contours (discard below a pixel-length threshold, as Bénard 2014 and Line Art do); chain endpoints changing as the view graph topology changes (chain primarily along *mesh-stable* identity, such as edge loops and prim IDs, before image-space proximity); and view-frustum culling (extract in a guard band larger than the image).
- For technical and LEGO-style output with uniform solid lines, coherence is nearly free: the line set is determined by geometry, and only visibility transitions move. Coherence becomes a real problem only for textured, tapered or dashed strokes whose parameterisation must persist across frames. Pattern (dash) phase is the exposed case for this project; anchoring arc-length parameterisation to object-space features rather than to chain start points is the low-cost option.
- Because view-independent edges (crease, boundary, material, marked) carry stable mesh identity, per-edge IDs can serve as correspondence across frames without any tracking. Only contours need tracking, which is where the Kalnins 2003 reproject-and-match scheme applies.
- Priority at crossings (the coordinator's requirement) maps onto the T-junction rule plus the density/priority literature: the planar arrangement of visible segments gives every crossing and every collinear overlap explicitly, after which a per-type priority decides which stroke continues and which is trimmed.

### Gaps
- No source found on how commercial anime line tools (Pencil+ 4 Line, and similar) handle temporal coherence; no primary documentation was fetched for them in this brief.
- No post-2015 temporal-coherence method for vector strokes was surfaced by search; I cannot confirm whether newer learning-based or optimisation-based trackers exist.
- "Active Strokes" and "Coherent Stylized Silhouettes" were read only through the Tutorial's summary.

---

## 6. Real-time GPU approaches for interactive mode

### Takeaway
Real-time options range from non-vector tricks (inverted hull, screen-space edge filters, jump-flood distance fields) to GPU contour extraction that keeps per-edge geometry. The only published pipeline that produces *chained, stylisable stroke curves* fully on the GPU is Jiang et al. 2022 (about 1 ms for 300k triangles claimed), but it vectorises a rasterised contour image, so it is a preview of the look, not the same line set the offline path would produce.

### Cited Findings

**Image-space edge detection**
- Depth discontinuities by Sobel (3×3), Farid & Simoncelli (5×5) or LoG/DoG, with thresholding; depth should be linearised first. Normal-buffer edges capture creases; an object-ID buffer resolves depth ambiguity. — [Tutorial Ch. 2](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Limits: no explicit curves so stylisation is hard, results depend on resolution, contours are missed or invented, and the method "cannot detect edges between objects that are close in depth". — [Tutorial Ch. 2](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Ways to stylise image-space lines: vectorisation, particles (Curtis 1998), analytic profiles (Lee et al. 2007), implicit brushes (Vergne et al. 2011), ray-stencil edge detection (Choudhury & Parker 2009; Ogaki & Georgiev 2018, the Arnold toon shader). — [Tutorial Ch. 2](https://ar5iv.labs.arxiv.org/html/1810.01175)

**Two-pass and hull methods**
- Back-face or enlarged-geometry passes (Rossignac & van Emmerik 1992; Raskar & Cohen 1999; Gooch et al. 1999) give contours with control over thickness and colour only. — [Tutorial Ch. 5](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Inverted hull is "one of the oldest and most used methods": draw the mesh a second time with vertices pushed out along normals and front faces culled; very cheap and supports a wide range of widths. — [Ben Golus, "The Quest for Very Wide Outlines"](https://bgolus.medium.com/the-quest-for-very-wide-outlines-ba82ed442cd9)

**Distance-field outlines**
- The jump flood algorithm computes, per pixel, the nearest seed, giving a screen-space distance field that can be thresholded into arbitrarily wide outlines at a cost logarithmic in width. — [Ben Golus, "The Quest for Very Wide Outlines"](https://bgolus.medium.com/the-quest-for-very-wide-outlines-ba82ed442cd9)

**GPU contour extraction keeping edge geometry**
- Fin-quad and geometry-shader-with-adjacency extraction: Card & Mitchell 2002; Brabec & Seidel 2003; McGuire & Hughes 2004; Stich et al. 2007; Sander et al. 2008 (about 2× over naive GPU extraction). — [Tutorial Ch. 5](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Visibility for GPU-extracted lines: depth test with a neighbourhood ("spine test"), item buffer, or segment atlas (table in section 3). — [Tutorial Ch. 5](https://ar5iv.labs.arxiv.org/html/1810.01175)

**Jiang, Li, Nie, Xian 2022 — "GPU-Driven Real-Time Mesh Contour Vectorization" (EGSR 2022, DOI 10.2312/sr.20221159)**
- Motivation: CPU contour renderers support rich stylisation but are slow; GPU methods drop advanced stylisation because linking contour elements into stroke curves is hard. — [EG digital library](https://diglib.eg.org/handle/10.2312/sr20221159)
- Method: preprocessing analyses mesh adjacency and geometry; at run time contour edges are extracted, rasterised with a parallelised Bresenham, then vectorised with a parallelised Potrace-style step. Everything but preprocessing runs on the GPU with no CPU round trip. — [EG digital library](https://diglib.eg.org/handle/10.2312/sr20221159)
- Prototype "StrokeGen": Unity 2021.2 URP, HLSL compute shaders, DX12 / Shader Model 6.0; **GPL-3.0**; supports only a single static mesh; no temporal coherence; only the sweeping brush style remains. — [StrokeGen GitHub](https://github.com/JiangWZW/Realtime-GPU-Contour-Curves-from-3D-Mesh)
- Author's claims: up to 800× faster than CPU alternatives (Pencil+ 4, Blender Line Art, Freestyle, Active Strokes) and about 1 ms for a 300k-triangle mesh at 1920×1080. — [StrokeGen GitHub](https://github.com/JiangWZW/Realtime-GPU-Contour-Curves-from-3D-Mesh)
- A CEDEC 2024 presentation on StrokeGen by Silicon Studio appears in search results. — [CEDEC 2024 slide URL (returned 404 to me)](https://www.siliconstudio.co.jp/rd/presentations/files/CEDEC2024/CEDEC2024_StrokeGen_submit.pdf)

**Preprocessing to speed contour extraction**
- Static-mesh accelerations: dual-space methods (orthographic Gaussian-sphere dual; Hertzmann & Zorin 2000 4D perspective dual with octrees), cone trees (Sander et al. 2000, slow to build), and randomised search with frame-to-frame reseeding (Markosian et al. 1997, not guaranteed complete). — [Tutorial Ch. 3](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Tsiapkolis & Bénard 2024, "Patch Decomposition for Efficient Mesh Contours Extraction" (CGF 43(4)); title and metadata only. — [Crossref record](https://api.crossref.org/works/10.1111/cgf.15154)

### Inferences
- A sensible interactive mode for a Hydra delegate keeps the *same extracted edge set* as the final-frame mode (cached intrinsic edges plus per-frame contour edges found by a brute-force or compute-shader facing test) and swaps only the expensive stages: visibility by depth/ID buffer instead of analytic clipping, and no chaining or only edge-loop chaining. That keeps line placement identical between modes, which matters more to users than identical stroke styling.
- Brute-force contour detection is cheap enough on its own. Contours are sparse (about n^0.8) and the test is a dot product per edge, so the Tutorial's acceleration structures are mainly relevant above tens of millions of edges. The costly stages are visibility and chaining.
- Screen-space and hull methods cannot deliver hidden-line layers, dash patterns that follow a stroke, or per-type priority, so they do not satisfy the stated feature set even for preview, except as a fallback for prims that have no usable edge topology (points, volumes).
- Jiang et al.'s raster-then-vectorise design shows where the GPU bottleneck is: chaining is a graph problem, and they sidestep it by going through pixels. The GPL-3.0 licence and Unity/HLSL implementation rule out code reuse; only the idea transfers.

### Gaps
- No primary source was found in this session for mesh-shader-based silhouette extraction, for Unreal Engine or Unity toon-outline practice, or for Pencil+ 4 Line internals; a search for these returned only pre-2012 academic material. Background knowledge, unverified: production anime-style games typically combine inverted hull with vertex-colour width control and screen-space depth/normal/ID edge filters, and none of these yield vector lines.
- The CEDEC 2024 StrokeGen slides and the Jiang 2022 PDF could not be fetched (404 / 403), so pipeline detail beyond the abstract and README is missing, as is any follow-up adding temporal coherence or multi-mesh support.
- The 800× and 1 ms figures are the repository author's own claims and were not independently confirmed.
- No source evaluated SDF-based (analytic distance to projected segments) line rendering as a vector-quality interactive path.

---

## 7. Scalability: spatial acceleration, instancing, subdivision refinement, displacement, curves and points

### Takeaway
Published line renderers scale through image-space tile trees or uniform grids plus frustum culling of occluders; none of the surveyed systems documents instancing-aware extraction, displacement handling or non-mesh prims. These are design gaps the delegate must fill itself.

### Cited Findings
- Contour edge count grows sub-linearly with mesh size (about n^0.8 empirically, McGuire 2004), so visibility cost is dominated by the number of occluder triangles each line overlaps, not by extraction. — [Tutorial Ch. 3](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Ray-test acceleration: grids or BVHs. — [Tutorial §4](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Freestyle uses a grid populated only with occluders inside an "occluder proscenium" grown from the visible feature edges, to avoid inserting off-screen geometry. — [ViewMapBuilder.cpp](https://github.com/blender/blender/blob/main/source/blender/freestyle/intern/view_map/ViewMapBuilder.cpp)
- Line Art uses an adaptive 2D tile tree with per-tile triangle and edge arrays; switching the per-tile lists to arrays was a measured gain; the structure degenerates when many triangles project onto the same line (orthographic, axis-aligned), hence the split limits. Its occlusion and intersection stages are multi-threaded; chaining is single-threaded. — [lineart_cpu.cc](https://github.com/blender/blender/blob/main/source/blender/modifiers/intern/lineart/lineart_cpu.cc), [Yiming Wu dev log](https://wiki.blender.org/wiki/User:Yiming/LineArt_Modifier_Continued)
- Line Art's developer judged the 2D structure unable to use the machine's full capacity and proposed Embree as the replacement for dense image-space regions. — [Line Art improvement list T87739](https://developer.blender.org/T87739)
- Line Art clips triangles against near and far planes *before* perspective division, because only then are the clipped line coordinates correct. — [lineart_cpu.cc](https://github.com/blender/blender/blob/main/source/blender/modifiers/intern/lineart/lineart_cpu.cc)
- Subdivision limit surfaces can be evaluated through OpenSubdiv (Tutorial's stated route for smooth-surface contours); ConTesse subdivides uniformly and adds levels only where validity fails, up to four levels in its tests. — [Tutorial Ch. 7](https://ar5iv.labs.arxiv.org/html/1810.01175), [ConTesse paper](https://arxiv.org/abs/2111.06006)
- Algebraic contours scale roughly linearly with mesh size in the authors' tests, with per-view cost dominated by ray-patch tests on complex models. — [Algebraic contours paper](https://arxiv.org/abs/2306.01973)
- For animation with a known polynomial camera path, each edge is a contour in at most d+1 time intervals (Kim & Baek 2005); incremental updates exist for arbitrary motion (Pop et al. 2001; Olson & Zhang 2006). — [Tutorial Ch. 3](https://ar5iv.labs.arxiv.org/html/1810.01175)
- Licences of candidate building blocks: Embree Apache-2.0; OCCT LGPL-2.1; Blender Freestyle/Line Art GPL-2.0-or-later; ConTesse Apache-2.0; contours_viewer (Tutorial's demo) BSD-3-Clause; algebraic-contours Adobe Research License (non-commercial); StrokeGen GPL-3.0; HL MIT. — [Embree](https://github.com/RenderKit/embree), [OCCT](https://github.com/Open-Cascade-SAS/OCCT), [Blender lineart_cpu.cc header](https://github.com/blender/blender/blob/main/source/blender/modifiers/intern/lineart/lineart_cpu.cc), [ConTesse](https://github.com/squidrice21/ConTesse), [contours_viewer](https://github.com/benardp/contours_viewer), [algebraic-contours](https://github.com/geometryprocessing/algebraic-contours/blob/main/LICENSE.md), [StrokeGen](https://github.com/JiangWZW/Realtime-GPU-Contour-Curves-from-3D-Mesh), [HL](https://github.com/kenny-t-vo/hidden-lines)

### Inferences
- A 3D BVH (Embree) is the better fit than a 2D tile tree for a Hydra delegate: it supports instancing natively (one BLAS per prototype, stated from background knowledge), it is not view-dependent so it survives camera moves in interactive mode, it does not degenerate for orthographic axis-aligned views, and it parallelises trivially. The 2D tile tree's one advantage is finding triangle-triangle *image-space* overlaps and intersection lines; a 3D BVH self-overlap query covers the intersection-line case.
- Instancing: intrinsic edges (crease, boundary, material, marked) can be extracted once per prototype and transformed; contour detection must run per instance because the view vector differs in each instance's local frame, though it can run in prototype space with a transformed camera. Intersection lines between instances cannot be cached per prototype.
- Subdivision: refine with OpenSubdiv to the same level Hydra/Storm would display, extract on the refined mesh, and map refined edges back to base-mesh edges so that crease, boundary and user-marked edges stay attached to authored topology. Adaptive, view-dependent refinement near contours is what the smooth-contour literature does, but it makes results camera-dependent and complicates caching.
- Displacement changes contours and intersections, so extraction must run on displaced geometry; since the coordinator limits shading support to UsdPreviewSurface/MaterialX, displacement would have to be evaluated on the CPU at the refinement level, a significant cost that could be made opt-in.
- Curves and points have no faces, so no contour test applies. A thin curve is effectively its own line (centreline, or two silhouette lines when its width exceeds a pixel threshold); a point or sphere's contour is an analytic circle/ellipse. Both still need visibility tests against the scene BVH and must act as occluders if they have width.
- Licence filter for a permissive C++ project: Embree, OpenSubdiv and ConTesse are usable; OCCT is usable as a dynamically linked LGPL dependency; Blender code (Freestyle, Line Art) and StrokeGen can be studied but not copied; algebraic-contours code cannot be used.

### Gaps
- OpenSubdiv's licence: the GitHub API returned "NOASSERTION" (a custom licence text). Background knowledge, unverified this session: it is a modified Apache 2.0 licence, as with OpenUSD itself.
- Blender's repository-level licence also returned "NOASSERTION"; the two files read carry `GPL-2.0-or-later` SPDX headers, which is what I cite.
- No source found on line extraction for instanced geometry, displaced surfaces, hair/curve prims or point clouds in any object-space line renderer. All inferences above on these are mine.
- No published numbers were found for object-space hidden-line rendering on production-scale scenes (tens of millions of triangles) with any open-source system.
