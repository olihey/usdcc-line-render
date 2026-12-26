# Line stylization controls, drafting/illustration conventions, and line priority / overlap / trimming algorithms (state: Dec 2026)

Reading notes for the report writer:

- "Cited Findings" are things I read in a fetched page or a search-result snippet this session. Items marked *(snippet)* come from a search summary, not a full page read, and are weaker.
- docs.blender.org returned HTTP 403 for every direct fetch, and several standards (ISO 128, ASME Y14.2) are paywalled. Facts about those that I only know from prior knowledge are listed under "Gaps" as **[prior knowledge, not re-verified]**. Treat them as probably right but unconfirmed.
- Everything under "Inferences" is my own reasoning or recommendation, not a sourced convention.

---

## 1. Technical drawing standards (ISO 128, ASME Y14.2, architectural) and how CAD systems remove overlapping lines

### Takeaway
Drafting standards give a ready-made default for the priority system: when lines coincide, visible > hidden > cutting-plane > center, and the lower line is simply not drawn where it coincides (it reappears only where it extends past the winner). Dash geometry is defined as multiples of the line width (dash 12d, gap 3d, long dash 24d). CAD tools do not solve overlap with exact arrangements; they use tolerance-based duplicate/overlap removal (AutoCAD OVERKILL, Rhino Overlap) and it is a known pain point.

### Cited Findings

