# Separate the gesture from the medium

*The names here are those of the time: the renderer is usdcc NPR now, and attributes start with `npr:`, not `line:`.*

The best direction is a library of data-only styles over one small, classical stroke engine. It needs no neural network, and no fluid solver to begin with. The research shows that a drawn look comes from two parts that hardly depend on each other. The first is the gesture: how the path wobbles, how the weight changes, how lines end, and how often they are drawn. The second is the medium: how the mark touches paper. The gesture can be exported exactly to SVG, rests on published recipes, and matters most at the 1 to 4 pixel widths this renderer draws today. The medium can be covered by three mark models: contact with a paper height field for pencil, charcoal, chalk and crayon; a strip of individual bristles for brush, sumi-e and oil; and closed formulas for the dark rim and pigment of watercolour. Example-based work adds the most useful extra step, which is to turn a scanned sheet of strokes into a small repeating texture plus a few statistics. Learned brushes are a poor fit: the closest one is covered by two patents listed as active, and the best-known neural brush may not be used commercially. I recommend building the gesture layer first, prototyping the pencil against real scans at the same time, and treating wet simulation as a later experiment that may fail. None of the methods below was run for this research, and the patent remarks are findings, not legal advice.

**How to read the evidence.** Unless marked, a cited source was read in the relevant part. "Abstract only" and "extract only" mean that just that much was seen, so the claim is a lead and not a verified fact. "Inference" marks a conclusion drawn by the research notes or by this report. Statements about the renderer come from its README and source code.

## Ribbons are the baseline, and three ideas go furthest beyond them

