# 2D Vector Rendering Engines and Stroke-Rendering Techniques for a Hydra Line Render Delegate (state: December 2026)

Reading notes for the report writer:
- "Cited Findings" were fetched or searched in this session (Dec 2026). Most were read through a summarizing fetch tool, so exact wording and numbers should be spot-checked before being quoted verbatim.
- Items marked **[BK]** under "Inferences" are background knowledge that was NOT re-verified in this session. Treat them as unverified claims with a pointer, not as sourced facts.
- No code was built or benchmarked for these notes. All performance numbers are third-party published figures.

---

## 1. Candidate libraries: which engines exist, and do any natively support variable-width strokes and per-vertex colour along a stroke?

### Takeaway
No surveyed engine was found to offer variable width along a stroke plus colour/gradient by arc length as a first-class stroke feature. Skia (only an experimental viewer sample), Vello (constant half-width in the paper) and Blender's Freestyle-to-SVG path (per-path style only) all confirm the gap, and Blend2D additionally has only 8-bit pixel formats. The standard workaround everywhere is to convert the stroke to filled geometry (outline or strip) yourself.

### Cited Findings

**Skia (C++; CPU raster, Ganesh, Graphite)**
- Variable-width stroking exists only as a viewer sample built on SkPathMeasure and SkPath (`VariableWidthStrokerSlide.cpp`), not as an SkPaint option — [Skia source](https://skia.googlesource.com/skia/+/main/tools/viewer/VariableWidthStrokerSlide.cpp)
- `SkStroke` takes a single width that overrides the paint's stroke width, so it is constant-width — [SkStroke.h](https://skia.googlesource.com/skia/+/main/src/core/SkStroke.h)
- Skia's long-term goal is to deprecate Ganesh and move forward with Graphite only — [skia-discuss, GPU backend status](https://groups.google.com/g/skia-discuss/c/Pd92csb5o4o)
- The Dawn backend was removed from Ganesh in milestone 117 and continues only in Graphite — [Skia release notes](https://skia.googlesource.com/skia/+/main/RELEASE_NOTES.md)
- A December 2025 skia-discuss thread questions whether Graphite's native Metal and Vulkan backends still matter now that Dawn is the main target; the outcome was not found. A maintainer reply in that period said Graphite "should be stable enough to start testing" — [skia-discuss](https://groups.google.com/g/skia-discuss/c/SfbHl0M42cY)
- Skia has a CPU analytic-AA scan converter (`SkScan_AAAPath.cpp`) — [Skia source](https://skia.googlesource.com/skia/+/main/src/core/SkScan_AAAPath.cpp)
- A recent, low-visibility skia-discuss post reports that the CPU raster backend loses sub-pixel stroke coverage with `SkLine2DPathEffect` (hairline modulation applied twice) while the GPU backend is correct. This is a single unconfirmed report, but it illustrates CPU/GPU output divergence — [skia-discuss](https://groups.google.com/g/skia-discuss/c/dSPmbAUgiWQ)

**Vello family (Rust; linebender)**
- The repository README (2026) describes three renderers: Vello CPU is "the most mature choice" for predictable CPU/software rendering; Vello GPU is intended to become the primary production GPU renderer "as it matures" and has a native WebGL2 backend and a wgpu backend that work without compute shaders; the compute renderer "remains an experimental implementation for compute-capable GPUs". Licence Apache-2.0 OR MIT; MSRV Rust 1.89 — [linebender/vello](https://github.com/linebender/vello)
- `vello_cpu` 0.5.0 was released 2026-12-07. It has an optional `multithreading` feature, SIMD for major architectures, a default `u8_pipeline` (speed) and an optional `f32_pipeline` (slower, more accurate), and `fill_path` / `stroke_path`. Stated limits: complex filter graphs panic, filters are unsupported in multi-threaded mode, and the crate is "still under active development" — [docs.rs vello_cpu](https://docs.rs/crate/vello_cpu/latest)
- Earlier in 2026 a sparse-strips README snapshot said the code was not yet suitable for production use; `vello_cpu` 0.0.5 dates from 2026-01-08, so the crate went from 0.0.5 to 0.5.0 within the year — [vello sparse_strips mirror](https://skia.googlesource.com/external/github.com/linebender/vello/+/refs/heads/main/sparse_strips)
- No C header, C FFI layer or C++ binding for vello_cpu / vello_api turned up in search (one search, so absence is not proven) — [docs.rs vello_cpu](https://docs.rs/vello_cpu/)
- Levien & Uguray, "GPU-friendly Stroke Expansion" (2024): Euler-spiral intermediate representation, output as line or circular-arc segments, joins bevel/miter/round, caps butt/square/round, "strongly correct" outlines including evolutes and inner joins, typical tolerance 0.25 device pixel. The stroke is a constant half-width offset. Dashing is applied on the CPU; GPU dashing is future work — [arXiv 2405.00127](https://arxiv.org/html/2405.00127v2)
- Vello and Vello CPU landed in Servo as canvas backends (servo#36821, servo#38282), a sign of real-world adoption — [Linebender, July 2025](https://linebender.org/blog/tmil-19/)

**Blend2D (C++ with C API; CPU, JIT)**
- Licence Zlib. JIT pipelines for x86 (SSE2 through AVX-512) and AArch64 (ASIMD), plus a portable non-JIT pipeline. Analytic AA with 8-bit coverage, "the same algorithm as FreeType and AGG", tuned for speed. Linear/radial/conic gradients, Porter-Duff and SVG blend modes. The homepage states "Blend2D cannot be maintained nor developed without funding!" and shows copyright 2017–2025 — [blend2d.com](https://blend2d.com/)
- `BLFormat` enumerates only PRGB32, XRGB32 and A8. There is no 16-bit or float format — [Blend2D imaging docs](https://blend2d.com/doc/group__bl__imaging.html)
- `BLStrokeOptions` has width, miter limit, dash offset and dash array fields — [BLStrokeOptionsCore](https://blend2d.com/doc/structBLStrokeOptionsCore.html)
- The only dash-related issue found is #48 "Stroke dash line not working" (opened 2019-09-01, labelled "staged"/"todo"); whether dashing has since been implemented is not confirmed — [blend2d issues](https://github.com/blend2d/blend2d/issues?q=dash)
- The multi-threaded rendering context dates from April 2020 (beta13); its benefit depends heavily on target size and the render calls — [blend2d.com/about](https://blend2d.com/about.html)

**Rive Renderer (C++; GPU)**
- MIT licence, part of the open-source Rive runtime. Backends: Metal, Vulkan, Direct3D, OpenGL, WebGL, WebGPU. Analytic antialiasing computed from the shape itself — [rive.app/renderer](https://rive.app/renderer)
- Vector feathering softens the path itself by widening the AA ramp instead of blurring pixels, and requires the Rive Renderer — [Rive feathering blog](https://rive.app/blog/how-rive-reinvented-feathering-for-the-vectorian-era)
- The renderer README describes it as "custom-built for Rive content", built via `build_rive.sh` — [rive-runtime renderer README](https://github.com/rive-app/rive-runtime/blob/main/renderer/README.md)

**ThorVG (C++; CPU + GPU)**
- MIT licence. Software renderer always present, plus OpenGL, WebGL and WebGPU backends selected at build time — [ThorVG GitHub](https://github.com/thorvg/thorvg/)
- v1.0 was released in early 2026 (GitHub tag around 2026-01-31; LottieFiles announcement 2026-02-27) — [ThorVG v1.0 post](https://www.thorvg.org/post/thorvg-v1-0-a-new-generation-released); a v1.1 post describes GPU pipeline optimisations — [ThorVG v1.1 post](https://www.thorvg.org/post/thorvg-v1-1-rising-the-standard)

**Cairo (C; CPU)**
- Cairo 1.18.0 was released 2023-09-23, the first major stable release in five years — [cairo announce](https://lists.freedesktop.org/archives/cairo/2023-September/029501.html)
- Point releases continue (1.18.2 tag; Mozilla tracks an update to 1.18.4) — [Mozilla bug 1922629](https://bugzilla.mozilla.org/show_bug.cgi?id=1922629)
- Cairo has a float image format `CAIRO_FORMAT_RGBA128F` (since 1.17.2) — [Cairo (Wikipedia)](https://www.wikipedia.org/wiki/Cairo_(graphics))

### Inferences
- Blend2D cannot write the RGBA float AOVs directly (8-bit formats, 8-bit coverage). It could only serve as an A8 coverage-mask generator, with shading and compositing done in our own float code, and its coverage is quantised to 256 levels.
- Vello's "Vello GPU" in the 2026 README appears to be the matured `vello_hybrid` (sparse strips on the GPU without compute shaders); the README does not use the old name, so this mapping is an inference.
- Using Vello from a C++ USD plugin means writing and maintaining our own Rust-to-C shim (cbindgen/cxx) and adding a Rust toolchain (MSRV 1.89, can rise in patch releases) to every host build.
- Rive and ThorVG are built around animation-content playback (Rive files, Lottie/SVG). Neither page surveyed lists variable-width strokes or per-vertex stroke colour.
- **[BK]** Skia is BSD-3-Clause, supports F16/F32 colour types on CPU surfaces, and has `SkDashPathEffect`, `SkPath1DPathEffect` (stamp a path along a path) and `SkPaint::getFillPath` — pointer: [skia.org](https://skia.org/)
- **[BK]** Cairo is LGPL-2.1 / MPL-1.1, its image backend is single-threaded, and it has dashes, caps and joins but no variable width; mesh-pattern gradients are the usual trick for colour along a stroke.
- **[BK]** AGG 2.4 has a permissive licence and 2.5 is GPL; upstream is effectively frozen; it has `conv_stroke`, `conv_dash`, Gouraud span generators and high-bit-depth pixel formats but no variable-width stroker.
- **[BK]** NanoVG (zlib, OpenGL only, maintenance mode), femtovg (Rust), Pathfinder (unmaintained) and piet-gpu (renamed Vello) are not viable primary choices. Slug is a commercial glyph renderer. Impeller is not packaged as a standalone library. Qt QPainter is LGPL/GPL/commercial and is a heavy dependency with constant-width QPen. Direct2D and CoreGraphics are platform-specific and so fail the cross-platform and determinism requirements.
- **[BK]** tiny-skia (Rust, BSD-3, CPU port of a Skia subset), plutovg/lunasvg (MIT, small C/C++ CPU rasteriser with FreeType-style AA), Lyon (Rust tessellator; its stroke tessellator is believed to support variable line width through a vertex attribute), libtess2 (polygon tessellation only), Clipper2 (Boost licence; polygon boolean and offsetting) and CGAL 2D Arrangements (GPL/commercial, exact arithmetic) are building blocks rather than renderers. Clipper2 is the permissive candidate for trimming and union of stroke outlines; CGAL's GPL licence conflicts with the "avoid GPL" constraint.

### Gaps
- Whether Blend2D implements dashing today: only an old "todo" issue was found, and the fetched page did not show its open/closed state.
- Blend2D's current version and release cadence in 2026: the homepage shows no version; the benchmark page uses 0.11.4, undated.
- Rive Renderer stroke feature list (dash support, per-vertex colour, variable width) was not found in the pages fetched; a Rive forum "dash stroke" feature request appeared in search results but was not read.
- ThorVG stroke features (dash, trim path) and its AA method were not verified.
- Vello CPU's output pixel format (whether the f32 pipeline can deliver float/HDR output or only 8-bit premultiplied RGBA) was not determined.
- Skia Graphite's Dec-2026 production status outside Chrome, and whether native Metal/Vulkan Graphite backends survive, was not resolved.
- None of the [BK] libraries were checked for 2026 maintenance status.

---

## 2. GPU line-rendering techniques purpose-built for many lines

### Takeaway
The proven pattern for very large line counts is one instanced quad (or trapezoid) per segment with the shape, caps, AA and dashes resolved analytically in the fragment shader. Ciallo (SIGGRAPH 2024) extends exactly this to variable-radius and stamp-brush strokes, which matches our feature list. The unsolved part in all of them is correct blending of self-overlapping semi-transparent strokes.

### Cited Findings
- Instanced line rendering (Rye Terrell): each segment is an instanced quad expanded in the vertex shader; segments and strips share one vertex buffer via attribute offsets; joins and caps are separate instanced passes (round = circle fan, miter = two triangles, bevel = one triangle). A plot of 500,000 points ran at interactive speed on an old Chromebook (anecdotal). Miter joins are problematic at sharp angles, and the article does not address blending of semi-transparent lines — [wwwtyro.net](https://wwwtyro.net/2019/11/18/instanced-lines.html)
- Ciallo "vanilla" stroke: each polyline edge with per-vertex radius is drawn as an instanced trapezoid covering a variable-radius capsule, with pixels outside discarded. A geometry-shader variant exists, but the tutorial notes geometry shaders are unsupported on Apple platforms and the web, so instancing is the portable route. Only round joins and caps are described — [Ciallo tutorial, Vanilla](https://shenciao.github.io/brush-rendering-tutorial/Basics/Vanilla/)
- Ciallo overlap handling: no stencil is used. The joint regions covered by two edges get reduced alpha, A_j = 1 − √(1 − A_b), which only works when both edges have the same RGB. Edges with extreme radius ratios (|cos θ| ≥ 1) are discarded — [Ciallo tutorial, Vanilla](https://shenciao.github.io/brush-rendering-tutorial/Basics/Vanilla/)
- Ciallo stamp stroke: cumulative arc length is stored per vertex (prefix sum, computable in a compute shader); the fragment shader solves a quadratic to find the range of stamps that can cover the pixel and loops only over those, compositing them with standard alpha accumulation; the stamp index seeds per-stamp rotation or noise. A simplified square-footprint variant avoids the quadratic at the cost of slight distortion — [Ciallo tutorial, Stamp](https://shenciao.github.io/brush-rendering-tutorial/Basics/Stamp/)
- Ciallo "ratio-distance" stamping sets stamp intervals proportional to stamp radius so density follows width — [Ciallo tutorial index](https://shenciao.github.io/brush-rendering-tutorial/)
- The Ciallo paper (Ciao, Guan, Liu, Wei, Wang; SIGGRAPH 2024, DOI 10.1145/3641519.3657418) covers vanilla, stamp and airbrush strokes and ships an open-source drawing system — [Adobe Research](https://research.adobe.com/publication/ciallo-gpu-accelerated-rendering-of-vector-brush-strokes)
- The tutorial repository is CC BY-SA 4.0 and states it "will change into a copyleft license" once the 3D-stroke content is added; the author says the 3D extension is being integrated into Blender Grease Pencil — [brush-rendering-tutorial repo](https://github.com/ShenCiao/brush-rendering-tutorial)
- Vello's compute approach: stroke expansion in WGSL compute, one thread per input path segment, output as unordered "line soup" with atomic buffer reservation. The output buffer must be pre-allocated and the estimate overshoots heavily (waves.svg: 10.89 MB actual vs 80.69 MB estimated) — [arXiv 2405.00127](https://arxiv.org/html/2405.00127v2)
- Polar stroking (Kilgard 2020) gives a principled inside/outside definition for stroking, bounds tessellation error without recursion by stepping uniformly in tangent angle, accumulates arc length efficiently for texturing and dashing, and was implemented on programmable GPUs — [arXiv 2007.00308](https://arxiv.org/abs/2007.00308)
- Levien & Uguray note polar stroking bounds angle error rather than Fréchet distance error — [arXiv 2405.00127](https://arxiv.org/html/2405.00127v2)

### Inferences
- Our input is already polylines (extracted mesh edges projected to 2D), not Béziers, so the curve-flattening half of Vello/polar stroking matters much less than the per-segment shape, join and overlap handling. Instanced segment rendering fits the data directly.
- Instanced quads with vertex + fragment shaders need no compute, geometry or mesh shaders, so they run on Metal, Vulkan and OpenGL 4.1, which is the macOS constraint. Vello's compute renderer and mesh-shader approaches do not meet that bar on GL 4.1.
- Ciallo's alpha-correction trick fails with per-vertex colour gradients (it requires equal RGB on adjacent edges), so a line renderer with gradients plus transparency needs another mechanism: per-stroke offscreen coverage with max-blend, stencil-per-stroke, or rendering opaque into a per-priority layer and applying alpha when compositing the layer.
- The Ciallo tutorial's licence (CC BY-SA, announced move to copyleft) means the technique should be re-implemented from the paper, not copied from tutorial code.
- **[BK]** Rougier, "Shader-Based Antialiased, Dashed, Stroked Polylines" (JCGT 2013) computes signed distance to the stroke in the fragment shader, with caps, joins and dash patterns driven by an arc-length texture coordinate — pointer: [jcgt.org](https://jcgt.org/published/0002/02/08/) (the page returned no content when fetched in this session).
- **[BK]** Mapbox GL / deck.gl tessellate lines to triangle strips on the CPU with a line-distance attribute and SDF dash atlas. Loop-Blinn and stencil-then-cover (NV_path_rendering) target filled Bézier paths and bring little for polyline strokes. MSAA is capped at low sample counts on Metal, so analytic coverage is preferable for thin lines.

### Gaps
- No published numbers for Ciallo's throughput (strokes or segments per frame) were found in the tutorial pages; the paper itself was not read.
- Mesh-shader and compute-rasterisation line renderers, and Ganacim's and Li et al.'s GPU path renderers, were not researched in this session.
- The Rougier JCGT page could not be read, so its stated limitations are unverified.

---

## 3. High-quality CPU techniques for final frames

### Takeaway
Analytic area-coverage scanline rasterisation (FreeType/AGG lineage, now "sparse strips" in Vello CPU) is the established high-quality CPU approach, but it produces conflation artifacts where adjacent or overlapping shapes are composited by per-pixel alpha. Stroke-to-fill conversion is known to be error-prone in existing engines, and variable-width outlining is not provided by any of them.

### Cited Findings
- Nehab 2020 ("Converting stroked primitives to filled primitives") states that existing stroke-to-fill implementations output too many segments, fail accuracy requirements, or fail under various conditions "often spectacularly"; its fix accounts for evolutes as well as offsets in high-curvature regions — [SIGGRAPH archive / DOI 10.1145/3386569.3392392](https://history.siggraph.org/learning/converting-stroked-primitives-to-filled-primitives-by-nehab)
- Levien & Uguray: most existing implementations fail to draw evolutes and inner joins as required for strong correctness; their CPU measurements found Skia the fastest stroker measured; arc output yields significantly fewer primitives than lines — [arXiv 2405.00127](https://arxiv.org/html/2405.00127v2)
- Blend2D's rasteriser is analytic AA with 8-bit coverage, the same algorithm family as FreeType and AGG — [blend2d.com](https://blend2d.com/)
- Vello CPU offers a faster u8 pipeline and a slower, more accurate f32 pipeline (the latter used for `OptimizeQuality` and test snapshots) — [docs.rs vello_cpu](https://docs.rs/crate/vello_cpu/latest)
- "Conflation" is Kilgard & Bolz's term for artifacts from mixing true geometric coverage with per-pixel opacity during compositing — [Li et al., scanline path rendering (TAMU)](https://people.engr.tamu.edu/schaefer/research/scanline.pdf)
- Coincident edges of adjacent shapes rendered with per-shape analytic AA show visible seams/gaps — [wh0, "Rasterization of coincident edges"](https://wh0.github.io/2019/11/05/rasterization.html)
- diffvg (Li et al.) notes its analytic prefilter is faster but can suffer from conflation, while its multisampling mode renders high-quality images — [diffvg paper](https://people.csail.mit.edu/tzumao/diffvg/diffvg.pdf)
- Ganacim's thesis notes that converting per-pixel coverage to transparency before blending renders correlated layers incorrectly — [IMPA preprint](https://preprint.impa.br/visualizarArquivo/6602/2425)
- Skia's variable-width stroker sample is built on SkPathMeasure (arc-length sampling of the path, offsetting by a width function) — [Skia source](https://skia.googlesource.com/skia/+/main/tools/viewer/VariableWidthStrokerSlide.cpp)

### Inferences
- Conflation is directly relevant to our "cut the lower-priority line where a higher-priority line overlays it" requirement: two collinear strokes composited by alpha will leak the lower one at AA edges. The correct fixes are geometric (trim or boolean-subtract the lower stroke before rasterising) or sample-based (per-sample visibility with a priority buffer, then filter), not alpha compositing of independently antialiased strokes.
- A final-frame rasteriser that keeps per-sample (or per-subpixel-mask) stroke IDs and priorities, then resolves with a production pixel filter in linear light into float, avoids conflation and allows Gaussian/Mitchell-style filters. Analytic box-filter coverage alone cannot do either.
- For polyline input, strong-correctness issues from curve evolutes mostly disappear, but inner joins, very short segments, and width changing faster than segment length remain the hard cases (Ciallo discards such edges on the GPU; a CPU path can handle them exactly).
- A deterministic result across farm machines is realistic for a CPU rasteriser written with fixed evaluation order and no fast-math; it is not something a GPU path can promise across vendors and drivers.
- **[BK]** Variable-width outlining references: Inkscape Power Stroke, Paper.js/perfect-freehand style offsetting of sampled centre lines, font-rs signed-area accumulation, stb_truetype v2 rasteriser. None were verified in this session.

### Gaps
- No source was found comparing analytic coverage against supersampling specifically for thin (sub-pixel) lines, or covering gamma/linear-light handling of line AA.
- No published variable-width stroke-outlining algorithm with correctness guarantees was located; Skia's sample is explicitly experimental.
- Kilgard's supplementary survey of stroking differences between real implementations was not retrieved.

---

## 4. How existing 3D line renderers draw their strokes

### Takeaway
Existing line renderers use one of three approaches: turning strokes into textured mesh strips rendered by the host renderer (Freestyle), stamping a brush repeatedly along the edge (Pencil+ 4), or handing strokes to a dedicated GPU stroke engine (Line Art → Grease Pencil). None of them draws through a general-purpose 2D vector library.

### Cited Findings
- Blender Freestyle renders strokes as mesh geometry: `BlenderStrokeRenderer::RenderStrokeRep` builds stroke meshes with two UV layers (`along_stroke`, `along_stroke_tips`), and a later commit packs stroke geometry into fewer mesh objects to cut object-creation overhead; shading uses a node tree per StrokeRep — [Blender commit d8b00a3](https://developer.blender.org/rBd8b00a3bf5c170c60e33a10c660820b35e2ec0a8)
- Freestyle line styles expose caps (butt, round, square), dashed-line splitting and texture spacing along strokes — [Blender manual, Freestyle strokes](https://docs.blender.org/manual/en/2.80/render/freestyle/parameter_editor/line_style/strokes.html)
- Freestyle defines style per point whereas SVG defines it per path, so its SVG exporter writes only base colour, base alpha, base thickness and dashes, with modifiers not applied — [Blender manual, Freestyle SVG Exporter](https://docs.blender.org/manual/en/4.1/addons/render/render_freestyle_svg.html)
- Blender Line Art generates Grease Pencil strokes from scene geometry (visible from the active camera), with a set thickness and opacity, and can transfer mesh vertex weights to the strokes for later style control; each Line Art modifier runs its own occlusion pass — [Blender manual, Line Art modifier](https://docs.blender.org/manual/en/3.6/grease_pencil/modifiers/generate/line_art.html)
- Grease Pencil materials draw strokes as a continuous "Line" or as per-point "Dots"/"Squares" with alignment modes (Path, Object, Fixed) — [Blender manual, Grease Pencil shader](https://docs.blender.org/manual/en/2.81/grease_pencil/materials/grease_pencil_shader.html)
- Pencil+ 4: "Lines are drawn as if the brush was stamped repeatedly over the edges"; the brush shape determines the stroke look. Size is either fixed in pixels or relative to a 640×480 baseline. Stroke Size Reduction works in screen space, while a Size Map sets thickness from geometry and is stable between frames without flicker — [PSOFT Pencil+ 4 Line docs](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html), [Brush Details](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_BrushDetail.html)
- Pencil+ 4 can write lines to a separate "Pencil+ 4 Line Output" render element instead of the beauty image — [PSOFT Pencil+ 4 Line docs](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html)

### Inferences
- Lesson from Pencil+: brush stamping is the production-proven model for anime line work, and geometry-driven width (size maps) is preferred over screen-space width modulation for temporal stability. Width and colour profiles should be attached to the 3D edge parameterisation, not recomputed per frame in screen space.
- Lesson from Freestyle: strip tessellation hands AA quality and cost to the host renderer and makes the stroke look depend on that renderer; it also makes vector export lossy because style is per point.
- Lesson from Line Art: separating line extraction from stroke drawing, with per-vertex attributes carried across, is the architecture closest to what we plan.
- **[BK]** Grease Pencil's draw engine is believed to draw one quad per stroke point pair with per-point thickness, opacity and vertex colour, plus a stencil-based option to prevent self-overlap darkening. Arnold's toon lines are an image-space contour filter and RenderMan Stylized Looks lines are display filters, so both are pixel-based edge detection rather than vector strokes. None of these were verified in this session.

### Gaps
- Grease Pencil's actual stroke shader/geometry implementation and its AA method were not found (searches returned only user-manual pages).
- Arnold contour filter and RenderMan stylized-line implementation details were not researched.
- Pencil+ internal rasterisation details (stamp spacing, AA, compositing order) are not documented publicly in the pages read.

---

## 5. Vector export (SVG/PDF/EPS) from the same drawing commands

### Takeaway
Skia (SkPDF, SkSVGCanvas) and Cairo (SVG/PDF surfaces) can emit vector files from the same calls, but per-point stroke style has no native SVG/PDF equivalent. Existing products either drop those features on export (Freestyle, Pencil+) or would have to expand strokes into filled outlines.

### Cited Findings
- SkPDF does not handle some corners of Skia's API; unsupported features are dropped, ignored or expanded, where expansion can mean rasterising vector graphics, expanding paths with path effects into many individual paths, or converting text to paths. Several transfer modes (e.g. DstOver, SrcIn, DstIn) are not natively supported by PDF — [Skia PDF backend docs](https://skia.org/docs/user/sample/pdf/)
- An older `skia.gni` snapshot shows `skia_enable_pdf = !is_wasm` and `skia_enable_svg = !is_component_build`, i.e. PDF and SVG are optional build features (old commit; check current file) — [skia.gni](https://skia.googlesource.com/skia.git/+/cf40d2210f3c215aad6dc0f641c32bb3f99e8332/gn/skia.gni)
- Freestyle's SVG exporter: a one-to-one translation "is not possible" because Freestyle styles per point and SVG per path; only base colour, alpha, thickness and dashes are exported — [Blender manual](https://docs.blender.org/manual/en/4.1/addons/render/render_freestyle_svg.html)
- Blender's Grease Pencil SVG exporter was reported to write a single thickness where the file has varying thickness (issue #103061; fix status not checked) — [Blender issue 103061](https://projects.blender.org/blender/blender/issues/103061)
- Pencil+ 4 EPS output reflects only listed parameters: brush base colour and size (colour and size maps ignored), stroke type/line type/length/space settings, and visible vs hidden lines as separate layers (Illustrator 8 EPS only). Texture maps and map opacity are ignored, "parameters not listed in the overview are not reflected in EPS files", and "the ordering of the lines … may not be preserved" — [PSOFT EPS render element docs](https://docs.psoft.co.jp/pms400w/en/latest/reference/RenderElements_EPS.html)
- Cairo 1.18 added Type 3 colour fonts to its PDF output, showing the PDF backend is still developed — [cairo announce](https://lists.freedesktop.org/archives/cairo/2023-September/029501.html)

### Inferences
- A faithful vector export needs two tiers: (a) "editable" export where uniform strokes are written as real stroked paths with stroke-width and dash arrays, and (b) "faithful" export where variable-width or gradient strokes are expanded to filled outline polygons, with gradients along the stroke approximated by splitting into short solid-colour pieces (or PDF shading meshes). Brush-stamp textures can only be embedded as raster images.
- Since our strokes are polylines and the export primitives are just paths, fills, dashes and layers, a small purpose-written SVG writer covers the need without Skia or Cairo. PDF is the only format where a library materially saves work.
- Priority ordering and line trimming must be resolved geometrically before export (Pencil+ explicitly loses ordering in EPS), which is another argument for doing trimming in our own geometry stage rather than in the rasteriser.

### Gaps
- Skia's SkSVGCanvas capabilities and limits were not found in the search results.
- Cairo SVG/PDF surface behaviour for mesh gradients and its 2026 maintenance outlook were not verified.
- No lightweight permissively licensed PDF-writing library was evaluated.

---

## 6. Integration with Hydra and GPU contexts

### Takeaway
Hydra offers two delivery paths: CPU-mapped render buffers (works everywhere, including GPU-less farms) and Hgi texture resources composited by HgiInterop. Cycles' Hydra delegate shows that a delegate must keep the CPU `Map()` path working because not every host viewport supports direct Hgi resources.

### Cited Findings
- An `HdRenderBuffer` is a handle to a data resource that can be rendered into, such as a 2D image for a draw target or auxiliary output — [OpenUSD HdRenderBuffer](https://openusd.org/dev/api/class_hd_render_buffer.html)
- `HgiInterop` transfers render targets between supported APIs "as efficiently as possible"; `TransferToApp` composites the provided colour (and optional depth) textures over the application's framebuffer with blending enabled, using OpenGL-style (left, bottom, width, height) regions — [HDK HgiInterop](https://sidefx.com/docs/hdk/class_hgi_interop.html)
- Cycles' Hydra delegate broke display in viewports without interop support because enabling OpenGL interop disabled `HdRenderBuffer::Map`; the fix was to detect whether the host ever calls `HdRenderBuffer::GetResource` and enable interop only then — [Blender commit 34f94a0](https://developer.blender.org/rB34f94a02f37005210f629f04635c457d98ff5f91)
- Rive lists Metal, Vulkan, Direct3D, OpenGL, WebGL and WebGPU backends — [rive.app/renderer](https://rive.app/renderer); Vello GPU uses wgpu or WebGL2 — [linebender/vello](https://github.com/linebender/vello); Skia Graphite does not support OpenGL or Direct3D directly and reaches D3D through Dawn — [skia-discuss](https://groups.google.com/g/skia-discuss/c/Pd92csb5o4o)

### Inferences
- Any third-party GPU engine that owns its device (wgpu for Vello, Dawn for Graphite, Rive's own contexts) has to share textures with the host's Hgi device or read back to CPU. Inside Houdini, Maya or usdview, where the host owns the GL/Metal/Vulkan context, that interop is the main integration risk and differs per host.
- A GPU stroke renderer written directly against Hgi (or against the host's graphics API through Hgi handles) avoids a second device and can return an `HgiTextureHandle` from `GetResource`, with `Map()` readback as fallback.
- A CPU final-frame rasteriser writing straight into mapped float render buffers needs no GPU, satisfies farm rendering, and makes tiled 8K+ output a matter of clipping per tile.
- Graphite's lack of an OpenGL backend is a concrete problem for hosts whose viewports are still OpenGL.

### Gaps
- How usdview and each DCC choose between `Map()` and `GetResource()`, and which Hgi backends each host exposes in 2026, was not researched.
- No source was found on sharing a wgpu/Dawn texture with an existing Hgi Metal or Vulkan device.
- Determinism of any GPU engine across vendors was not documented in any source read.

---

## 7. Build size, dependency weight and build complexity

### Takeaway
Hard numbers on binary size were not found for any candidate. Qualitatively, Skia (GN, many optional modules) and Vello (Rust toolchain) are the heavy options, while Blend2D, ThorVG and Cairo are conventional C/C++ libraries.

### Cited Findings
- Skia builds with GN; `is_official_build=true` is recommended for users, `is_component_build=true` produces a shared library, and options are listed via `gn args --list` / `gn/skia.gni` — [How to build Skia](https://skia.org/docs/user/build)
- vello_cpu 0.5.0 required dependencies are small (bytemuck, fearless_simd, hashbrown, vello_common), with optional rayon/crossbeam for multithreading; MSRV Rust 1.89 and may rise in patch releases — [docs.rs vello_cpu](https://docs.rs/crate/vello_cpu/latest)
- Blend2D exposes a C API with a C++ wrapper and has a portable pipeline when JIT is unavailable — [blend2d.com](https://blend2d.com/)
- Rive's renderer builds through its own `build_rive.sh` script (ninja) — [rive-runtime renderer README](https://github.com/rive-app/rive-runtime/blob/main/renderer/README.md)
- ThorVG selects backends and loaders at build time — [ThorVG GitHub](https://github.com/thorvg/thorvg/)

### Inferences
- A Hydra delegate is a plugin loaded into hosts that already ship their own copies of common libraries. Large dependencies with their own symbol surface (Skia) or their own GPU runtime (wgpu, Dawn) raise the risk of symbol and version clashes; small static, namespace-private dependencies are much safer.
- JIT code generation (Blend2D/AsmJit) may be restricted in hardened-runtime hosts on macOS; Blend2D's portable pipeline is the fallback but loses its speed advantage. This was not verified.
- **[BK]** Blend2D builds with CMake and depends on AsmJit; Skia has no official CMake build and its API is not stable between milestones; Cairo depends on pixman and builds with Meson. Unverified in this session.

### Gaps
- No verified binary sizes or build times for Skia, Blend2D, ThorVG, Rive or Vello.
- No information on how each library behaves when statically linked into a plugin inside Houdini/Maya (symbol visibility, allocator conflicts).

---

## 8. Published stroke-rendering benchmarks

### Takeaway
Blend2D is consistently the fastest CPU rasteriser in the published comparisons, including stroke tests, and Vello's GPU stroke expansion handles about 120k input stroke segments (2.7M output lines) in roughly 20 ms on an M1 Max. No benchmark was found that covers variable-width or stylised strokes, or line counts in the millions per frame for a line-drawing workload.

### Cited Findings
- Blend2D's own benchmark (`bl_bench`, Blend2D 0.11.4, AMD Ryzen 7950X, Linux, 512×600 PRGB32, render calls per millisecond for shape sizes 8×8 → 256×256), solid SrcOver:
  - StrokeRoundU single-thread: 474, 248, 201, 144, 122, 96.0
  - StrokeRoundU 4 threads: 1241, 695, 576, 434, 367, 283
  - StrokeRectA 4 threads: 3846, 3311, 2642, 1928, 1129, 664
  - StrokeWorld (complex path) single-thread: 11.2 – 12.9; 2 threads: 15.8 – 18.9; 4 threads: 26.7 – 34.9
  - Multi-threading can be slower than single-thread for tiny shapes (FillRectA 8×8: 15845 at 2T vs 32852 at ST)
  - Only the Blend2D rows were read (page is 637k characters); the comparison rows for AGG, Cairo, Qt, Skia and JUCE were not extracted — [blend2d.com/performance](https://blend2d.com/performance.html)
- ctx project "2D software rasterizer tournament" (last updated 2026-07-05, AMD Ryzen AI 7 445 locked at 2.0 GHz, clang; includes many stroke tests such as StrokeRect, StrokeLine, StrokePoly). First-place counts: Blend2D 259, ctx 61, cairo 3, Qt6 1. Only four libraries tested; no AA-quality assessment — [ctx.graphics/performance](https://ctx.graphics/performance/)
- Linebender (July 2025, Apple M1 Pro): Blend2D "still the clear winner"; vello_cpu second in many tests, often beating Skia and Cairo, especially on larger geometry; multithreading (2T/4T/8T) helps most with large curved geometry and gradient/pattern paints. The numbers are in a linked chart, not the text, and x86 SIMD was not yet supported then — [Linebender blog](https://linebender.org/blog/tmil-19/)
- Vello GPU stroke expansion, full renders on Apple M1 Max at 2088×1600: waves.svg 3.09 ms; mmark-120k 19.86 ms; Ghostscript Tiger 1.69 ms; long dashed path 25 ms including CPU dashing (9 ms GPU) — [arXiv 2405.00127](https://arxiv.org/html/2405.00127v2)
- Vello primitive counts: mmark-70k = 70,000 input segments → 1,577,705 lines or 1,162,117 arcs; mmark-120k = 120,000 → 2,709,013 lines or 1,994,946 arcs; long dash = 503,304 input segments → 1,672,561 lines (butt caps) — [arXiv 2405.00127](https://arxiv.org/html/2405.00127v2)
- Vello stroke-expansion stage alone: under 1.5 ms for all Nehab timing scenes on all GPUs tested except the mobile Mali-G78 (which is ~14× slower than M1 Max); arcs instead of lines can halve execution time — [arXiv 2405.00127](https://arxiv.org/html/2405.00127v2)
- Rive vs Skia vs Impeller: only an informal 2023 community comparison exists; no formal published numbers were found. Rive's repository contains path-drawing benchmarks (`tests/bench/draw_pls_path.cpp`) without published results — [rive-cpp bench source](https://skia.googlesource.com/external/github.com/rive-app/rive-cpp/+/196a386b7e320f96f980f3a1b0a162f3ed67a590/tests/bench/draw_pls_path.cpp)

### Inferences
- Scaling the Blend2D figures naively: a few hundred to a few thousand small stroke calls per millisecond per thread means roughly 0.5–4 million simple stroke calls per second on a multi-core desktop CPU. One million short strokes per frame is therefore seconds, not milliseconds, on the CPU — acceptable for final frames, not for interactive use. This is an extrapolation from different shapes and sizes, not a measurement.
- Vello's mmark results show a GPU can stroke and rasterise on the order of 10⁵ segments within an interactive frame, which supports a GPU path for viewport mode at our lower target (100k segments), while several million segments per frame will need culling/LOD or will fall below interactive rates.
- All published benchmarks use constant-width, solid or simple-gradient strokes. Our per-vertex width/colour, stamps and priority trimming are outside what any of them measure.

### Gaps
- Cross-library stroke numbers (Skia, Cairo, AGG vs Blend2D) from the Blend2D page were not extracted.
- No 2026 benchmark including vello_cpu 0.5 on x86, Skia Graphite, ThorVG 1.x or Rive was found.
- No benchmark of instanced-quad line renderers at 10⁶ segments with analytic AA was found.

---

## 9. Build-vs-buy assessment: adopt one engine, combine two, or build a custom stroke rasteriser?

### Takeaway
The evidence points to building a purpose-specific stroke renderer in two back ends that share one stroke-geometry stage (an instanced, analytic-AA GPU path through Hgi for the viewport and a custom CPU coverage rasteriser writing float buffers for final frames), and limiting third-party code to narrow helpers. No surveyed engine covers the required stroke features, and the most capable ones add the heaviest integration risk.

### Cited Findings
- Required features missing from the engines: Skia's variable-width stroker is only a sample — [Skia source](https://skia.googlesource.com/skia/+/main/tools/viewer/VariableWidthStrokerSlide.cpp); Vello's stroker is constant-width with CPU-side dashing — [arXiv 2405.00127](https://arxiv.org/html/2405.00127v2); Blend2D has only 8-bit formats — [Blend2D imaging docs](https://blend2d.com/doc/group__bl__imaging.html)
- Per-point style cannot be expressed per path in SVG, so even a vector-export-capable engine does not solve export for us — [Blender manual, Freestyle SVG Exporter](https://docs.blender.org/manual/en/4.1/addons/render/render_freestyle_svg.html)
- Sustainability signals: Blend2D states it "cannot be maintained nor developed without funding" — [blend2d.com](https://blend2d.com/); Skia is mid-transition from Ganesh to Graphite with open questions on native backends — [skia-discuss](https://groups.google.com/g/skia-discuss/c/SfbHl0M42cY); Vello CPU is at 0.5.0 and "still under active development" with breaking-prone APIs — [docs.rs vello_cpu](https://docs.rs/crate/vello_cpu/latest)
- The technique that matches our feature list (variable radius, stamps by arc length, instanced quads, no geometry shaders) is published and reproducible — [Ciallo tutorial, Vanilla](https://shenciao.github.io/brush-rendering-tutorial/Basics/Vanilla/), [Stamp](https://shenciao.github.io/brush-rendering-tutorial/Basics/Stamp/)
- Production line renderers already use their own stroke drawing (brush stamping in Pencil+, mesh strips in Freestyle), not a 2D vector library — [PSOFT docs](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html), [Blender commit](https://developer.blender.org/rBd8b00a3bf5c170c60e33a10c660820b35e2ec0a8)
- Hosts differ in whether they accept Hgi resources or need CPU-mapped buffers, so the CPU path is mandatory regardless — [Blender commit 34f94a0](https://developer.blender.org/rB34f94a02f37005210f629f04635c457d98ff5f91)

### Inferences
- **Recommendation: build, in two back ends, with a shared front end.**
  - Shared stroke-geometry stage (ours): arc-length parameterisation, width and colour profiles, dash evaluation, priority-based trimming and overlap cutting, chaining. Output is a list of segments with per-vertex radius, colour, arc length and stroke/priority IDs. Vector export also reads from this stage.
  - Interactive back end (ours, GPU): instanced trapezoid/capsule per segment with analytic distance-based AA, dashes and stamps evaluated in the fragment shader from arc length, written against Hgi so it runs on Metal, Vulkan and GL 4.1 and shares the host device. Self-overlap handled per stroke (stencil or max-blend into a coverage target per priority layer).
  - Final-frame back end (ours, CPU): deterministic scanline/sparse-strip coverage rasteriser with float accumulation, per-sample priority/ID resolution to avoid conflation, a selectable pixel filter, linear-light float output, and tile clipping for 8K+.
- **Why not adopt one engine:** every candidate would be used only as a polygon filler after we have done the hard part (stroke expansion with variable width, colour, dashes, trimming) ourselves, while still imposing its limits: 8-bit output (Blend2D), a second GPU device and no GL backend (Graphite, Vello GPU), a Rust toolchain and unstable API (Vello), or content-playback orientation (Rive, ThorVG).
- **Why not "one engine per mode":** two engines mean two AA models and two stroke expanders, so viewport and final frame would not match, and neither removes the need for our own geometry stage.
- **Where buying still makes sense (optional, narrow):**
  - Clipper2 [BK, Boost licence] for polygon union/offset when expanding strokes to outlines for export and for geometric overlap cutting.
  - A PDF writer (Cairo's PDF surface or Skia's SkPDF) only if PDF export is required; SVG can be written directly. Cairo is the lighter dependency but is LGPL/MPL [BK]; Skia is permissive but heavy.
  - Blend2D or vello_cpu as a reference rasteriser in tests (compare our coverage output against theirs on constant-width strokes), not as a runtime dependency.
- **Main cost of building:** we own correctness of joins, caps, short segments and AA; mitigations are the published references (Nehab, Kilgard, Levien & Uguray, Ciallo, Rougier) and the fact that our input is polylines, which removes most curve-offsetting difficulty.
- **Fallback if schedule forces a shortcut:** prototype the final-frame mode on vello_cpu's f32 pipeline or Skia CPU raster by feeding them our expanded outline polygons, accepting constant per-polygon colour and their conflation behaviour, then replace with the custom rasteriser.

### Gaps
- This recommendation is not backed by a prototype; the cost of a custom CPU rasteriser reaching Blend2D-class speed is unknown, and the user's brief ranks correctness above speed.
- Whether vello_cpu can output float and how well it handles millions of small polygons per frame is unknown; if both are favourable it becomes a stronger candidate for the final-frame filler.
- Rive's and ThorVG's stroke capabilities were not verified in detail, so their exclusion rests on their documented content-playback focus rather than a feature-by-feature check.
- Licence texts were taken from project pages and search summaries, not from licence files.