**Line precedence (coincident lines)**
- Precedence order from secondary sources summarising ASME Y14.2: visible (object) lines, then hidden lines, then cutting-plane lines, then center lines; one source puts break, dimension/extension and section lines below center lines. Where a centerline and a cutting-plane line coincide, the cutting-plane line usually wins because it is drawn heavier *(snippet)* — [Machinery's Handbook Pocket Companion via GlobalSpec](https://www.globalspec.com/reference/68262/203279/standards-for-drawings)
- "Visible lines take precedence over all other lines"; "Hidden lines take precedence over center lines"; "Center lines have lowest precedence" — [NPTEL, Conventions used for lines](https://archive.nptel.ac.in/content/storage2/courses/112103019/module2/lec16/3.html)
- When a visible and a hidden line fall in the same place, only the visible line is shown. When a hidden line and a centre line coincide, only the hidden line is shown, and "the centre line will be shown only if it is extending beyond the length of the hidden line." This is exactly a cut-the-lower-priority-line rule — [NPTEL](https://archive.nptel.ac.in/content/storage2/courses/112103019/module2/lec16/3.html)
- The current ASME edition visible in search was Y14.2-2014 (only table of contents/preview accessible) — [ANSI webstore preview](https://webstore.ansi.org/preview-pages/ASME/preview_Y14-2_2014_w_CPRT.pdf)

**Hidden-line junction and crossing rules (these are per-discipline, and they conflict)**
- "At the intersection of a hidden and visible line, the hidden line will straddle the visible line." Drawing the hidden line touching the visible line "implies that the hidden line is above, rather than below the visible line." — [TPUB drafting manual, Hidden Lines](https://draftingmanuals.tpub.com/14276/css/Hidden-Lines-Cont-140.htm)
- Where two hidden lines at different depths cross, "the hidden line representing the uppermost edge remains intact" and the lowermost one "is split by the upper hidden line." This is a depth-ordered knockout gap between two lines of the same type — [TPUB drafting manual](https://draftingmanuals.tpub.com/14276/css/Hidden-Lines-Cont-140.htm)
- Engineering-drawing rules: leave a gap wherever a hidden-line dash would form a continuation of a visible line; hidden lines should intersect to form 'L' or 'T' corners (dashes meet at the corner); a hidden line should preferably jump a visible line; parallel hidden lines should be staggered *(snippet)* — [NIMI CITS Engineering Drawing, p.37](https://nimi.co.in/cits_ebooks/ED_MECHANICAL/files/basic-html/page37.html)
- Architectural practice differs: adjoining hidden lines must touch each other at corners and also touch a solid line they meet; a gap at that junction can be read as meaningful geometry *(snippet)* — [NKBA drafting conventions](https://elearning.nkba.org/topics/drafting-conventions-line-types-symbols-and-techniques/)

**ISO 128 line widths and dash proportions**
- ISO 128-2:2022 (edition 2) is the current general line-conventions part; it superseded ISO 128-2:2020, which had consolidated the older parts. Clause 5 covers line width, deviation in width and configuration of lines — [ISO 128-2:2022 catalogue page](https://www.iso.org/standard/83355.html)
- Line-element lengths are multiples of line width d: dashes 12d, gaps 3d, long dashes 24d, spaces 18d, dots ≤ 0.5d; the table is valid for semi-circular and squared line ends *(snippet from the Indian adoption of ISO 128-20:1996)* — [IS 10714 (Part 20):2001](https://law.resource.org/pub/in/bis/S01/is.10714.20.2001.pdf)
- Technical-pen width series attributed to ISO 128: 0.10, 0.13, 0.18, 0.25, 0.35, 0.50, 0.70, 1.0, 1.4, 2.0 mm; the proportional series keeps drawings legible when reduced or enlarged between ISO paper sizes — [Wikipedia, Technical pen](https://en.wikipedia.org/wiki/Technical_pen)

**Architectural line-weight hierarchy**
- A three-tier example for a plan: 0.70 mm for cut elements, 0.35 mm for elements seen beyond, 0.18 mm for surface lines. Anything the cut plane passes through gets the heaviest line on the sheet; elements beyond the cut step down in weight as they recede *(snippet)* — [learnarchitecture.net, Architectural line weights](https://learnarchitecture.net/articles/39292-architectural-line-weights.html)
- Section-cut profiles are the heaviest lines and may be filled with a tone (poché); in elevation there is no cut, so depth drives weight; the ground line is the heaviest; quoting Ching, the greater the vertical drop between surfaces, the heavier the line; objects above the cut plane are omitted or shown dashed *(snippet)* — [University of Memphis drawing standards](https://memphis.edu/architecture/docs/drawing.standards.pdf)

**CAD implementations**
- AutoCAD OVERKILL removes duplicate geometry and overlapping lines, arcs and polylines, and combines partially overlapping or contiguous ones. It has a numeric tolerance, and "ignore" switches for Color, Layer, Linetype, Lineweight, Thickness, Transparency, Plot style and Material that decide whether two objects are allowed to be merged — [Autodesk, Delete Duplicate Objects dialog](https://help.autodesk.com/cloudhelp/2021/ENU/AutoCAD-LT/files/GUID-A9927B3C-7C30-43FB-B6A9-29843B35001C.htm); [-OVERKILL command](https://help.autodesk.com/cloudhelp/2018/ENU/AutoCAD-LT/files/GUID-0916FE53-F816-4C40-AA5E-5E8CBFD7F73F.htm)
- OVERKILL fails on nearly-collinear lines with a tiny angle difference, i.e. it has no usable angle tolerance — [Autodesk forum](https://forums.autodesk.com/t5/autocad-forum/overkill-not-working-objects-end-to-end-with-tiniest-possible/m-p/8436981)
- Rhino Make2D options: Tangent edges; Hidden lines (drawn on separate Hidden layers); Scene silhouette ("draws object silhouettes with a heavier line weight"); Clipping plane intersections; Viewport rectangle; Group output; object properties from input objects or by output layers. Documented limitations: intersections between interpenetrating objects are not generated, and "silhouettes that nearly overlap another curve in the view may end up on the wrong layer" — [Rhino 8 Make2D help](https://docs.mcneel.com/rhino/8/help/en-us/commands/make2d.htm)
- Rhino has no built-in overlap cleanup in Make2D. A new **Overlap** command (Rhino BETA, discussed Dec 2025 – May 2026) finds duplicate and overlapping linework within a distance: modes WholeCurves (curve fully covered by others) and Segments (partially overlapped sub-sections); `OverlapDistance` default 0.001; filters Color, PrintColor, Layer, Linetype, LinetypeScale, PrintWeight (each Ignore/On) to restrict which objects may be compared; a Delete option was added 2 March 2026. It works on the current camera projection. It started with lines/polylines and added arcs, circles and NURBS later; users still reported missed overlapping arcs on 8 May 2026. No angle tolerance is described — [McNeel forum, Overlapping Geometry Cleanup](https://discourse.mcneel.com/t/rhino-beta-feature-overlapping-geometry-cleanup/215871)
- SolidWorks treats tangent edges (fillet-to-face transitions) as their own class with per-view display choices: Visible, Use font (phantom linetype), Removed, and Hide ends — [SolidWorks 2017 help](https://help.solidworks.com/2017/English/solidworks/sldworks/c_tangent_edge_display_overview.htm); [SolidWorks 2025 help](https://help.solidworks.com/2025/English/SolidWorks/Sldworks/c_tangent_edge_display_overview.htm)

### Inferences
- The drafting precedence rule is a "cut", not a "paint over": the lower line is absent where it coincides and present where it extends beyond. That supports making *cut* the default overlap mode for a technical preset, with key order visible > hidden > section/cutting-plane > center > the rest.
- Three separate crossing behaviours appear in the drafting sources and should be separate options: (a) dashes of two hidden lines meet at L/T corners, (b) a hidden line starts with a gap when it continues a visible line, (c) the farther of two crossing lines is broken (knockout). (a) and (b) are dash-phase rules, (c) is a geometric gap.
- "Tangent edge" and "scene silhouette" are edge classes we need in addition to silhouette/crease/border, since both SolidWorks and Rhino expose them as separately styled.
- Since line elements are defined in multiples of d, the dash pattern should by default scale with stroke width, with an independent pattern-scale multiplier on top.

### Gaps
- I could not read ISO 128-2:2022 or ASME Y14.2 themselves. **[prior knowledge, not re-verified]**: ISO 128 numbers basic line types 01 (continuous) to 15; mechanical drawings (ISO 128-24, now folded into 128-2) use sub-types such as 01.1 continuous narrow, 01.2 continuous wide (visible edges), 02.1 dashed narrow (hidden edges), 04.1 long-dashed dotted narrow (center lines), 04.2 long-dashed dotted wide (cutting planes), 05.1 long-dashed double-dotted narrow (adjacent parts); wide:narrow is 2:1 in mechanical drawings and narrow:wide:extra-wide is 1:2:4 in construction drawings; short dashes are 6d; ISO 128-20 says dashed/chain lines should preferably meet at a dash and dotted lines at a dot, and that parallel lines should be at least 0.7 mm apart; ASME Y14.2 uses two widths, thick 0.6 mm and thin 0.3 mm.
- **[prior knowledge, not re-verified]** AutoCAD variables relevant to our design: `LTSCALE` (global dash-pattern scale), `CELTSCALE` (per object), `PSLTSCALE` (paper-space scaling), `PLINEGEN` (dash pattern continuous through polyline vertices vs. restarted so each segment starts and ends on a dash), `HALOGAP` (gap shown where a line passes behind another in hidden-line views), `OBSCUREDLTYPE`/`OBSCUREDCOLOR` (style of hidden lines).
- I found no documentation of the actual algorithms used by AutoCAD, Revit, SolidWorks or Onshape for hidden-line overlap removal; Revit and Onshape were not covered at all.
- The exact Y14.2 clause wording on precedence is unverified; all precedence statements are from secondary sources that agree with each other.

---

## 2. LEGO building-instruction look

### Takeaway
The LDraw data model already encodes the look: authored hard edges (type 2), view-dependent "optional" edges for curved surfaces (type 5), and a per-colour edge colour. The feature that off-the-shelf LDraw renderers lack, and that the official look has, is an outline around only the *group silhouette* of the parts added in the current step. That requires group-level silhouette classification, not per-edge colouring.

### Cited Findings
- LDraw line type 2 is a line between two points: `2 <colour> x1 y1 z1 x2 y2 z2`. It is normally drawn in colour 24 ("edge colour") — [LDraw file format spec](https://library.ldraw.org/documentation/ldraw-file-format/ldraw-file-format-specification)
- LDraw line type 5 (optional line): `5 <colour> x1 y1 z1 x2 y2 z2 x3 y3 z3 x4 y4 z4`. Points 1–2 are the line, 3–4 are control points; the line is drawn only if the projections of the two control points lie on the same side of the projected line through points 1–2. Purpose: outline the edges of curved surfaces. Same colour rules as type 2 — [LDraw file format spec](https://library.ldraw.org/documentation/ldraw-file-format/ldraw-file-format-specification)
- Colour 16 is the "main/current colour" inherited from the referencing line; colour 24 is the "complement/edge colour" defined per colour in the colour definition; "the complement of the complement of colour X is not necessarily colour X" — [LDraw file format spec](https://library.ldraw.org/documentation/ldraw-file-format/ldraw-file-format-specification)
- LPub3D has a "High Contrast" stud style intended to match the LEGO look: studs are rendered with black cylinders and parts with black edge lines; black parts get white lines *(snippet)* — [Working with LPub3D, LEGO stud style display](https://sites.google.com/view/workingwithlpub3d/advanced-lessons/lego-stud-style-display)
- In official instructions "only the edge of 'the block of last step parts' is highlighted" (Milan Vančura); stud edges are not highlighted. Colouring every edge of new parts does not reproduce this. 2D compositing of a separate edge render "cannot work in generic case" because hidden edges of new parts show through; a correct solution needs visible-line determination in the renderer. A one-pass hack via per-part edge colours gives all edge lines the same width — [LDraw forum thread 18740](https://forums.ldraw.org/thread-18740.html)
- BrickLink Studio's Instruction Maker has a "New Parts Highlight": parts and submodels added in the step get a coloured outline, with an enable checkbox, a colour and a thickness (global setting only) — [Studio help, New Parts Highlight](https://studiohelp.bricklink.com/hc/en-us/articles/5627936266135)
- LDView draws edge lines as OpenGL lines with thickness in screen pixels; `-EdgeThickness=<value>` is officially supported for 1–5 px *(snippet)* — [LDraw forum post 49883](https://forums.ldraw.org/post-49883.html)
- A forum participant recalls that official instructions used a special edge colour for black parts so they read as black rather than dark grey; edge and surface colours are tuned in ldconfig.ldr *(snippet, anecdotal)* — [LDraw forum thread 24238](https://forums.ldraw.org/thread-24238.html)

### Inferences
- Line classes needed for this look: (1) authored hard edges (LDraw type 2 → our "forced edge" USD encoding), (2) smooth-surface silhouettes (type 5 is precisely a per-edge silhouette test using the two adjacent face apexes, so our mesh silhouette detection reproduces it), (3) per-part-instance outline, (4) group outline for an arbitrary prim set ("parts added this step").
- Style controls implied: edge colour derived from the surface material (lookup table or a function such as "darken fill, but lighten if fill is near black"), uniform screen-space width, no hidden lines, a second wider coloured outline for a named group, drawn above the regular edges.
- The LDraw type-5 test works without face normals and without adjacency, which makes it a cheap fallback for imported LDraw-derived USD assets that carry the control points.

### Gaps
- I found no authoritative analysis of the official LEGO rendering style (line widths in print, whether part silhouettes are heavier than interior edges, exact edge colour rules). The description above rests on hobbyist forum posts and tool documentation.
- The LDraw colour-definition page returned 404. **[prior knowledge, not re-verified]**: `0 !COLOUR <name> CODE <n> VALUE <#rgb> EDGE <#rgb or code> [ALPHA a] [LUMINANCE l] [CHROME|PEARLESCENT|RUBBER|MATTE_METALLIC|METAL|MATERIAL …]`, so each colour carries an explicit edge colour.
- Whether Studio's highlight is a true group silhouette or an image-space outline, and whether it appears in exported PDFs, is not documented in what I found.

---

## 3. Manga / anime / comic line-art conventions

### Takeaway
The production convention, as stated by PSOFT (the vendor of the dominant anime line tool), is that line weight encodes distance, light direction, volume and softness, with outlines slightly heavier than interior lines and tapered stroke ends. The concrete ratios are small (about 1.3 : 0.9 px), and the two recurring production problems are flicker of screen-space tapers and lines clumping into black at distance.

### Cited Findings
- Manga and illustration use line weight to convey distance, light direction, volume and softness: lines on farther objects are thinner; interior lines are thinned to emphasise the silhouette; lines on lit surfaces are thinner and lines in shadow thicker; lines on a sphere can swell to suggest roundness while cube corners are thinned to suggest hardness — [PSOFT tutorial "アニメ調CGの作り方 第9回"](https://www.psoft.co.jp/jp/product/tutorial/pencil/animestyle9/)
- Example values from that tutorial: outline 1.3 px with all other lines 0.9 px; or base 1.0 px with hair, eye area and inner shoe lines 0.9 px and the nose bridge 1.1 px — [PSOFT tutorial](https://www.psoft.co.jp/jp/product/tutorial/pencil/animestyle9/)
- 入り抜き (tapered start/end) is produced with "Stroke Size Reduction" (ストローク サイズ減衰), a curve over the stroke's length relative to the Size value. Caveat: it is computed in screen space, so thickness can flicker across animation frames; for stable results a Size Map (thickness painted on geometry) is used instead — [PSOFT tutorial](https://www.psoft.co.jp/jp/product/tutorial/pencil/animestyle9/); [Pencil+ 4 Line Set reference](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html)
- Outline-vs-interior depends on object boundaries: a collar modelled as part of the jacket is an "Object" (interior) line and thins out; detaching it into its own object makes it a thicker outline. Pencil+ "Merge Groups" does the opposite, treating several objects as one for outline detection — [PSOFT tutorial](https://www.psoft.co.jp/jp/product/tutorial/pencil/animestyle9/); [Pencil+ 4 Line Set reference](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html)
- Density: dense lines draw the eye, and 3D geometry creates unintended density (shoes, faces). Remedies are thinning selected edges and distance-based Size Reduction with start distance, end distance and a curve, which "prevents distant objects from being filled in by lines". Line sets and edge types can also be animated on/off as a level-of-detail device — [PSOFT tutorial](https://www.psoft.co.jp/jp/product/tutorial/pencil/animestyle9/)
- Line "boiling" control: Pencil+ Line Animation has `Animate` (changes the brush random seed), `Interval` (frames between seed changes) and `Apply in Motion Only` (re-seed only when the objects move or deform) — [Pencil+ 4 Line Set reference](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html)
- 色トレス (colour trace): the main-line colour is changed to a colour derived from the adjacent fill so the line blends with the paint *(snippet, illustration-software asset description)* — [Clip Studio Assets](https://assets.clip-studio.com/en-us/detail?id=1465806). Pencil+ implements the 3D equivalent as per-material "Replace Line Color", switchable per edge type (Outline, Object, Intersection, Smoothing Boundary, Material ID Boundary, Selected Edge, Normal Angle, Wireframe) — [Pencil+ Material Line Functions](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Material_Line_Functions.html)
- Lines inside transparent objects: per material, "Draw Hidden Lines as Visible Lines" (useful for objects inside glass) and "Draw Hidden Lines of Targets as Visible Lines" / "Mask Hidden Lines of Targets" with object and material lists — [Pencil+ Material Line Functions](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Material_Line_Functions.html)
- Western comic inking guidance (tutorial-grade sources that broadly agree): thicker lines in the foreground and thinner in the background; thicker on shadow sides and where two objects meet or overlap, thinner where light hits; outlines slightly heavier than interior detail lines. One source argues instead for uniform line width for readability, so variation is a style choice, not a rule *(snippets)* — [Jesse Hamm, Comic-Con Toucan "Inking tips"](https://www.comic-con.org/toucan/carousel-023-inking-tips/); [Clip Studio, line art hints](https://www.clipstudio.net/how-to-draw/archives/163108); [Clip Studio Tips, line weight](https://tips.clip-studio.com/en-us/articles/3772)
- Ink pooling (ink blobs where lines meet) is called out by PSOFT as an effect better done in compositing (Pencil+ 4 Line for After Effects) than in the 3D renderer — [PSOFT tutorial](https://www.psoft.co.jp/jp/product/tutorial/pencil/animestyle9/)

### Inferences
- Modulation sources needed for this look: arc length (taper), camera distance, N·L or shadow mask (thicker in shadow), object-boundary class (outline vs interior vs object-to-object), per-material colour, and a painted per-vertex width primvar (the stable alternative to screen-space taper).
- A "silhouette group" concept is required twice over: Pencil+ Merge Groups for anime, and the step-highlight outline for LEGO. It should be one mechanism.
- Random seed should be a time-sampled or frame-quantised parameter (hold for N frames) so wobble can run "on twos" independently of the render frame rate.
- Broken lines in highlights can be built from the same lighting modulation by letting width or alpha reach zero; I found no source naming it as a separate feature.

### Gaps
- I did not find CGWORLD articles or studio talks that give explicit rules for 色トレス in 3D pipelines, pen characteristics (G-pen vs maru-pen), speed/focus lines or screentone conventions. The Clip Studio documentation I reached only describes brush-size dynamics by pressure, tilt, velocity and random ([Clip Studio manual](https://help.clip-studio.com/en-us/manual_en/240_brushes/Customizing_brush_tools.htm)), and a community asset notes that its built-in start/end taper cannot force the middle of a stroke thinner.
- No source found for hatching/cross-hatching as a line-renderer feature in anime production; that is covered only by the NPR literature.

---

## 4. Stroke style parameter taxonomy across tools, and a consolidated schema

### Takeaway
The tools converge on the same four layers: which edges (classification and selection), how they are chained into strokes, stroke geometry modifiers, and appearance, each driven by a small set of modulation sources. Pencil+ has the richest production-proven stroke set; CSS Fill-and-Stroke Level 3 has the best-defined dash adaptation model; Cinema 4D has the most explicit controls for which objects count as occluders and outline groups.

### Cited Findings

**Pencil+ 4 Line (PSOFT)**
- Edge types per line set, each optionally with "Specific Brush Settings": Outline (with Open Edge, Merge Groups), Object (with Open Edge), Intersection (with Self-Intersection), Smoothing Boundary, Material ID Boundary, Selected Edge, Normal Angle (min/max), Wire. Visible Lines and Hidden Lines are two tabs with identical parameters and independent values — [Pencil+ 4 Line Set reference](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html)
- Brush: Blend Mode, Amount, Color, colour Map with Map Opacity, Size (px), Size Map with Amount, Stretch, Angle. Line size is Absolute (pixels) or Relative (scales with render size, based on 640×480). Also Over Sampling, Antialiasing, Offscreen Distance (margin for thick lines), Random Seed, Line Set ID 1–8 for separate output — [Pencil+ 4 Line Set reference](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html)
- Brush Detail, brush shape: Brush Type (Normal / Multiple / Simple), brush Map and Map Opacity, Stretch, Angle, Groove and groove Number, and for Multiple brushes point Size, Antialiasing, Horizontal/Vertical Space, each with a Random variant — [Pencil+ Brush Details](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_BrushDetail.html)
- Brush Detail, stroke: stroke type Normal / Rake (angle follows direction) / Random; Full or Dashed with Length and Space in pixels, each with Random; Random Size; Extend and Random Extend (overshoot past the edge end, px); Line Copy and Random Line Copy (multi-stroke); Normal Offset, X Offset, Y Offset with Random variants; Line Split Angle (vertex angle below which edges join into one stroke); Min Line Length (shorter strokes are not drawn); Line Link Length (pixel distance within which strokes at the same coordinates are combined); Line Direction; Loop Direction — [Pencil+ Brush Details](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_BrushDetail.html)
- Brush Detail, modulation: Distortion (Map, Map Amount, Amount, Cycles, Phase, each with Random); Stroke Size Reduction curve (width along stroke); Stroke Alpha Reduction curve (opacity along stroke); Color Range in RGB or HSV (random colour variation) — [Pencil+ Brush Details](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_BrushDetail.html)
- Distance modulation: Size Reduction and Alpha Reduction by distance to the camera or to an object, via shareable Reduction Settings — [Pencil+ 4 Line Set reference](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html)
- Pencil+ 4 Line for Blender lists EPS and PLD vector file output for lines — [PSOFT, Line functionality overview](https://www.psoft.co.jp/en/product/pencil/blender/function/)

**Blender Freestyle**
- Geometry modifiers confirmed: Backbone Stretcher (adds Backbone Length at both ends), Tip Remover (removes Tip Length at both ends), Guiding Lines (replaces a stroke by the straight line between its ends), Blueprint (circular, elliptical or square contour strokes; recommended together with splitting by 2D angle or length) *(snippets)* — [Blender 2.79 manual, Freestyle geometry modifiers](https://docs.blender.org/manual/en/2.79/render/freestyle/parameter_editor/line_style/modifiers/geometry.html)
- Property modifiers confirmed: Along Stroke; Distance from Camera / Distance from Object (maps distance to a value range); Crease Angle (only affects segments that have the crease nature); Curvature 3D (radial curvature of the underlying surface); Calligraphy (thickness only; thickness depends on stroke orientation, mimicking a broad flat pen) *(snippets)* — [Blender 2.79 manual, Freestyle property modifiers](https://docs.blender.org/manual/nb/2.79/render/freestyle/parameter_editor/line_style/modifiers/properties.html)

**Blender Line Art (Grease Pencil)**
- "Allow Overlap": lets an edge have multiple overlapping types and creates a separate stroke for each type. Chaining "Image Threshold": chains end points of short segments when their 2D distance is within the threshold. "Angle Splitting": splits a chain at sharp turning points. "Remove Doubles": merge-by-distance when loading geometry, with an internal threshold *(snippets, wording varies by version)* — [Blender 3.5 manual, Line Art modifier](https://docs.blender.org/manual/en/3.5/grease_pencil/modifiers/generate/line_art.html)
- Grease Pencil stroke modifiers that post-process Line Art output include Dot Dash, Envelope, Length, Outline, Simplify (Generate group), Noise, Smooth, Thickness (Deform), Opacity (Color); most share filters by Layer, Layer Pass, Material, Vertex Group and a Custom Curve *(snippets)* — [Blender 4.2 manual, Grease Pencil modifiers](https://docs.blender.org/manual/en/4.2/grease_pencil/modifiers/introduction.html)

**Cinema 4D Sketch and Toon**
- Line types: Outline ("an object's unhidden contour lines"), Folds ("edge between a front and rear polygon"), Overlaps (silhouette lines that overlap the mesh), Creases (non-smoothed edges), Angle (min–max range), Border (edges belonging to one polygon), Material (edges of a material's polygon selection), Edges, Intersections, Triangulation, Motion (lines along the direction of motion), Contour (lines of equal angle or height), Isoparms, Splines, Particles — [Maxon, Sketch and Toon Lines](https://help.maxon.net/c4d/en-us/Content/html/VPTOONUP-OUTLINEMAT_GROUP_LINE.html)
- Separate materials for Default Visible and Default Hidden lines, per line type if wanted; leaving a slot blank disables those lines — [Maxon, Sketch and Toon Lines](https://help.maxon.net/c4d/en-us/Content/html/VPTOONUP-OUTLINEMAT_GROUP_LINE.html)
- Scope controls with modes Self / Children / Hierarchy / Project / Objects for: Hidden Cull (which objects can hide a line), Outline Culling (which objects merge into one outline) and Intersections — [Maxon, Sketch and Toon Lines](https://help.maxon.net/c4d/en-us/Content/html/VPTOONUP-OUTLINEMAT_GROUP_LINE.html)

**CSS Fill and Stroke Level 3 (editor's draft; the most complete open stroke model)**
- `stroke-width`; `stroke-align: center | inset | outset`; `stroke-linecap: butt | round | square`; `stroke-linejoin: [crop | arcs | miter] || [bevel | round | fallback]`; `stroke-miterlimit` (initial 4); `stroke-dasharray`; `stroke-dashoffset`; `stroke-opacity`; layered paint via `stroke-color`, `stroke-image`, `stroke-position`, `stroke-size`, `stroke-repeat` — [CSS Fill and Stroke Module Level 3](https://drafts.csswg.org/fill-stroke-3/)
- `stroke-dash-corner: none | <length>`: paints a dash of that length centred at each vertex (at path ends for open paths); the pattern then repeats separately on each segment between corner dashes — [CSS Fill and Stroke Module Level 3](https://drafts.csswg.org/fill-stroke-3/)
- `stroke-dash-justify: none | [stretch | compress] || [dashes | gaps]`: adjusts the pattern to repeat a whole number of times; stretch uses a factor between 1 and 2, compress between 0 and 1; if neither is given the smaller adjustment is used; the target length is the whole subpath, or each segment between corner dashes — [CSS Fill and Stroke Module Level 3](https://drafts.csswg.org/fill-stroke-3/)

**Adobe**
- Illustrator has an "align dashes to corners and path ends, adjusting lengths to fit" stroke option (no scripting API as of 2022) — [Adobe Community](https://community.adobe.com/t5/illustrator-discussions/script-api-for-stroke-align-dashes-to-path-corners/td-p/12689425). InDesign exposes the same idea as StrokeCornerAdjustment: none, dashes, gaps, or dashes and gaps *(snippet)* — [InDesign DOM](https://developer.adobe.com/indesign/dom/api/s/StrokeCornerAdjustment)

### Inferences

Recommended consolidated schema (my synthesis; names are suggestions):

| Layer | Parameters |
|---|---|
| **Classification filters** | edge type bitmask: silhouette/contour, outline (object or group silhouette), border/open edge, crease (angle range), tangent/smooth edge, material boundary, primvar/UV/smoothing boundary, authored (forced) edge, intersection (inter-object, self), section/clip-plane cut, suggestive contour/ridge/valley (optional), wire/all edges, curves prims. Visibility layer: visible, hidden depth index range (quantitative invisibility), "seen through transparent", "seen in reflection". Scope: prim path / collection, material binding, purpose, instance. Scope modes for occluders and for silhouette grouping (self, hierarchy, collection, scene). |
| **Chaining and selection** | chain across edge types yes/no, across objects yes/no (Pencil+ "Weld Edges Between Objects"), split angle, split at material boundary, split by 2D length, min stroke length, min/max chain count, link distance, direction rule, loop direction, sort key |
| **Geometry** | base width + units (pixels, points/mm at output scale, world units); width profile along arc length (curve or preset), start/end taper length and shape; alignment centre/inside/outside; offset (normal, x, y); extension/overshoot and tip removal; simplification, smoothing, resampling, polygonisation, guiding-line replacement; multi-stroke copies; wobble/distortion (amplitude, frequency, phase, map) |
| **Appearance** | colour, alpha, blend mode; gradient along stroke and across stroke; colour from fill (colour trace: function of surface colour, or per-material override); brush/texture stamp and along-stroke texture with stretch-or-tile mapping; caps (butt, round, square, tapered), joins (miter, round, bevel) and miter limit; dash array, dash offset, dash caps, pattern scale (relative to width or absolute), corner alignment, justify mode, phase policy on split; halo/knockout width |
| **Modulation sources** (each can drive width, alpha, colour, dash scale via a remap curve) | arc length (absolute and normalised), camera depth, distance to an object, view angle (N·V), 2D tangent direction (calligraphy), surface curvature, crease angle, lighting (N·L, shadow mask, isophote distance), material/prim attribute, vertex primvar (painted width or colour), noise (seeded, frame-quantised), time |
| **Compositing/priority** | priority integer per line set; overlap mode (see section 6); draw order; per-line-set output ID / AOV; vector export layer |

- Things the brief did not list that the tools all have and that I recommend supporting: caps, joins and miter limit; stroke alignment inside/outside; overshoot/extension and tip removal; min stroke length; multi-stroke copies; width units and render-size-relative scaling; separate visible and hidden style blocks per line set; per-edge-type style override inside a line set; occluder and outline-group scope; random seed with hold interval; off-screen margin for wide strokes; per-line-set ID output.

### Gaps
- **[prior knowledge, not re-verified; docs.blender.org blocked]** Freestyle full lists. Colour/alpha/thickness modifiers: Along Stroke, Crease Angle, Curvature 3D, Distance from Camera, Distance from Object, Material, Noise, Tangent, plus Calligraphy for thickness. Geometry modifiers: 2D Offset, 2D Transform, Backbone Stretcher, Bézier Curve, Blueprint, Guiding Lines, Perlin Noise 1D, Perlin Noise 2D, Polygonization, Sampling, Simplification, Sinus Displacement, Spatial Noise, Tip Remover. Strokes panel: chaining Plain or Sketchy (with rounds) and Same Object; splitting by min/max 2D angle, 2D length, material boundary and a split pattern D1 G1 D2 G2 D3 G3; sorting by distance from camera, 2D length or projected X/Y; selection by min/max 2D length and chain count; caps butt/round/square; dashed line D1 G1 D2 G2 D3 G3. Thickness position centre / inside / outside / relative. Line-set selection by visibility (visible, hidden, QI range), edge types (silhouette, border, crease, ridge & valley, suggestive contour, material boundary, contour, external contour, edge mark), face marks and collection. Current manual: [Freestyle line style modifiers](https://docs.blender.org/manual/en/latest/render/freestyle/view_layer/line_style/modifiers/index.html).
- **[prior knowledge, not re-verified]** Blender Line Art also has edge types Contour / Silhouette / Individual Silhouette, Loose, Crease, Material Borders, Edge Marks, Intersections, Light Contour and Cast Shadow; occlusion level start/end; material mask bits; collection intersection masks; and a geometry option "Overlapping Edges as Contour" for coincident edges (for example after Edge Split) that otherwise produce wrong occlusion. Current manual: [Line Art modifier](https://docs.blender.org/manual/en/latest/grease_pencil/modifiers/generate/line_art.html).
- Illustrator's variable-width profiles, gradient along/across stroke and brush types (calligraphic, scatter, art, pattern, bristle) were not confirmed from Adobe documentation this session; the PDF/SVG 2 stroke model was not fetched (CSS Fill-and-Stroke 3 is a superset in intent, but it is still a draft and not widely implemented).

---

## 5. NPR literature on stylization, density control and line weight

### Takeaway
The literature offers two density mechanisms worth supporting: a running image-space density that lets later (lower-priority) strokes be omitted or restyled once an area is already busy, and geometric clustering that replaces bundles of near-parallel lines with one line. Both interact directly with the priority order, because they need strokes processed most-important-first.

### Cited Findings
- Freestyle's model: build a view map of all relevant support lines and their topological arrangement, then procedurally select, chain or split lines before creating strokes and assigning attributes; density control strategies let strokes be adapted or omitted to avoid clutter — [Grabli et al., Programmable Rendering of Line Drawing from 3D Scenes, TOG 29(2), 2010](https://history.siggraph.org/?p=123112); [Grabli et al., Programmable Style for NPR Line Drawing, EGSR 2004](https://diglib.eg.org/items/88315464-4d5b-43d1-a17b-bdf954f9fc64)
- Two density measures: the *a-priori density* is computed on the complete arrangement of lines of the view and measures the visual complexity of the potential drawing; the *causal density* measures the spatial complexity of the current state of the drawing as strokes are added, allowing clutter control through omission or stylization. They support uniform simplification or spatially varying "indication" — [Grabli, Durand, Sillion, Density Measure for Line-Drawing Simplification, Pacific Graphics 2004](https://doi.ieeecomputersociety.org/10.1109/PCCGA.2004.1348362); [MIT CSAIL abstract](https://publications.csail.mit.edu/abstracts/abstracts05/fredo3/fredo3.html)
- Geometric clustering: lines are grouped at a single scale ε using a symmetric-Hausdorff-style criterion (an "ε-group"); each group is replaced by one new line whose thickness can reflect the cluster's mean thickness — [Barla, Thollot, Sillion, Geometric Clustering for Line Drawing Simplification, 2005](https://history.siggraph.org/wp-content/uploads/2023/01/2005-Talks-Barla_Geometric-Clustering-for-Line-Drawing-Simplification.pdf)
- Shesh & Chen (Eurographics 2008) target simplification that stays efficient under zooming and animation by building a hierarchy, avoiding a full recomputation when ε changes *(snippet; the link is a paper that discusses it, not the original)* — [PKU-hosted PDF](https://cfcs.pku.edu.cn/baoquan/docs/20180622140918569247.pdf)
- Isophote distance: stroke thickness at a contour point is set to the image-space distance to the nearest isophote, clamped to a range, which gives thicker lines on the side facing away from the light and tapering toward lit regions — [Goodwin, Vollick, Hertzmann, NPAR 2007](https://www.dgp.toronto.edu/~todd/isophote)
- Haloed lines: when a line passes in front of another, the farther line gets a gap as if an opaque halo surrounded the nearer line; when lines are closer than the gap size the gaps merge and the result approaches full hidden-line elimination. Note the third author is Stein, not Stone — [Appel, Rohlf, Stein, SIGGRAPH 1979](https://history.siggraph.org/?p=104577)
- Temporal coherence of stylized silhouettes on animated models is the subject of Kalnins et al. 2003 — [Coherent Stylized Silhouettes, SIGGRAPH 2003](https://gfx.cs.princeton.edu/pubs/Kalnins_2003_CSS/kalnins2003css.pdf). Self-similar line artmaps (SLAM) add flexibility to brush-path parameterization *(as described in a later paper by the same author)* — [Bénard et al. 2012](https://gfx.cs.princeton.edu/pubs/Benard_2012_ASC/Benard_2012_ASC.pdf)
- The standard reference for contour extraction, visibility and stylization as a whole is Bénard & Hertzmann, "Line Drawings from 3D Models: A Tutorial", Foundations and Trends in CG&V 11(1-2), 2019 — [arXiv 1810.01175](https://arxiv.org/abs/1810.01175)

### Inferences
- Recommended density controls, in order of value: (1) distance/size-based width and alpha reduction (cheap, used in production); (2) min stroke length and per-line-set screen-size thresholds (LOD); (3) causal density: rasterise accepted strokes into a low-resolution coverage buffer in priority order and omit, thin or fade a stroke whose footprint already exceeds a density threshold; (4) ε-clustering of near-parallel strokes as an optional final-frame feature.
- Causal density and overlap trimming can share one pass: both walk strokes from highest to lowest priority and test against what has already been accepted.
- Isophote distance is a principled way to implement "thicker on the shadow side"; a cheaper approximation is a remap of N·L at the stroke's surface point.
- Haloed lines are the same operation as the drafting "upper line intact, lower line split" rule and as our knockout gap, so one implementation serves both technical and illustrative looks.

### Gaps
- I could not open the full text of the 2010 Freestyle paper, so the exact formulation of causal density (kernel, scale, thresholds) is not recorded here.
- Eisemann et al. 2008, "Stylized vector art from 3D models with region support", did not surface in search. **[prior knowledge, not re-verified]**: it extends the view-map approach with region (fill) extraction so that output is layered vector art with both strokes and filled regions.
- The Bénard & Hertzmann tutorial PDF exceeded the fetch size limit, so its treatment of planar-map robustness, chaining and coherent stylization is not summarised from the source.

---

## 6. Algorithms and data structures for overlap detection, priority and trimming

### Takeaway
No surveyed tool implements width-aware trimming of a lower-priority stroke under a higher-priority one; they offer either one-type-per-edge selection (Freestyle-style nature merging, Blender without "Allow Overlap", Pencil+ line-set priority), exclusive/inclusive combine (Cinema 4D), or tolerance-based dedup of finished 2D linework (OVERKILL, Rhino Overlap, vpype). The feature in the brief therefore needs to be designed, and should be split into a stable topological stage (same or coincident 3D edges) and a 2D geometric stage (different edges that happen to project onto each other).

### Cited Findings

**How existing tools decide which line wins**
- Pencil+: line sets higher in the list take precedence over those below; a material's line set placed above an object's line set overrides it for that material, and this can also be used to suppress specific edges — [Pencil+ 4 Line Set reference](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html). With multiple Line nodes, lines lower in the list are drawn on top *(snippet)* — [Pencil+ 4 Line for Blender reference](https://docs.psoft.co.jp/plb400w/en/4.0.6/reference/Line_LineSet.html)
- Pencil+ "Line Link Length": pixel distance within which strokes at the same coordinates are combined — [Pencil+ Brush Details](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_BrushDetail.html)
- Pencil+ "Mask Hidden Lines of Other Line Sets": hidden lines from other line sets are obscured by objects in this set (per-material variant: "Mask Hidden Lines of Targets") — [Pencil+ 4 Line Set reference](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html)
- Blender Line Art: by default an edge yields one stroke; "Allow Overlap" lets an edge have multiple overlapping types and creates a separate stroke for each *(snippet)* — [Blender 3.5 manual, Line Art](https://docs.blender.org/manual/en/3.5/grease_pencil/modifiers/generate/line_art.html)
- Cinema 4D Sketch and Toon "Combine": None (each line type separate, on its own layer), All (types sharing a material combined on one layer), Exclusive (keep only lines that do not overlap between enabled types), Inclusive (keep only lines present in more than one type) — [Maxon, Sketch and Toon Lines](https://help.maxon.net/c4d/en-us/Content/html/VPTOONUP-OUTLINEMAT_GROUP_LINE.html)
- Rhino Make2D resolves by layer assignment only and can misassign: silhouettes that nearly overlap another curve may land on the wrong layer — [Rhino 8 Make2D help](https://docs.mcneel.com/rhino/8/help/en-us/commands/make2d.htm). A McNeel developer attributed "duplicate" Make2D curves to the tolerance used to decide whether two curves are distinct: a not-quite-vertical surface projects to a very thin quadrilateral rather than a line *(snippet; exact thread not confirmed)* — [McNeel forum](https://discourse.mcneel.com/t/make2d-question/59811)

**Post-hoc 2D dedup tools**
- AutoCAD OVERKILL and Rhino Overlap: distance tolerance only, plus property filters that decide which objects may be merged; both have documented failures on near-collinear or arc cases (see section 1) — [Autodesk](https://help.autodesk.com/cloudhelp/2021/ENU/AutoCAD-LT/files/GUID-A9927B3C-7C30-43FB-B6A9-29843B35001C.htm); [McNeel forum](https://discourse.mcneel.com/t/rhino-beta-feature-overlapping-geometry-cleanup/215871)
- vpype `linemerge`: joins lines whose endpoints are within tolerance (default 0.05 mm); may reverse a stroke; when several endpoints qualify, a straight continuation is preferred, otherwise the closest. `linesort`: greedy reorder to minimise pen-up travel, optional two-opt pass. `linesimplify`: tolerance 0.05 mm. `splitall`: explode to segments, intended to be followed by `linemerge`. `reloop`: randomise the seam of closed paths. `filter`: by min/max length and closedness. There is no built-in dedup command — [vpype reference](https://vpype.readthedocs.io/en/latest/reference.html)
- vpype `deduplicate` plugin: removes overlapping lines; `-t/--tolerance` (default 0.01 mm, "max distance between points to consider them equal"); `-k/--keep-duplicates` moves removed lines to a separate layer — [LoicGoulefert/deduplicate](https://github.com/LoicGoulefert/deduplicate)
- vpype `occult` plugin: removes lines occluded by polygons, treating the last geometry in the file as on top (painter's order); `-k` keeps occluded lines on separate layers. It does not remove common lines between open paths, only against closed polygons — [abey79/occult](https://github.com/abey79/occult); [Fablab Chemnitz wiki](https://wiki.stadtfabrikanten.org/books/fablab-chemnitz/page/occult-plugin-hidden-superimposed-line-removal)

**Robust arrangement machinery**
- CGAL 2D Arrangements: inserting a curve that intersects existing curves "requires the application of nontrivial geometric algorithms"; constructing arrangements with limited-precision numbers works only under severe restrictions, and the examples rely on exact predicates or arbitrary-precision numbers. Point location strategies include naive, walk, landmark and trapezoidal RIC (expected logarithmic query). An extension stores history records linking arrangement edges to their originating curves — [CGAL Arrangement_on_surface_2 manual](https://doc.cgal.org/latest/Arrangement_on_surface_2/index.html)
- GEOS provides a snap-rounding noder that computes a rounded, fully noded arrangement from a set of segment strings, with intersections detected at full precision *(snippet from a GEOS commit message)* — [geos-commits, Aug 2020](https://lists.osgeo.org/pipermail/geos-commits/2020-August/003265.html)

### Inferences

**Recommended design (my proposal, not a sourced method).**

*Stage A, topological merge in object space (stable under animation):*
1. One record per mesh edge with a bitmask of all natures it satisfies (silhouette, crease, border, material boundary, authored, …). Resolve to one style by nature priority, unless the line set asks for one stroke per nature (Blender's "Allow Overlap" behaviour).
2. Weld coincident edges from different prims or instances by hashing quantised endpoint positions in world space (tolerance relative to scene scale), so shared edges of abutting parts (the LEGO case) become one record with several owners and a merged nature mask.
3. Resolve line-set membership by line-set priority, as Pencil+ does.

*Stage B, 2D geometric overlap after projection and visibility:*
1. Flatten strokes to polylines carrying per-vertex arc length on the parent chain, depth, width and a priority key. Broad phase with a uniform grid or R-tree over segment bounds inflated by the largest half-width plus tolerance.
2. Classify each candidate pair by the angle θ between tangents. Near-parallel (θ ≤ θtol, for example 5–10°): overlap candidate. Otherwise: crossing.
3. Overlap trimming, width-aware: a point p on the lower-priority stroke is removed when its distance to the higher stroke's centreline is ≤ max(w_hi, w_lo)/2 + ε, with widths evaluated locally from the width profiles. This covers both "wide light line showing around a thin dark line" and "dashes of the lower line showing through". Treat a dashed or semi-transparent higher line's footprint as solid for this test.
4. Accumulate removed parts as intervals in the lower stroke's arc-length parameter; union them, close gaps shorter than g_min, drop remainders shorter than l_min, then subtract. Parameter intervals work unchanged for polylines and flattened curves.
5. Crossings: optional knockout on the lower-priority (or farther) stroke of length w_hi/|sin θ| + 2·halo, centred on the intersection; this is the haloed-line / drafting "lower line is split" rule.
6. Alternative formulation for steps 3–5: buffer the higher stroke to a polygon of half-width w_hi/2 + halo and clip lower strokes against it as open paths, then use θ to decide whether a removed span is an overlap trim or a crossing gap.
7. Process strokes in descending priority so each stroke is tested only against already accepted strokes; this is the same loop as causal density (section 5).

*Priority key* (lexicographic, each term user-overridable): explicit line-set or prim priority integer; visibility class (visible before hidden layer 1 before layer 2 …); edge-type rank (preset per look, for example the drafting order, or section cut > outline > silhouette > border > crease > material > intersection); depth (nearer wins); width (wider wins); stable id as tie-break.

*Per line-set-pair modes:* overlap = `drawOver` (z-order only) | `cut` | `merge` (one stroke, union of natures, winner's style) | `keepBoth`; crossing = `none` | `haloGap(width)`. Painting order stays ascending priority regardless, so `drawOver` remains meaningful.

*Robustness and coherence:* work in fixed-point output coordinates with snap rounding; express tolerances in output pixels; when the winning stroke is opaque, pull the cut end back under the winner by about half a pixel so anti-aliasing does not open a hairline gap, and cut exactly when it is not opaque. Stage B interval ends move from frame to frame, so prefer Stage A wherever the overlap is topological, and apply hysteresis (g_min, l_min) in Stage B.

- A full exact arrangement (CGAL-style) is the right tool for region/fill extraction and for planar-map visibility, but for stroke-vs-stroke priority the tolerance-based interval approach is the better fit, because the overlaps we care about are "within a stroke width", not exact coincidences.
- Plotter/laser output needs a final pass that is independent of styling: dedup (cut mode with zero width tolerance), `linemerge`-style joining preferring straight continuation, then travel-minimising sort.

### Gaps
- I could not confirm from source how Freestyle merges coincident view edges or how Blender Line Art picks the single type for an edge when "Allow Overlap" is off (priority order of edge types). Both need a source-code read.
- **[prior knowledge, not re-verified]** CGAL's arrangement traits report overlapping sub-curves explicitly and `Arr_consolidated_curve_data_traits_2` unions the data attached to overlapping curves, and its aggregate insertion is a Bentley–Ottmann-style sweep. The fetched part of the manual did not reach those sections. Clipper2 supports clipping open paths against closed polygons, which is what step 6 needs; not checked this session.
- The `deduplicate` plugin's internal algorithm is not documented in its README.
- No source found describing width-aware trimming in any shipping line renderer; the absence is based on the documentation I could reach (Pencil+, C4D, Blender snippets, Rhino, AutoCAD), not on an exhaustive review.

---

## 7. Dashes and tapers when a stroke is trimmed or split

### Takeaway
There is no single correct behaviour; the sources define three distinct dash policies (continuous phase, restart per piece, fit/justify per piece with corner dashes) and the drafting rules add a topological one (start with a dash at a junction, start with a gap when continuing a visible line). All should be selectable. For tapers, the only sourced guidance is that screen-space tapers flicker, which argues for evaluating profiles on the untrimmed parent chain.

### Cited Findings
- Corner-anchored dashing: `stroke-dash-corner` paints a dash centred on each vertex (and at the ends of open paths) and restarts the pattern on each segment between them — [CSS Fill and Stroke Module Level 3](https://drafts.csswg.org/fill-stroke-3/)
- Fitted dashing: `stroke-dash-justify` stretches (factor 1–2) or compresses (factor 0–1) dashes, gaps or both so the pattern repeats a whole number of times over the subpath or over each between-corner segment — [CSS Fill and Stroke Module Level 3](https://drafts.csswg.org/fill-stroke-3/)
- The same behaviour exists in Illustrator ("align dashes to corners and path ends, adjusting lengths to fit") and InDesign (corner adjustment: none, dashes, gaps, dashes and gaps), with the documented side effect that dashes differ in length on sides of different lengths — [Adobe Community](https://community.adobe.com/t5/illustrator-discussions/script-api-for-stroke-align-dashes-to-path-corners/td-p/12689425); [InDesign DOM](https://developer.adobe.com/indesign/dom/api/s/StrokeCornerAdjustment)
- Drafting rules that act on dash phase: hidden lines form L and T corners with dashes meeting; leave a gap where a hidden dash would continue a visible line; parallel hidden lines are staggered *(snippet)* — [NIMI CITS Engineering Drawing, p.37](https://nimi.co.in/cits_ebooks/ED_MECHANICAL/files/basic-html/page37.html). A hidden line straddles a visible line it crosses rather than touching it — [TPUB drafting manual](https://draftingmanuals.tpub.com/14276/css/Hidden-Lines-Cont-140.htm)
- Dash lengths defined relative to line width (12d dash, 3d gap) *(snippet)* — [IS 10714 (Part 20):2001](https://law.resource.org/pub/in/bis/S01/is.10714.20.2001.pdf)
- Pencil+ dashes are defined in pixels with random length and spacing, and its along-stroke width curve is screen-space, which can flicker in animation; the stable alternative is a geometry-space Size Map — [Pencil+ Brush Details](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_BrushDetail.html); [PSOFT tutorial](https://www.psoft.co.jp/jp/product/tutorial/pencil/animestyle9/)
- Freestyle offers a "split pattern" in the chaining stage as well as a dashed-line pattern at draw time, i.e. dashes can either be real separate strokes (each then gets its own taper and modifiers) or a paint-time pattern *(prior knowledge for the parameter names; the manual's recommendation to combine Blueprint with splitting is confirmed)* — [Blender 2.79 manual, Freestyle geometry modifiers](https://docs.blender.org/manual/en/2.79/render/freestyle/parameter_editor/line_style/modifiers/geometry.html)

### Inferences
Recommended options (my proposal):

- `dashPhase`: 
  - `continuous`: lay the pattern out on the untrimmed parent chain and then cut; pieces can start or end mid-dash. Most stable under animation, best for manga and for long hidden edges interrupted by many crossings.
  - `restart`: each piece starts at pattern offset 0. Simple, but produces crowded stubs on short pieces.
  - `fit`: per piece, scale gaps (default) or dashes so a whole number of periods fits and the piece begins and ends on a dash (or half-dash). This is the drafting look.
  - `cornerAnchored`: as `fit`, with a dash centred on every corner above the split angle.
- `dashStart` rule for the technical preset, derived from topology: begin with a dash where the piece ends at an L or T junction; begin with a gap where the piece is the collinear continuation of a visible piece.
- Dash pattern scale: default proportional to stroke width (ISO style), with an absolute override and a global multiplier (the LTSCALE role). Stagger option for parallel hidden lines by offsetting phase per stroke.
- Minimum piece handling: if a trimmed piece is shorter than one dash, either draw it solid or drop it (ties in with l_min in section 6).
- Dashes as geometry vs. as paint: offer both, as Freestyle does. Geometry dashes can each carry caps and tapers; paint dashes are cheaper and keep one width profile across the whole stroke.
- `taperOnCut`:
  - `parentProfile` (default): width profile is evaluated on the parent chain's parameter, so a trim produces a hard cut with the chosen cap. Correct when the cut end is hidden under the winning stroke, and temporally stable.
  - `retaper`: remap the profile onto each piece, so every piece has its own in/out taper. Appropriate when the cut is visible, for example a line ending at an occluder or a halo gap in a manga style.
  - `taperAtVisibleCutsOnly`: retaper only ends created by occlusion or halo gaps, hard-cut ends created by priority trimming.
- Width profiles should be definable both in normalised arc length (0–1) and in absolute length from each end (taper over N pixels or N world units), because normalised profiles change shape when a stroke is split.

### Gaps
- No source states what any shipping tool does with dash phase or width profile specifically after priority trimming, since none of them implements that trimming. The recommendations above are untested design proposals.
- The ISO 128-20 junction clause ("lines should meet at a dash") is prior knowledge only; I could not confirm it from an accessible copy of the standard.
- I did not verify SVG 2's `pathLength` semantics or PDF's dash-phase definition this session; CSS Fill-and-Stroke Level 3 is an editor's draft and its dash-corner and dash-justify properties have open issues (for example the default when neither `dashes` nor `gaps` is given).