A textured ribbon bends artwork along a path. Skeletal strokes did this in 1994, with anchors that keep the ends undistorted, and they already had to deal with the ribbon folding over itself at sharp corners ([Hsu & Lee 1994](https://static.aminer.org/pdf/PDF/000/593/480/drawing_and_animation_using_skeletal_strokes.pdf)). Most products add a second standard technique: a small shape stamped densely along the path, multiplied by a grain image, and driven by pressure curves ([Krita](https://docs.krita.org/en/reference_manual/brushes/brush_settings/texture.html), [Procreate](https://help.procreate.com/procreate/handbook/brushes/brush-studio-settings), [Clip Studio Paint](https://help.clip-studio.com/en-us/manual_en/810_subtools/T.htm)). Both are worth having, but neither explains why a drawn line looks drawn.

Three ideas go further and suit a renderer that already knows the whole path.

**The line may leave its own path.** WYSIWYG NPR stores a stroke as a base path plus a list of offsets, each with a position along the path and a sideways displacement. The list may run backwards and may contain gaps, so it can describe loops, overdrawing and interruptions, which a width function on a ribbon cannot. New lists are made from three or four example strokes with a small Markov model ([Kalnins et al. 2002](https://gfx.cs.princeton.edu/pubs/Kalnins_2002_WND/wnpr-final.pdf)). A 2025 paper brings this up to date: from one short styled curve it builds a graph of displacement pieces and walks through it at random, without visible repeats, on curves of up to 369,400 points. It takes about 0.5 s with a cached graph ([Minarčík et al. 2025](https://dcgi.felk.cvut.cz/~sykorad/Minarcik25-CAG.pdf)). The output stays a curve, so it stays vector.

**The mark is a contact between two surfaces.** In this view, a pencil line is the part of a rough paper that the tip reaches at a given pressure. That explains, without any texture, why light strokes are grainy, why pressed ones are smooth and why the valleys of the paper stay white ([Sousa & Buchanan 2000](https://ires.cpsc.ucalgary.ca/publ/papers/2000/refs/Costa%20Sousa%20%26%20Buchanan%20'00.pdf)).

**The tool has a state that changes along the line.** A brush can be a row of bristles, each with its own ink that runs out. This was described as early as 1986 ([Strassmann, known here from slides about the paper](https://www.sambuz.com/doc/hairy-brushes-ppt-presentation-699975)). A pencil tip can be about 1,000 points that wear down as they touch the paper, so the line slowly widens ([US 2011/0249007, abandoned application](https://patents.google.com/patent/US20110249007A1/en)). Because the length of every line is known beforehand, the place where the ink runs out can be chosen instead of simulated.

| Family | What it gives | Cost | What it cannot do | Fit |
|---|---|---|---|---|
| Ribbon with artwork ([Hsu & Lee](https://static.aminer.org/pdf/PDF/000/593/480/drawing_and_animation_using_skeletal_strokes.pdf)) | Any drawn shape along a path | Low | Folds at tight corners, stretches on long lines | As a fallback, with strokes split at corners |
| Offset list ([Kalnins 2002](https://gfx.cs.princeton.edu/pubs/Kalnins_2002_WND/wnpr-final.pdf)) | Wobble, loops, gaps, overdraw | Very low | Knows nothing about ink or paper | **Yes, first.** Pure vector |
| Curve by example ([Minarčík 2025](https://dcgi.felk.cvut.cz/~sykorad/Minarcik25-CAG.pdf)) | A user's own hand from one sample curve | About 0.5 to 2 s in the paper | Dashes; depends strongly on scale; may cross itself | Yes, later. No code was found |
| Stamps, or their integral ([tutorial](https://shenciao.github.io/brush-rendering-tutorial/Basics/Stamp/)) | Soft tips, airbrush, dotted grain | Length ÷ spacing × tip area | Piles up on the inside of bends (inference) | Yes, as a continuous integral |
| Paper contact without state ([Durand 2001](https://graphics.cs.yale.edu/sites/default/files/strokes.pdf), [Kalnins 2002](https://gfx.cs.princeton.edu/pubs/Kalnins_2002_WND/wnpr-final.pdf)) | Pencil, chalk, crayon, dry ink | One evaluation per pixel | True layering, smudging, erasing | **Yes, the core of the dry media** |
| Paper with state, wearing tip, crayon wax ([Sousa 2000](https://ires.cpsc.ucalgary.ca/publ/papers/2000/refs/Costa%20Sousa%20%26%20Buchanan%20'00.pdf), [Rudolf 2005](https://people.scs.carleton.ca/~mould/papers/crayon-cgf.pdf)) | Layers, wear, smearing | 0.1 to 4 s per crayon stroke on a 2.4 GHz Pentium 4 | Order-free drawing; vector output | Final frames only, if it shows |
| Bristle strip ([Strassmann, slides](https://www.sambuz.com/doc/hairy-brushes-ppt-presentation-699975); [Krita's hairy brush](https://github.com/KDE/krita/blob/master/plugins/paintops/hairy/hairy_brush.cpp), GPL, study only) | Streaks, splitting, ink running out | Bristles × steps (inference) | Bleeding | **Yes, the core of the brushes** |
| Closed formulas for watercolour ([Curtis 1997](https://www.cs.princeton.edu/courses/archive/fall00/cs597b/papers/curtis97.pdf), [Bousseau 2006](http://artis.imag.fr/Publications/2006/BKTS06/watercolor.pdf), [Montesdeoca 2017](https://dr.ntu.edu.sg/server/api/core/bitstreams/81a53675-526a-4be8-bb80-34bea86e872b/content)) | Dark rim, granulation, dry brush, pigment variation | One evaluation per pixel | Real flow, backruns | **Yes** |
| Drying in stroke space | Rims that conserve pigment, pooling | Estimated 3.2 million cell updates per 1,000 px of line | Bleeding between lines | Experiment. **No prior work found** |
| Wet tiles at contacts ([public/pen](https://github.com/public/pen) is the nearest) | Lines that bleed into each other | A solver, but only near contacts | Stay calm in animation | Experiment, final frames |
| Scanned strokes, matched in pieces ([RealBrush 2013](https://gfx.cs.princeton.edu/pubs/Lu_2013_RPW/Lu_2013_RPW.pdf)) | Real media with every irregularity | 0.5 to 1 s per stroke | Self-crossing strokes; small path changes swap the sample | Still images only |
| Chunk copying ([StyleBlit 2019](https://ar5iv.labs.arxiv.org/html/1807.03249)) | A scanned texture without optimisation | About 10 frames per second at 1 megapixel on one CPU core | Regular patterns; **lines are not discussed** | Yes, second step. Untested on lines |
| Inverse brush design ([Chen et al. 2026](https://igl.ethz.ch/projects/2DGS-vectorization/Paper.pdf)) | A brush measured from a scan | 6.4 to 10.7 s per clean image on an RTX 3090 | Nothing at run time: it is an authoring tool | **Yes, offline** |
| Learned strokes on 3D lines ([Neural Strokes 2021](https://ar5iv.labs.arxiv.org/html/2110.03900)) | One artist's width, offset and texture from one drawing | Run time not reported | Random choices; animation not addressed | No, because of the patents |
| Neural and diffusion brushes ([NeuBE](https://github.com/nv-tlabs/brushstroke_engine), [StrokeDiff](https://arxiv.org/html/2603.01103v1)) | Rich raster texture | GPU | Vectors; frame coherence is not shown | No |
| 3D tufts and paint fluids ([WetBrush 2015](https://wanghmin.github.io/publication/chen-2015-wgb/Chen-2015-WGB.pdf)) | Full painting behaviour | Up to 2 million particles on a GPU | Pay off when the path is already known (inference) | No |

The inverse-design result deserves attention, because it says how little data a style needs. Disney's 2026 paper reconstructs textured line art with a Bézier spine, a width polynomial of degree 8, and a repeating opacity texture of only **16 × 32 pixels** ([Chen et al. 2026](https://igl.ethz.ch/projects/2DGS-vectorization/Paper.pdf)). A separate robotics study modelled a real marker with **7 fitted numbers** and beat a neural network on unseen strokes; for a brush the two were about equal ([Spline-FRIDA](https://arxiv.org/html/2412.00597v2)). Both results argue for small classical models with well-measured constants.

Film work adds a fourth idea that is not about texture at all. On *Spider-Man: Across the Spider-Verse*, lines sat in space around the silhouette, "drew on" and "erased off" as a character turned, and could be thinned by light, because lines fixed to the geometry ended up in the wrong place ([befores & afters 2024](https://beforesandafters.com/2024/01/10/giving-spider-man-across-the-spider-verse-that-crucial-hand-made-quality/)). On *Wish*, generating many lines and then erasing most of them proved inefficient ([befores & afters 2023](https://beforesandafters.com/2023/11/22/its-actually-what-an-illustrator-wouldve-done/)). The renderer should therefore make it as easy to drop and shorten lines as to decorate them.

## A plain outline and three mark models cover eight media

The next table is this report's recommendation, built from the sources discussed below it. "Exact" means that SVG can hold the same shape that the picture shows.

| Medium | Recommended technique | Fallback | In SVG | Not in SVG |
|---|---|---|---|---|
| Graphite pencil | Paper contact, bell-shaped density across the line, pressure noise along it | Outline with rough edge and variable opacity per piece | Outline with centreline kept; optional white flecks; optional embedded grain mask | Real grain and layering as clean vectors |
| Charcoal, chalk, pastel | Same contact model, wide soft tip, coarse paper, faint dust halo | A few loose, translucent outlines | Broken outline or flecks | Dust, smudging |
| Wax crayon | Contact with a hard threshold and a tone ceiling | Outline with torn edges | Flecks, outline | Wax layers, smear |
| Ballpoint, fineliner, marker | Outline, plus contact only for ballpoint at light pressure; the marker takes the maximum within a stroke | Plain stroke | Exact for fineliner and flat marker | Ballpoint skips as texture, wet marker edges |
| Nib and brush inking (manga) | Outline with weight rules and end types | Taper only | **Exact** | Nothing essential |
| Sumi-e | Bristle strip with ink load, tip that lags behind in turns | Brush outline with a few dry gaps | A bundle of thin filled shapes, within a shape limit | Bleeding, wet tone |
| Watercolour | Pigment density with dark rim, slow variation, granulation | Translucent outline with a darker, narrower rim | Body and rim as shapes | Granulation, bleeding |
| Oil, impasto | Bristle strip with colour variation and a height output | Dry-brush bundle in two or three tones | Bundle of shapes | Relief, lighting, pick-up |

**Pencil** has the best literature of all media. The recommended model needs no stored paper state for a single stroke. For each pixel, find the position along the line and across it, evaluate the pressure there, and let the paper touch where its height exceeds one minus the pressure, with a soft edge. This is a closed-form reduction of the Sousa and Buchanan steps and is an inference of the notes, not a published method. The simplest published version is a remapping of opacity by paper height, `h·clamp(2a) + (1−h)·clamp(2a−1)`, which was tuned to scans of real crayon and pencil ([Kalnins et al. 2002](https://gfx.cs.princeton.edu/pubs/Kalnins_2002_WND/wnpr-final.pdf)). Darkness should saturate when lines overlap, and paper that is still white should resist more than paper that is already grey ([Lee et al. 2006](https://faculty.digipen.edu/~gherron/references/References/NPR/npar.pdf)). Hardness grades have published composition tables, but the numbers that scale deposit and paper damage by grade are given only as ranges and must be tuned ([Sousa & Buchanan 2000](https://ires.cpsc.ucalgary.ca/publ/papers/2000/refs/Costa%20Sousa%20%26%20Buchanan%20'00.pdf)).

**Charcoal, chalk and pastel** are less well documented. A one-page method photographs paper lit from 12 directions and uses the image that matches the stroke direction as the height field, which gives directional grain at almost no cost ([Murakami et al. 2004](https://history.siggraph.org/wp-content/uploads/2022/12/2004-Talks-Murakami_Surfaces-Paper-Illuminated-Using-Drawings-for-Strokes.pdf)). As printed, its threshold looks reversed, so the sign must be checked. The pastel paper that models dust and two-way pigment exchange was available as an abstract only ([Van Haevre et al. 2007](https://documentserver.uhasselt.be/handle/1942/4048)). No model specific to chalk was found. **Crayon** has a complete recipe with parameters and colours, and its authors call smearing essential ([Rudolf et al. 2005](https://people.scs.carleton.ca/~mould/papers/crayon-cgf.pdf)). Smearing needs stored state, so the first crayon preset will be a simplification.

**Ballpoint, fineliner and pencil** can be told apart by measurement. A forensic study drew lines by robot at controlled force with 30 pens. Pencil darkens almost linearly with force, ballpoint darkens steeply and then saturates, and fluid ink hardly reacts ([Franke & Rose 2004](https://rdg.ext.hitachi.co.jp/iwfhr9/AfterWS/IWFHR9-Proceedings/docs/029_x_franke-Ink-Dep.pdf)). Do not copy its fitted formulas directly: the notes found that they match the paper's own plot only if the force is replaced by the index of the measurement, and one coefficient appears to be misprinted. That correction is the notes' own calculation. For a **marker**, joints within one stroke should not darken, while separate strokes should. Google Ink makes this an explicit setting for self-overlap ([brush_paint.h](https://github.com/google/ink/blob/main/ink/brush/brush_paint.h)).

**Manga inking** needs no medium model. The G-pen's width follows pressure and it is the usual choice for main contours, while school and spoon pens draw uniform lines ([Too Corp.](https://www.too.com/manga/en/inking.html)). Weight, taper and gaps carry the look, and all of them are outlines. This makes it the best medium for a vector-first renderer.

**Sumi-e and brush** strokes need two effects. The tip trails behind the handle in turns, and the hairs split and run dry. For the first there has been a closed formula since 2024: the angle between lag and motion obeys `dα/ds = −sin α / r`, where `r` depends on pressure, with a separate case for turns sharper than 90° ([Robotics 13(6):94](https://www.mdpi.com/2218-6581/13/6/94)). For the second, a study of real brushes explains the white streaks by falling cohesion as ink leaves ([Chu & Tai 2002](https://cse.hkust.edu.hk/VCB/PG02.pdf)). Drawing such strokes from 3D silhouettes has been done, with pressure raised at sharp turns ([Yeh & Ouhyoung](https://scholars.lib.ntu.edu.tw/bitstreams/7363cd93-c48e-4568-9483-163426fffd39/download)). A useful artist control is a single ink load that sets how soon dryness begins ([Jin et al. 2023](https://arxiv.org/pdf/2308.11187v2)).

**Watercolour** is still defined by Curtis's 1997 simulation and its five effects: edge darkening, granulation, dry brush, backruns and glazing ([Curtis et al. 1997](https://www.cs.princeton.edu/courses/archive/fall00/cs597b/papers/curtis97.pdf)). For lines, all but backruns reduce to formulas on the distance to the edge, the paper height and a pigment density (inference). Colour then follows from the density, for example `C − (C − C²)(d − 1)` ([Bousseau et al. 2006](http://artis.imag.fr/Publications/2006/BKTS06/watercolor.pdf)). To look like pigment and not like an outline, the pigment in the rim should be taken from the middle of the stroke, not added on top (inference).

Two steps lead from there to real wetness, and both are proposals of the notes. The first solves the drying **across the stroke only**, on a grid of 16 to 64 cells, independently for each place along the line. Water leaves faster at the edges, pigment follows it outward, and the rim appears without being painted. The grid needs a margin for ink that creeps out of the stroke, and a correction where the line bends tightly. The second step handles lines that touch. Two strokes share no common coordinates, so small canvas tiles of 16 or 32 pixels are simulated around each contact, for a fixed number of steps, and blended back. Between dry strokes, neither is needed: optical layering of the colours is enough, as in Curtis's glazes.

**Oil and impasto** do not need a fluid. A height value written with the colour, with a ridge at both edges, can be lit afterwards. This renderer would deliver the height as an extra output, so that the host can relight it. Picking up colour from what lies underneath is the only part that needs the canvas and a fixed drawing order. It is also where two patents sit, so it should wait.

**Width decides how much of this is visible.** On an A4 sheet shown 1,920 pixels wide, a 0.5 mm pencil line is about 3 pixels across; at 300 dpi it is about 6. This is a calculation, not a source. At 3 pixels, bristles and grain merge into a grey tone, and only weight, ends and wobble remain visible. The one line-scale ink simulation found uses cells of 64 µm for lines under a millimetre ([public/pen](https://github.com/public/pen)). It follows that paper needs a physical size in millimetres, that grain finer than a pixel must be filtered into tone, and that presets for texture need widths of roughly 8 pixels or more to be worth their cost. That threshold is a guess to be tested.

## Gesture, weight and line ends make the hand visible

This layer has the best relation of effect to cost. Every rule here can become vector output.

### A drawn line wobbles slowly, not nervously

A published recipe for sketchy straight lines is four points and two passes. Move both ends inside a small radius, bow the middle by up to 0.5% of the length, displace a point at about 75% of the length, run a spline through them, and **draw it twice** with different random numbers ([Wood et al. 2012](https://openaccess.city.ac.uk/id/eprint/1274/1/wood_sketchy_2012.pdf)). Rough.js adapts it under the MIT licence ([README](https://raw.githubusercontent.com/rough-stuff/rough/master/README.md)). A second model takes the smooth hand movement known from motor research and adds a displacement of up to 5 pixels ([AlMeraj et al. 2009](https://tobias.isenberg.cc/personal/papers/Meraj_2009_AMU.pdf)). Low-frequency wobble reads as a drawn line, and high-frequency noise reads as an error (inference). The order of steps matters too: work on graffiti strokes smooths the outline after the width has been applied, because smoothing the centreline first looks mechanical ([Berio et al. 2019](https://www.doc.gold.ac.uk/autograff/post/papers/Berio-Expressive2019.pdf)).

### Weight should come from the form, but not always

The strongest link between craft and computation is isophote distance. The thickness of a contour equals the width of the dark rim that light from the camera would leave. It grows with focal length and shrinks with depth and with radial curvature, between two limits ([Goodwin et al. 2007](https://www.dgp.toronto.edu/~todd/isophote/npar2007.pdf)). It explains why near things, large forms and shadow sides get heavier lines. It says nothing about creases and borders. One of its authors later wrote that the theory is unvalidated and that viewers notice thickness less than it suggests ([Hertzmann 2021](https://aaronhertzmann.com/2021/05/19/how-to-draw-line-thickness.html)). For hard-edged models, the drafting rule is the better guide: heavy where solid meets void, medium where planes meet, light for shallow steps ([Univ. of Memphis](https://memphis.edu/architecture/docs/drawing.standards.pdf)). A professional inker recommends uniform width as the default ([Comic-Con Toucan](https://www.comic-con.org/toucan/carousel-023-inking-tips/)). Constant width is therefore a real style and not a missing feature.

### The reason a line ends decides its end

Free ends taper, and ends hidden by another object do not ([Hertzmann 2021](https://aaronhertzmann.com/2021/05/19/how-to-draw-line-thickness.html)). The line that passes behind should stop short and fade, and junctions where objects overlap gain weight ([Winkenbach & Salesin 1994](https://www.cin.ufpe.br/~sbm/p91-winkenbach.pdf)). Corners may cross slightly: SketchUp, Archicad, Revit and AutoCAD all offer an extension past the end ([SketchUp](https://help.sketchup.com/en/sketchup/edge-styles), [Archicad](https://help.graphisoft.com/AC/20/INT/AC20Help/Appendix_Settings/Appendix_Settings-158.htm), [Revit](https://help.autodesk.com/cloudhelp/2023/ENU/Revit-DocumentPresent/files/GUID-EFB20F79-5E88-48F9-9F05-117DF0B62345.htm), [AutoCAD](https://help.autodesk.com/cloudhelp/2015/ENU/AutoCAD-Core/files/GUID-08C892BF-D630-4EE2-9259-E6CA012B1AB7.htm)). The extension should be limited relative to the length, or short edges grow whiskers (inference). One warning matters here: if every stroke is smoothed or wobbled on its own, the far line at a T-junction pierces the near one or comes loose from it ([Bénard & Hertzmann](https://arxiv.org/abs/1810.01175)). Hidden ends must stay pinned to the line that hides them.

### More lines and fewer lines are both style

Overdraw can be controlled by a target: how many strokes should cover each stretch of line. Ends are then extended or trimmed at random toward that number ([Active Strokes 2012](https://gfx.cs.princeton.edu/pubs/Benard_2012_ASC/Benard_2012_ASC.pdf)). Density is the opposite problem. Earlier work found that it is enough to remove lines that overlap and also run in the same direction (reported in the [same paper](https://gfx.cs.princeton.edu/pubs/Benard_2012_ASC/Benard_2012_ASC.pdf)). SketchUp drops and fades edges below a share of the screen size ([SketchUp](https://help.sketchup.com/en/style-builder/choosing-effects-widths-and-more-your-strokes)). Where detail belongs was called a research problem in 1994 ([Winkenbach & Salesin](https://www.cin.ufpe.br/~sbm/p91-winkenbach.pdf)), so the renderer should offer a painted or per-prim importance value and not try to guess it.

### What the renderer has and what is missing

| Rule | Data it needs | State in the code today |
|---|---|---|
| Taper, pressure, weight | Width per point | `StrokePoint.width` exists and the rasterizer interpolates it. `joinSegments()` fills in one value, and the SVG writer uses one `stroke-width` per group |
| Taper only at free ends, gap at hidden ones | The reason for each end | `Segment.point` is −1 where a piece ends along its edge, but `Stroke` does not keep that, nor what hides it |
| Near and far weight | Depth with focal length | Depth is on every point |
| Weight from form | Radial curvature | Not carried by segments |
| Weight from the drafting rule | Depth gap behind the line, face angle | The face angle exists on mesh edges but is not carried on; the gap is not measured |
| Stable randomness | A key that survives edits and frames | `Stroke.line` is a running number, so it must not seed anything |
| Clean overlaps | One line where several coincide | Done for SVG only. In a picture, a textured line would be drawn twice where two objects share an edge |

The last row is easy to miss. For plain lines, the rasterizer hides double lines, because it takes the largest coverage among lines of one colour. With grain, wobble or build-up this no longer works, so the steps in `overlap.h` must also run for pictures as soon as a style is more than a flat line.

## Fixed edges can stay still, silhouettes cannot

No method gives a flat drawing, marks that move with the object, and freedom from popping all at once. A well-known survey calls these goals inherently conflicting (extract only: [Bénard et al. 2011](https://diglib.eg.org/handle/10.1111/v30i8pp2367-2386)). A later tutorial calls coherent line styling a recurrent and still mostly open problem ([Bénard & Hertzmann](https://arxiv.org/abs/1810.01175)). The searches found no newer general solution. The practical task is to offer the right choices.

The first split is by type of line. Creases, borders, authored edges and intersections of rigid parts have a place on the model, so their seed and their arc length can hang on it. An outline slides over a smooth surface and has no such place. The standard remedy passes the parameters of last frame's strokes on to this frame's ([Kalnins et al. 2003](https://gfx.cs.princeton.edu/pubs/Kalnins_2003_CSS/kalnins2003css.pdf)). A second method tracks strokes as living 2D curves, but it tears for two or three frames at occlusions and suits organic shapes better than architecture ([Active Strokes 2012](https://gfx.cs.princeton.edu/pubs/Benard_2012_ASC/Benard_2012_ASC.pdf)). Both need the previous frame. That is awkward for farm rendering, where frames are computed in any order (inference).

| Look | In motion | Reason |
|---|---|---|
| Constant width, technical pen, drafting weights | Stable | Nothing random. Weight steps between depth bands need soft transitions |
| Isophote weight | Mostly stable | It follows the form smoothly; the taper at suggestive ends is view-dependent |
| Taper by line length | Flickers when lines split or merge | The length changes from frame to frame |
| Wobble and sketch copies on fixed edges | Stable, or boiling on purpose | The seed can hang on the edge |
| Wobble on silhouettes | Slides or pops without tracking | No fixed place on the surface |
| Page-fixed grain | Lines seem to slide under the texture | The "shower door" effect |
| Bristles, watercolour rim | As stable as the line's length | Ink load depends on length |
| Matched scan pieces | Jumps | A small path change may select another sample ([RealBrush](https://gfx.cs.princeton.edu/pubs/Lu_2013_RPW/Lu_2013_RPW.pdf)) |
| Real wet flow | Least predictable | Small changes grow (inference) |

Judgements in this table without a link are inferences from the sources above. The renderer should offer four choices. **Grain anchor**: paper, stroke or object. **Seed interval**: a new seed every N frames, or never. Pencil+ also has a switch that changes the seed only while the object moves ([Pencil+ Line Set](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html)). **Boil amount**: from zero up, as a strength and not as a switch. **Held frames**: when the animation is on twos, wobble must use the time of the held pose, or lines shiver over a still figure (inference). For a boiling line, it is better to cycle a few fixed variants than to draw new random numbers each time ([Kalnins et al. 2003](https://gfx.cs.princeton.edu/pubs/Kalnins_2003_CSS/kalnins2003css.pdf)).

A more ambitious anchor comes from *Wish*. Its texture hangs on 3D points but always faces the camera, so it belongs to the object in motion and to the paper at rest. It was used in virtually every shot ([Burley et al. 2024](https://cdn.disneyanimation.com/uploads/publications/Dynamic%20Screen%20Space%20Textures%20for%20Coherent%20Stylization.pdf)). That is a good later addition for grain in moving pictures. For wet and dry simulation, frames must not carry state from one to the next, so that every frame can be rendered on its own.

## A style is a small file of numbers, not a program

### What a preset holds

Nearly every brush system that was examined splits into the same groups of controls, although each one names them differently. Google Ink is the best design model: an ordered list of coats, each with a tip and a list of paints of which the first supported one is used, plus versioned stock brushes ([brush_family.proto](https://github.com/google/ink/blob/main/ink/storage/proto/brush_family.proto), [stock_brushes.h](https://github.com/google/ink/blob/main/ink/brush/stock_brushes.h)). It is Apache-2.0 and written in C++. The proposed preset has the following parts.

| Part | Content |
|---|---|
| Identity | Stable id, version, lowest engine version, medium, author, licence, source of every texture |
| Path | Bow, wobble, signed extension, copies, split angle, optional offset list |
| Ends | One rule each for free, corner, hidden and joined ends |
| Weight | Base width, profile along the line, sources (depth, form, light, line type) with limits |
| Coats | One or more marks: `outline`, `contact`, `bristles`, `wash` or `tile`, each with its own flow and grain |
| Paper | Height field, size in millimetres, anchor |
| Build-up | Within a stroke: maximum. Between strokes: saturate, darken or replace |
| Time | Seed interval, boil amount, motion only |
| Vector fallback | What SVG gets, and a limit on the number of shapes |

Users should see five knobs: size, darkness, roughness, wobble and taper. Each preset maps them to its own internals. That mapping is the real design work of a library.

### How it lives in USD

The notes suggest a separate JSON format with an applied API schema. This report recommends something closer to what the project already has: **a style library is a USD layer full of `LineStyle` prims.** Prims already pick such a style by relationship, by line type, and what a style leaves out falls through to the next one. Referencing a library style and overriding one knob then costs nothing, and layers bring versioning and composition for free. Curves fit into `float2[]` attributes, textures into `asset` attributes, and coats into child prims of the style, named by a relationship. They have to be children, because a USD reference brings along only what lies below the referenced prim. The earlier transport test showed that the project's adapter carries the whole `line:` namespace with relationships; asset values and coats have not been tested. The attribute names below are proposals.

```usda
def LineStyle "Construction" (
    prepend references = @line_styles/pencil.usda@</Pencil_2B>
)
{
    float line:width = 6
    float line:darkness = 0.7
    float line:wobble = 0.3
    rel line:coats = </Styles/Construction/Lead>
}
```

MaterialX would not help as a container. Its NPR library has only a view direction, a facing ratio and a Gooch shader ([NPR specification](https://github.com/AcademySoftwareFoundation/MaterialX/blob/main/documents/Specification/MaterialX.NPRSpec.md)). The OpenUSD proposals hold nothing for strokes or brushes; the nearest is Autodesk's open proposal for dash patterns ([PR #60](https://github.com/PixarAnimationStudios/OpenUSD-proposals/pull/60)). A stroke schema for USD would be new ground.

### A starter set of twelve

| Preset | Built from | SVG | Phase |
|---|---|---|---|
| Technical pen, drafting weights | Outline, type and depth-gap weights | Exact | 1 |
| G-pen | Outline, taper, form weight, gaps at hidden ends | Exact | 1 |
| Calligraphy nib | Outline from a fixed pen angle | Exact | 1 |
| Brush pen | Outline with strong profile and rough edge | Exact | 1 |
| Architect's sketch | Two or three copies, extension, slow wobble | Exact | 1 |
| Felt marker | Flat, wide outline, translucent between strokes | Exact shape, blend mode | 1 |
| Pencil HB | Contact, fine paper | Outline, flecks or mask | 2 |
| Pencil 4B on its side | Contact, wide soft tip | Mask | 2 |
| Charcoal | Contact, coarse paper, halo | Mask | 2 |
| Wax crayon | Contact, hard threshold | Flecks or mask | 2 |
| Dry brush, sumi-e | Bristle strip | Bundle of shapes | 3 |
| Watercolour line | Density, rim, granulation | Body and rim | 3 |

Fineliner, ballpoint, chalk and oil follow as variants of these. Names should give the medium first, then tool and hardness, as Krita's and p5.brush's sets do ([Krita bundle](https://github.com/KDE/krita/blob/master/krita/data/bundles/Krita_4_Default_Resources.bundle), [p5.brush](https://github.com/acamposuribe/p5.brush)). One fixed test card per preset, with an S-curve, a straight line, a corner, a circle, short ticks, a crossing, a cube and a sphere, serves both as preview and as regression image.

### Where shipped assets may come from

The safest source is the project itself: procedural paper and grain, plus own scans with a written release under CC0 or BSD-3. HelpingHand's libraries held only 100 to 200 strokes each ([project page](https://pixl.cs.princeton.edu/gfx/pubs/Lu_2012_HES/index.php)), so this is a realistic amount of work.

| Source | Declared licence | Judgement |
|---|---|---|
| [mypaint-brushes](https://github.com/mypaint/mypaint-brushes), 196 presets | CC0 | Usable as settings to learn from or import. Check the [per-file list](https://github.com/mypaint/mypaint-brushes/blob/master/Licenses.dep5); previews may be CC BY |
| MyPaint paper, folders `mrmamurk` and `ramon` ([list](https://github.com/mypaint/mypaint/blob/master/Licenses.dep5)) | CC0 | Usable. Other files there default to GPL |
| [Krita 4 default bundle](https://github.com/KDE/krita/blob/master/krita/data/bundles/Krita_4_Default_Resources.bundle) | "CC-0" in its metadata | Usable with recorded origin. Krita's [data README](https://github.com/KDE/krita/blob/master/krita/data/README) says CC BY 3.0 for loose tips, so take nothing from outside the bundle |
| [ambientCG](https://docs.ambientcg.com/license/) paper | CC0 | Usable |
| [OpenSketch](https://repository.tudelft.nl/record/uuid:5121447e-588c-4d59-855f-ce9095659e9e), over 400 design sketches | CC0 on the repository page | Good for statistics of real lines. Neither the licence file nor the pressure data was checked |
| Photoshop, Procreate, Clip Studio and paid packs | Proprietary | Never ship |
| Data of HelpingHand and NeuBE ([page](https://research.nvidia.com/labs/toronto-ai/brushstroke_engine/astro_dataset.html)) | None stated | Never ship |

### From a scan to a style

An offline tool can turn one sheet into a preset. The user draws 20 to 40 separate strokes in rows, from light to heavy, short and long, straight and curved. The tool finds each stroke's centreline, straightens the stroke into length by width, and reads off the width profile, the roughness of the edge, the density across the line, and a small tile that repeats. Starts and ends are kept separately. None of these steps needs a neural network, and exact matching is fast enough for such small images. This pipeline is an inference from the papers above. **No published method was found that recovers a full set of brush parameters from one real scan with measured accuracy.** The closest recognises a stamp out of 107 types in synthetic images, for lines of fixed width ([Li et al. 2024](https://cislab.hkust-gz.edu.cn/media/documents/Eurographics_short1032.pdf)).

SketchUp's Style Builder shows a simpler format that users have coped with: strokes in lengths that are powers of two, at least three variants each, placed on a printed template ([SketchUp](https://help.sketchup.com/en/style-builder/drawing-strokes-style-library)). It can serve as the fallback if automatic measuring disappoints. The tool should measure isolated strokes on paper only. Learning from an artist's drawing over a 3D model comes close to a patent discussed below.

## Three routes exist, and the first should carry the others

**Route A, the parametric engine.** Gesture rules plus three mark models, all described by numbers. It is deterministic and small, its ink styles are pure vector, and it depends on no foreign assets. Its risk is taste: procedural media can look synthetic, and good presets need an artist's time.

**Route B, the scan library.** Strokes are photographed and copied along the path, in chunks or in matched pieces. It gives the most convincing stills with the least tuning, and users can add their own media. The price is raster output, visible repeats, weak animation and a line-up of patents around stroke matching. StyleBlit's source is declared public domain ([source](https://github.com/jamriska/styleblit)), but its use along a line is untested.

**Route C, the simulated sheet.** Ink and water move on paper, first inside each stroke and then between strokes. Only this route gives real bleeding, and it would set the renderer apart: **no prior work was found on wet flow solved in stroke space, nor on bleeding between lines taken from 3D scenes.** The nearest relative is a small MIT-licensed project from December 2026 that simulates ink lines on a GPU; it is neither peer-reviewed nor independently tested ([public/pen](https://github.com/public/pen)). It is also the route with the highest cost, no vector output, and the least stable animation.

| | A: parametric | B: scans | C: simulation |
|---|---|---|---|
| Strongest media | Ink, pencil, sketch, sumi-e | Charcoal, pastel, dry brush | Watercolour, fountain pen |
| SVG | Exact for ink styles, a fallback for the rest | Traced or embedded | Embedded picture only |
| Animation | Best | Weak | Weakest |
| Adding a style | Tune numbers | Scan a sheet | Tune physics |
| Main risk | Looks synthetic | Repeats, patents | May not work out |

**The recommendation is route A, with the preset format prepared for B from the first day, and C as a gated experiment.** The three are layers more than rivals. The measured tile from a scan is just another mark model in route A, and the drying solve is a better rim for the same bristle strip. The reverse does not hold: starting with scans or fluid would leave ends, weight and overlap unsolved, and those show in every style. Neural strokes are not a route here, for legal and practical reasons alike.

*Status, 26 December 2026: most of phase 1 is built, without the pencil test of phase 0. Wobble and pressure do not hang on a key for each line, as proposed above: they are a noise fixed to the space around each object, so silhouettes need no tracking for it and change slowly instead of popping. Weight from depth and from the radial curvature at an outline is built too, in both directions, and is off by default. Still open is the centreline in SVG files. The pencil of phase 0 is built too and is a style of the renderer, but it is not yet compared with scans of real strokes.*

| Phase | Build | Done when |
|---|---|---|
| 0. Prototype | Pencil by contact against real scans; a set of SVG test files | The questions below are answered |
| 1. Gesture | End types, stable seeds, width per point, weight rules, extension, copies, wobble, outlines in SVG with the centreline kept, overlap clean-up for pictures, preset layer, six ink presets | The brick and CAD scenes read as drawn in plain black, and SVG matches the picture |
| 2. Dry media | Paper field in millimetres, contact model, build-up between strokes, grain anchors, seed interval, four presets | The pencil passes a blind comparison with scans, and a turntable holds without popping on fixed edges |
| 3. Brushes and wash | Bristle strip, tip lag, ink load, density colour, rim, pigment mixing, height output | Dry brush and watercolour presets work in stills and on fixed edges |
| 4. Styles from scans | Offline measuring tool, tiles, chunk copying along the line, curve by example | A user's sheet becomes a preset without hand work |
| 5. Experiments | Outline tracking between frames; drying in stroke space; wet tiles | Each has its own go or no-go |

This refines phase 2, "Stylisation", of the existing roadmap. Its phase 1 milestone, "SVG matching raster", can only hold for styles made of outlines. For all others the preset must say what SVG receives, and the README should say so too.

**Prototype the pencil first.** Gesture rules are proven in products, so building them carries little doubt. The open question is whether a contact model without state looks like graphite at the widths people use. Draw the same test card by hand on paper, scan it, and render it three ways: contact only, contact plus slow noise along the line, and a repeating tile measured from the scan. Compare at 3, 8 and 24 pixels of width, with the picture's origin hidden from the viewers. Then turn a brick model with each grain anchor. This answers four questions at once: whether stored paper state is needed, whether scans beat formulas, from which width texture pays off, and which anchor is bearable in motion. If the tile wins clearly at 8 pixels, phase 4 should move ahead of phase 3.

A second, small test belongs beside it. No published test was found of how masks, patterns and filters in SVG survive import into Illustrator, Affinity, Inkscape and Figma. Six to eight sample files will settle whether the grain mask is a real option or only a browser feature. The opening is real: among the programs checked, none writes textured strokes as clean, editable vectors with the centreline kept. Blender, for example, writes a filled outline without texture as soon as the width varies ([exporter](https://github.com/blender/blender/blob/main/source/blender/io/grease_pencil/intern/grease_pencil_io_export_svg.cc)). Variable stroke width was proposed for SVG but never adopted ([svgwg #953](https://github.com/w3c/svgwg/issues/953)).

## Licences are manageable, but eighteen patents are worth knowing

These are findings of a search that met patents by chance. It was not a freedom-to-operate search. Status and dates are Google Patents' estimates, and foreign counterparts were not checked. An open-source licence or a published paper does not remove someone else's patent.

| Use or adapt | Study only | Avoid |
|---|---|---|
| [libmypaint](https://github.com/mypaint/libmypaint) (ISC): opacity formula, spectral mixing | [Krita](https://github.com/KDE/krita) (GPL) | [Mixbox](https://github.com/scrtwpns/mixbox) (non-commercial) |
| [Google Ink](https://github.com/google/ink) (Apache-2.0): design of brushes and overlap | [Ciallo](https://github.com/ShenCiao/Ciallo) (AGPL-3.0) | [Neural Brushstroke Engine](https://github.com/nv-tlabs/brushstroke_engine/blob/main/LICENSE) (non-commercial) |
| [p5.brush](https://github.com/acamposuribe/p5.brush) (MIT): preset values | Blender's Grease Pencil and [Freestyle SVG](https://github.com/blender/blender-addons/blob/main/render_freestyle_svg.py) (GPL) | [CLIPasso](https://github.com/yael-vinker/CLIPasso) (non-commercial) |
| [Rough.js](https://github.com/rough-stuff/rough) (MIT): sketchy lines | [Brush rendering tutorial](https://github.com/ShenCiao/brush-rendering-tutorial) (terms unclear) | Weights trained on other people's art |
| [spectral.js](https://github.com/rvanwijnen/spectral.js) (MIT): pigment mixing | [NURBS Splatting](https://github.com/AnicoderAndy/nurbs-splatting) (GPL-3.0) | [paintwheel](https://github.com/miapritchina/paintwheel) (no licence stated) |
| [MNPR](https://github.com/semontesdeoca/MNPR) (MIT): watercolour filters | [wetpaint](https://github.com/bgyss/wetpaint) (MIT or Apache-2.0, but Rust) | |
| [public/pen](https://github.com/public/pen) (MIT): thin-film ink | [EbSynth source](https://github.com/jamriska/ebsynth) (public domain, but warns of a patent) | |
| [StyleBlit](https://github.com/jamriska/styleblit) (public domain header) | [Neural Strokes](https://github.com/DifanLiu/NeuralStrokes) (Apache-2.0, but patented) | |
| [DiffVG](https://github.com/BachiLi/diffvg) (Apache-2.0): offline fitting | | |

Apache-2.0 code inside a BSD-3 project keeps its own licence text and notices. For most rows, reimplementing the published formula is simpler than adapting the code.

| Feature planned here | Patent to have checked | Listed expiry | What the notes found |
|---|---|---|---|
| Pencil contact | [US 8,081,187](https://patents.google.com/patent/US8081187), Autodesk | 2029-09 | Product of a high-frequency noise, a low-frequency noise and a smooth edge. A height threshold in the line of work from 1997 to 2002 is a different construction; avoid the product |
| Pencil grain with noise that follows the line | [US 10,235,778](https://patents.google.com/patent/US10235778B2/en), Microsoft | 2036-12 | All claims are said to require touch input, which this renderer lacks. The rest is close |
| Wearing tip | [US 8,994,698](https://patents.google.com/patent/US8994698B2/en), Adobe | 2033-02 | Erodible tip driven by stylus data |
| **Bristles as vector shapes** | [US 8,605,095](https://patents.google.com/patent/US8605095B2/en), Adobe | 2032-04 | Vector output from swept bristle stamps. Independent offset curves look further away. **Check before phase 3** |
| Bristle physics | [US 8,830,242](https://patents.google.com/patent/US8830242B2/en), Adobe | 2032-05 | Jointed bristles solved one by one; not planned here |
| Marker overlap and end pooling | [US 7,714,866](https://patents.google.com/patent/US7714866B2/en), Autodesk | 2028-10 | Stencil count of overlaps, blurred mask, second colour |
| Watercolour rim | [US 7,777,745](https://patents.google.com/patent/US7777745B2/en), Autodesk | 2028-09 | Edge effect from distance to a shape's edge plus outline geometry. A rim that conserves pigment, or Curtis's blurred mask, is older or different |
| Paint polygons that grow | [US 8,917,282](https://patents.google.com/patent/US8917282B2/en) and two relatives, Adobe | 2032 | Do not use |
| Colour pick-up | [US 8,599,213](https://patents.google.com/patent/US8599213B2/en), Adobe; [US 9,030,464](https://patents.google.com/patent/US9030464B2/en), Microsoft | 2031 | Leave out for now |
| Corners of textured ribbons | [US 8,674,995](https://patents.google.com/patent/US8674995) and [US 10,109,083](https://patents.google.com/patent/US10109083B2/en), Adobe | 2032-02, 2036-08 | Un-crossing of ribs and corner pieces. Splitting strokes at corners avoids the question |
| Pressure copied from recorded strokes | [US 9,013,485](https://patents.google.com/patent/US9013485), Adobe | 2034-02 | Broad. Hold |
| Style learned from a drawing over a 3D model | [US 11,880,913](https://patents.google.com/patent/US11880913B2/en) and [US 12,536,715](https://patents.google.com/patent/US12536715B2/en), Adobe and UMass | 2042-05 | The second covers training on a drawing paired with a 3D shape. Do not build |
| Draw on one frame and carry it on; learn from corrections | [US 9,041,717](https://patents.google.com/patent/US9041717B2/en), Disney; [US 11,763,507](https://patents.google.com/patent/US11763507B2/en), Sony | 2033-09, 2039-10 | Outside this plan. Check first if it ever changes |
| Patch matching in the scan tool | [US 8,861,869](https://patents.google.com/patent/US8861869B2/en), Adobe | 2030-08 | Use exact search instead |

Two of the older sources have become freer. The Curtis watercolour patent is listed as expired ([US 6,198,489](https://patents.google.com/patent/US6198489B1/en)), and Disney's wearing-tip application as abandoned ([US 2011/0249007](https://patents.google.com/patent/US20110249007A1/en)). The second does not clear the Adobe patent on the same subject.

## Where the evidence is thin or contradicts itself

The six notes were written independently and do not always agree. The differences that affect a decision are these.

| Question | The disagreement | Position of this report |
|---|---|---|
| Should paper grain be added to strokes? | Papers and products rely on it. p5.brush added it in version 2.4 and **removed it in 3.0**, because brushes with their own texture only looked duller ([rendering notes](https://github.com/acamposuribe/p5.brush/blob/main/docs/rendering.md)) | Both can be true. Paper contact should make the texture, not multiply a second one on top. So a mark uses either contact or a scanned tile. **To be tested in phase 0** |
| Where is grain fixed? | One note calls page-fixed physically right, another warns of the shower door, a film used 3D points | A setting. Paper for stills; stroke or object for motion |
| Does curvature make lines thinner or thicker? | Isophote distance says thinner; Sousa & Prusinkiewicz say thicker ([2003](https://faculty.cc.gatech.edu/~jarek/graphics/papers/11DrawingSousa.pdf)); brush practice presses harder at sharp turns | Two different curvatures are mixed up here. Curvature **of the surface** thins the contour, as Goodwin argues, noting that a drawing in the opposing paper fits it better. Curvature **of the path** slows the hand and deposits more ink. Offer both, with the first as default for ink. The split is an inference |
| Are recorded strokes a safe source of pressure? | One note recommends reimplementing HelpingHand with own data. Another found the Adobe patent that covers it | Hold. Fitted statistics, such as average width profiles, are a different operation, but this needs a check too |
| Are bristle strips free of risk? | One note rates them low risk and as natural vector output. Another found the patent on vector bristles | Raster strips look less exposed than vector ones. Have the vector export checked |
| Do viewers mistake synthetic pencil lines for real ones? | The abstract says they could not tell them apart ([abstract](https://research.rug.nl/en/publications/mimicking-hand-drawn-pencil-lines/)). The paper has 11 participants and 42% wrong answers ([paper](https://tobias.isenberg.cc/personal/papers/Meraj_2009_AMU.pdf)) | Weak support, and only for straight lines |
| How do overlapping lines combine? | A tutorial advises "minimum" for graphite ([Bénard & Hertzmann](https://arxiv.org/abs/1810.01175)). Pencil models darken with every layer, up to a limit | Maximum within a stroke, saturating between strokes, and a setting |
| Is RealBrush's data available? | The paper says so; another note found neither a download nor terms | Treat as unavailable |
| May the brush tutorial's code be used? | CC BY-SA, no licence detected, and "all rights reserved" on one page were all reported | Use the mathematics, not the shaders |

Some evidence is weaker than its place in the plan suggests. Strassmann's bristle model is known here from slides only. Nearly all published speeds for wet paint are GPU figures, and the CPU figures date from 1997 to 2004, so nothing says how fast these methods run on a current CPU. The notes estimate about 100 million samples for 10,000 stamped lines of 200 pixels, which is not a measurement. No source ranks the visual importance of the pencil effects, compares models with and without paper state, or gives numbers for the length of tapers, gaps and overshoots. Statements about film production come mostly from interviews. No description was found of how a hand-drawn look is given to building instructions. "No prior work found" means that a handful of targeted searches came back empty, not that none exists.

What remains open for the owner is short. Someone with a drawing hand must judge the presets, since no measurement will do that. The project needs a decision on when a lawyer looks at the list. I suggest the two pencil patents before phase 2 is released and the rest before phase 3, because vector bristles are where the plan meets a claim most directly. It also needs a decision on whether outlines in animation justify a renderer that remembers the last frame. And physical paper sizes raise the question of whether `line:width` should also accept millimetres, which the earlier plan already listed as a unit.

## Conclusion

The research changes the question from "which brush engine" to "which facts about a line reach the brush". Painting programs know pressure, tilt and speed, and know nothing of the subject. This renderer has no hand, but it knows why each line exists, what hides its end, how deep it lies and how long it will be. No painting program has that. The styles that will stand out are the ones that spend this knowledge: gaps that open only behind a nearer object, ink that bleeds at a real corner but not where two lines merely cross in the picture, a brush that runs dry exactly at the end of a line.

That also gives a test for any method not covered here. If it needs only the path and a few numbers, it belongs in a preset. If it needs the canvas, it belongs in a later, optional tier. If it needs an artist's drawing of a 3D model as training data, it does not belong in this project before a lawyer has looked at it.
