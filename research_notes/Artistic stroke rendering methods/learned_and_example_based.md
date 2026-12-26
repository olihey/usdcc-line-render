# Learned, optimisation-based and example-based methods for artistic strokes (to December 2026)

Conventions. **[read]** = paper text, licence file, claims or source code was read for these notes. **[abstract]** = only an abstract, project page or search extract was seen. "Usable" means usable in a BSD-3 C++ CPU-first renderer with no Python or Rust at run time. Patent status and expiry dates are Google Patents' own estimates, not legal findings. Nothing here is legal advice.

## Overall verdict per method family

### Takeaway
No learned method found is ready to be the run-time stroke engine of a CPU-first BSD-3 renderer. The value of the learned/optimised work is **offline**: fit a classical brush (width profile + small repeating opacity texture + jitter statistics) to a scan, then ship only plain data. The best run-time ideas come from the non-deep, example-based line: StyleBlit-type chunk copying and HelpingHand-type matching of pressure/tilt.

### Cited Findings

| Family | Takes given vector paths? | Controllable | Deterministic | Frame-stable | Resolution independent | Speed | Licence | Verdict |
|---|---|---|---|---|---|---|---|---|
| NeuBE (GAN brush, 2022) | Yes, as a rasterised stroke mask | Style code, colour, thickness | Yes for fixed style code/noise (inference) | Not addressed in what was read | No, pixel patches | Needs CUDA; README says "comfortably" on 12 GB | [NVIDIA non-commercial](https://github.com/nv-tlabs/brushstroke_engine/blob/main/LICENSE) | Study only |
| StrokeDiff (diffusion, 2026) | One cubic Bézier per stroke | 13 numbers per stroke | Only with fixed seed (inference) | [Not evaluated](https://arxiv.org/html/2603.01103v1) | No, 512² raster | Not reported | Code not stated | No |
| Neural Strokes (2021) | **Yes, polylines from a 3D shape** | By swapping the training drawing | Yes (feed-forward, inference) | [Not addressed](https://ar5iv.labs.arxiv.org/html/2110.03900) | Geometry yes, texture 768² | Not reported | [Apache-2.0 code](https://github.com/DifanLiu/NeuralStrokes), **Adobe/UMass patents** | Closest concept; patent risk |
| Differentiable fitting (DiffVG, Bézier Splatting, Disney 2026) | Yes, it optimises them | High | Yes with fixed init (inference) | Disney shows video fitting | Yes (geometry) | Seconds to minutes, offline | [DiffVG Apache-2.0](https://github.com/BachiLi/diffvg), [Bézier Splatting MIT](https://github.com/xiliu8006/Bezier_splatting) | **Use offline as an authoring tool** |
| CNN brush-parameter prediction (EG 2024) | n/a (scan to parameters) | High | Yes | n/a | Yes | Offline | [MIT, but training code/data not released](https://github.com/CISLab-HKUST/StrokeRendering) | Good recipe to copy |
| StyLit / EbSynth | No, image buffers | Guides | Seeded (inference) | Needs extra guides | No | Slow to moderate | [EbSynth code public domain](https://github.com/jamriska/ebsynth), **Adobe patents** | Avoid as core |
| StyleBlit | No, guide channels; path coordinates could serve (inference) | Threshold, guides | Seeded | Mild flicker by design | Runs at output size | [~10 fps at 1 MP on one CPU core](https://ar5iv.labs.arxiv.org/html/1807.03249) | [Source header: public domain](https://github.com/jamriska/styleblit) | **Best run-time candidate** |
| HelpingHand (pressure/tilt from examples) | **Yes, 2D strokes** | Choice of library | Yes with fixed tie-breaks (inference) | Not addressed | **Yes** | [Interactive in 2012](https://gfx.cs.princeton.edu/pubs/Lu_2012_HES/Lu_2012_HES.pdf) | Paper only; data has no stated licence | **Reimplement idea, own data** |
| Image/video diffusion | No, lineart image as hint | Weak at stroke level | Only same seed/hardware/software (inference) | Weak | No | GPU | Mixed, often restrictive | Not for final lines |
| Vector sketch generators | Mostly no; they invent sketches | Low | Seeded | No | Yes | GPU | Mixed | Little use |

### Inferences
- Recommended direction: (1) run-time engine stays classical and deterministic; (2) a "style" is a data file: tileable opacity/height textures by pressure level, width profile statistics, jitter statistics, spacing; (3) an optional offline fitter produces that file from a scanned sheet; (4) a tiny MLP is at most a later option for pressure/width prediction.
- Stability between frames comes from arc-length parameterisation and per-path seeds, not from any learned component reviewed here. None of the learned stroke-texture papers read claims frame coherence for *given 3D paths*.

### Gaps
- No independent quality comparison of all these families on the same 3D line input was found.

## Neural brush engines and what came after

### Takeaway
NeuBE (2022) is still the reference learned brush, and it is barred from commercial use. Work from 2025 and 2026 moves to diffusion strokes or to classical stamps with differentiable fitting; none offers a CPU-speed, permissively licensed brush.

### Cited Findings
- NeuBE extends StyleGAN2; a geometry encoder turns a binary stroke image into features, and the output is three colours plus three alpha maps that are composited deterministically, which allows recolouring and clear backgrounds — [NVIDIA project page](https://research.nvidia.com/labs/toronto-ai/brushstroke_engine) **[read: page, README; not the paper]**
- It needs only about 200 unlabelled images of media, supports any canvas size through patches, and includes a script to stylise a line drawing. Default training is about 2 weeks on one GPU, plus about 1 day of fine-tuning; it has only been run on Linux with CUDA — [README](https://github.com/nv-tlabs/brushstroke_engine) **[read]**
- Licence clause 3.3 restricts the work and derivatives to non-commercial use, defined as research or evaluation, and derivatives must keep that limit — [LICENSE](https://github.com/nv-tlabs/brushstroke_engine/blob/main/LICENSE) **[read]**
- Its data: 146 scribbles made with physical and digital tools (Style 1), 241 photos of materials (Style 2), shot by the authors on a phone. The dataset page states no licence — [dataset page](https://research.nvidia.com/labs/toronto-ai/brushstroke_engine/astro_dataset.html) **[read]**
- StrokeDiff (arXiv 2603.01103, 2026) fine-tunes Stable Diffusion 1.5 on 470 real scanned oil strokes from **one** artist (520 collected, augmented to 9,400 training images). Conditioning is one cubic Bézier + RGB + opacity + width (13 values); output is 512×512 raster. Sketch, watercolour and ink were not tested. No speed or size is reported — [arXiv](https://arxiv.org/html/2603.01103v1) **[read, most of text]**
- "Birth of a Painting" (arXiv 2511.13191, 2025) uses a differentiable *stamp* renderer for geometry, radius, colour and transparency plus a differentiable smudge model. Stamp count is fixed, not learned. Texture is added afterwards by optimising a style code in a pretrained StyleGAN-type generator taken from Shugrina et al. 2022. Rendering a stroke takes about 0.9 to 2.4 ms on an NVIDIA H100. The authors note open Bézier strokes may miss the irregular, diffusive edges of watercolour and ink — [arXiv](https://arxiv.org/html/2511.13191v1) **[read, most of text]**
- PaintCopilot (arXiv 2605.20941, 2026) offers three differentiable brush representations, hard round, brush tip and 2D Gaussian, for interactive painting — [arXiv](https://arxiv.org/html/2605.20941v1) **[abstract]**
- An earlier GAN (2018) learned oil strokes from a physical simulator and claimed simulator-like quality with better speed than the then real-time simulator — [Eurographics DL](https://diglib.eg.org/handle/10.1145/3229147-3229150) **[abstract]**
- A data-driven ink-painting method in Computer Graphics Forum 42(7) uses a recursive convolutional network trained on real ink strokes — [EG DL PDF](https://diglib.eg.org/bitstream/handle/10.1111/cgf14965/v42i7_37_14965.pdf) **[abstract]**
- Neural Painters code is CC-BY-4.0 — [GitHub](https://github.com/reiinakano/neural-painters) **[licence field only]**

### Inferences
- "Birth of a Painting" depends on the NeuBE generator for texture, so any reuse of its texture stage would inherit the NVIDIA terms unless the generator is retrained from scratch.
- NeuBE's triad output (few colours + several alpha maps, composited classically) is a good *asset format* idea: store separate opacity and granulation layers so a stroke can be recoloured.

### Gaps
- NeuBE's milliseconds per patch and parameter count were not found in the page or README; the paper itself was not opened.
- No implicit or neural-field brush *for 2D strokes along a path* turned up in the searches. "Neural 3D Strokes" is about 3D scenes from photos — [arXiv 2311.15637](https://arxiv.org/pdf/2311.15637) **[abstract]**. Absence is not proof.

## Learned stylisation of 3D line drawings (the nearest prior art)

### Takeaway
Neural Strokes (ICCV 2021) does exactly the target task, from one example drawing, but is protected by two active US patents and does not address animation.

### Cited Findings
- Input: polylines from a 3D shape plus a 9-channel 768×768 map (depth, curvature, shading, curves). Output: per-point thickness and 2D displacement as vector strokes, then an RGB texture. It trains from a **single** drawing. Networks are small ResNet-type CNNs plus three 1D convolution layers along the path — [ar5iv](https://ar5iv.labs.arxiv.org/html/2110.03900) **[read]**
- Data: 48 shapes, 12 artists, 31 styles, 124 drawings. In a user study it received almost seven times as many votes as the best alternative. It struggles where artists make random choices or vary style within a drawing. Temporal coherence is not addressed — [ar5iv](https://ar5iv.labs.arxiv.org/html/2110.03900) **[read]**
- Code is Apache-2.0; the README does not state separate terms for the weights or the dataset — [GitHub](https://github.com/DifanLiu/NeuralStrokes) **[read]**. Neural Contours has no licence file and its README quotes about 12 minutes for one model on a GTX 1080 Ti — [GitHub](https://github.com/DifanLiu/NeuralContours) **[read]**
- **Patent US 11,880,913 B2** (Adobe and UMass, priority 11 Oct 2021, listed active to May 2042). Independent claims need all of: vector curve paths from a viewpoint of a 3D shape; a *first neural network* extracting surface geometry features; a *second neural network* predicting a stroke attribute from those features and a drawing style; vector stroke paths; 2D output — [Google Patents](https://patents.google.com/patent/US11880913) **[claims read in paraphrase]**
- **Patent US 12,536,715 B2** (divisional, granted 27 Jan 2026, listed active to May 2042) is broader: training a machine learning model on a training drawing plus the matching 3D shape so that it makes 2D stylised stroke drawings of new shapes — [Google Patents](https://patents.google.com/patent/US12536715B2/en) **[claims read in paraphrase]**
- Yale/Adobe (Pacific Graphics 2022) learns a style space for drawings of animated models from keyframe drawings. Strokes have fixed colour and width; output is 512×512 raster; training took about 48 h on four V100s per scenario and embedding a drawing about 30 s — [paper](https://graphics.cs.yale.edu/sites/default/files/linedrawinganimation_pg2022.pdf) **[read]**
- Later search (2024 to 2026) found no learned method for temporally coherent *vector* strokes on animated 3D models; classic coherence work remains the reference, for example [Active Strokes, Bénard et al. 2012](https://gfx.cs.princeton.edu/pubs/Benard_2012_ASC/Benard_2012_ASC.pdf) **[abstract]**

### Inferences
- A classical, hand-set or statistically fitted width/jitter model, with no neural network and no training on a drawing paired with a 3D shape, appears to lie outside the claims as paraphrased. A feature "train a style from an artist's drawing over your 3D model" would be close to US 12,536,715 and needs counsel before it is built.
- Fitting a brush to a scan of *isolated strokes on paper* involves no 3D shape, which is a meaningful difference from those claims.

### Gaps
- No foreign family members were checked (the priority filing is Greek).

## Differentiable vector rendering and inverse brush design

### Takeaway
Yes, this is useful, offline. The most relevant new result is Disney's SIGGRAPH 2026 paper: stroke = Bézier spine + polynomial width + a small **repeating opacity texture**, all fitted by gradient descent. That output is almost exactly what a classical renderer can consume.

### Cited Findings
- **Chen et al., SIGGRAPH 2026 (DisneyResearch|Studios, Walt Disney Animation Studios, ETH)** — stroke model: cubic Bézier spine by arc length, width as a polynomial in arc length, opacity texture in stroke coordinates repeated by a scale and an offset, colour fixed to black. For textured lines the texture is only 16×32 pixels and the width polynomial has degree 8. Stage 1 fits geometry (300 steps), stage 2 geometry and texture (700 steps) — [paper](https://igl.ethz.ch/projects/2DGS-vectorization/Paper.pdf) **[read]**
- Same paper: on *clean* line art it takes 6.4 s at 512 px and 10.7 s at 1024 px on an RTX 3090, against 26.3 s and 60.8 s with DiffVG as back end. With DiffVG and 200 fixed steps quality was lower than with its own renderer. It also shows "promising" fitting and tracking over video frames — [paper](https://igl.ethz.ch/projects/2DGS-vectorization/Paper.pdf) **[read]**. No code release was found.
- **Li, Guan & Wang, Eurographics 2024 short paper** — a ResNet-18 predicts stamp-brush parameters from a 224×224 patch: stamp image (1 of 107 classes), interval, thickness, rotation randomness, noise factor. Training set: 6,677 parameter sets × 8 paths = 53,416 synthetic patches; about 5 h on an RTX 4090. Stamp accuracy 90.17 % on synthetic test data. Limits: fixed width only, no pen pressure, no dynamics — [paper](https://cislab.hkust-gz.edu.cn/media/documents/Eurographics_short1032.pdf) **[read]**
- Its repository is MIT but holds only the segmentation code; the dataset link and training code are still unticked — [GitHub](https://github.com/CISLab-HKUST/StrokeRendering) **[read]**. Patches were rendered with Ciallo, whose repository is AGPL-3.0 — [GitHub](https://github.com/ShenCiao/Ciallo) **[licence field]**
- **DiffVG** is Apache-2.0 — [GitHub](https://github.com/BachiLi/diffvg). Its source supports per-point thickness on paths (`stroke_width` tensor with more than one entry) — [render_pytorch.py](https://github.com/BachiLi/diffvg/blob/master/pydiffvg/render_pytorch.py) **[code read]**. The Spline-FRIDA authors state the opposite for polylines — [arXiv 2412.00597](https://arxiv.org/html/2412.00597v2) **[read]**; Berio et al. describe DiffVG's varying-width cubics as little used — [arXiv 2511.05360](https://arxiv.org/pdf/2511.05360) **[abstract]**. Test before relying on it.
- **Bézier Splatting** (NeurIPS 2025, MIT) reports 30× faster forward and 150× faster backward passes than DiffVG for open curves, on GPU — [README](https://github.com/xiliu8006/Bezier_splatting) **[read]**. The Disney authors say their own model adds explicit width and texture compared with it — [paper](https://igl.ethz.ch/projects/2DGS-vectorization/Paper.pdf) **[read]**
- **NURBS Splatting** (ECCV 2026) learns a stroke width per control point and shows calligraphy reconstruction of both trajectory and width; 5.12 s against 10.65 s for the baseline in one test — [arXiv 2606.31764](https://arxiv.org/pdf/2606.31764) **[partly read]**. Code is **GPL-3.0** — [GitHub](https://github.com/AnicoderAndy/nurbs-splatting)
- **Spline-FRIDA / Traj2Stroke** — a real brush or marker modelled with just **7 learned numbers**: width = α·height + β, darkness = clamp(1 − distance/width)^c, plus a position calibration. It beat a CNN on unseen Sharpie strokes (L1 0.00055 against 0.00107) and was about equal for a brush (0.00158 against 0.00162). Collecting data takes about an hour, fitting about 20 minutes — [arXiv](https://arxiv.org/html/2412.00597v2) **[read]**. The lab's FRIDA repository is GPL-3.0 — [GitHub](https://github.com/cmubig/Frida)
- Licences of other repositories asked about (licence field or file only; papers not read here): CLIPasso **CC BY-NC-SA 4.0** — [GitHub](https://github.com/yael-vinker/CLIPasso); DiffSketcher MIT — [GitHub](https://github.com/ximinng/DiffSketcher); SVGDreamer MIT — [GitHub](https://github.com/ximinng/SVGDreamer); SketchKnitter MIT — [GitHub](https://github.com/wangqiang9/SketchKnitter); Paint Transformer Apache-2.0 — [GitHub](https://github.com/Huage001/PaintTransformer); Stylized Neural Painting CC0-1.0 — [GitHub](https://github.com/jiupinjia/stylized-neural-painting); LIVE Apache-2.0 — [GitHub](https://github.com/Picsart-AI-Research/LIVE-Layerwise-Image-Vectorization). The [CLIPascene repository](https://github.com/clipascene/CLIPascene) found holds only a web page.

### Inferences
- **Proposed inverse brush tool (offline):** scan → threshold and skeleton → straighten each stroke into (arc length, offset) space → read off width profile, edge roughness spectrum and opacity texture directly → optionally refine by gradient descent. Straightening needs no neural network. Because the target model is small and smooth, a few dozen analytic gradients suffice; the approach of the Disney paper can be reimplemented from the published formulas. Whether Disney has patents pending on it was not checked.
- CLIPasso, CLIPascene, DiffSketcher and SVGDreamer decide *which* lines to draw from images or text. With paths already given by the 3D scene, they do not help. Painting methods (Paint Transformer, Stylized Neural Painting) approximate photos with many strokes, also a different task.
- Traj2Stroke is evidence that very small physical-style models can match CNNs for simple tools, which argues for classical models with fitted constants.

### Gaps
- No published method fits the **full** stamp-brush set (spacing, scatter, rotation jitter, texture, pressure curves) from one real scan with measured accuracy on physical media.

## Example-based synthesis without deep learning

### Takeaway
One scanned sheet *can* become a style. The most practical run-time algorithm is StyleBlit: public-domain source, no optimisation, CPU real time. StyLit and PatchMatch are encumbered by active Adobe patents.

### Cited Findings
- **StyleBlit** (Eurographics 2019): random seeds in a coarse-to-fine hierarchy; each pixel takes its nearest seed's exemplar offset if the guide mismatch is below a threshold, else goes finer. About 10 fps for 1 MP on one Core i7 core at 2.8 GHz; over 100 fps at 4K on a GTX 970; about three orders of magnitude faster than StyLit — [ar5iv](https://ar5iv.labs.arxiv.org/html/1807.03249) **[read]**
- It works with *local* guides such as normals, texture coordinates or displacement. Random textures hide seams well; regular textures misalign; large areas with constant guides show repetition or seams. Reseeding gives slight flicker like hand-coloured animation. Lines are not discussed — [ar5iv](https://ar5iv.labs.arxiv.org/html/1807.03249) **[read]**
- The C++ source header dedicates the file to the public domain; the repository has no separate licence file — [GitHub](https://github.com/jamriska/styleblit) **[main.cpp header read]**. No StyleBlit-specific patent was found in one search, which is not a clearance.
- **EbSynth** source (2018 repository, CPU and CUDA back ends) is declared public domain, but the README itself warns that PatchMatch is patented by Adobe and other techniques may be too — [GitHub](https://github.com/jamriska/ebsynth) **[read]**
- **PatchMatch patent US 8,861,869 B2** (Adobe, priority Aug 2010, listed active to Aug 2030). Independent claims cover the propagate-and-random-search iteration combined with geometric warps, k-nearest matches or graph enrichment — [Google Patents](https://patents.google.com/patent/US8861869B2/en) **[claims read in paraphrase]**
- **StyLit patent US 9,881,413 B2** (Adobe and CTU Prague, listed active to June 2036). All independent claims require light-path-expression channels *and* an error budget from a curve fitted to matching errors — [Google Patents](https://patents.google.com/patent/US9881413B2/en) **[claims read in paraphrase]**. A continuation exists, US 10,176,624 — [Google Patents](https://patents.google.com/patent/US10176624) **[claims not read]**
- The commercial **EbSynth** app: Free, Pro and Studio tiers (Studio adds offline use and command line). Reverse engineering is barred. If its SDXL-generated keyframes are used, the whole output falls under the SDXL licence — [terms](https://ebsynth.com/terms) **[read]**
- **HelpingHand** (SIGGRAPH 2012): given only 2D strokes, finds matching pieces in an artist's recorded library and transfers pressure, tilt and rotation; optionally bends the trajectory toward the artist's shapes. Output is a 6D path for *any* brush engine. Runs at interactive rates. Same-artist libraries correlate clearly more than different-artist ones — [paper](https://gfx.cs.princeton.edu/pubs/Lu_2012_HES/Lu_2012_HES.pdf) **[partly read]**
- **RealBrush** (SIGGRAPH 2013) synthesises strokes and their overlaps from scans of real media; users supply isolated, overlapping and smudged strokes — [project page](https://pixl.cs.princeton.edu/gfx/pubs/Lu_2013_RPW/index.php) **[abstract]**
- **Adobe stroke patent US 10,109,083 B2** (DiVerdi and Lu, priority Aug 2016, listed active to Aug 2036): (claim 1) live matching of input samples to exemplar segments with a *temporary* segment replaced by a *permanent* one; (claims 8 and 14) fixing curved strokes by un-crossing *ribs* on the inside of a bend, or by inserting corner structures — [Google Patents](https://patents.google.com/patent/US10109083B2/en) **[claims read in paraphrase]**
- Adobe US 10,504,267 B2 covers semantic guides for faces and a temporal guide built from blurred, motion-advected earlier frames (listed active to Oct 2037) — [Google Patents](https://patents.google.com/patent/US10504267B2/en) **[summary read, claims not read]**
- Few-shot patch-based video training: authors say the method is not patented, but ask commercial users to reimplement because of code written at Snap — [README](https://github.com/OndrejTexler/Few-Shot-Patch-Based-Training) **[read]**

### Inferences
- **"One sheet = one style" pipeline:** ask the artist for about 20 to 40 strokes in rows (light to heavy, short and long, straight and curved, starts and ends). Offline: straighten, sort by width/pressure, make the middle parts tileable, keep caps separately. At run time, copy chunks along the path by StyleBlit's rule in (arc length, offset, pressure) space. Arc length and offset vary smoothly, so they are "local guides", the condition StyleBlit needs. This use is untested in the literature read here.
- To avoid flicker, derive seeds from path id and arc-length cell, not from pixels or frame. A "boil" effect then becomes a choice (change the seed every N frames).
- The offline step can use brute-force or FFT matching instead of PatchMatch, since stroke exemplars are tiny. That avoids the PatchMatch question.
- The 1D version of image quilting (choose the next piece with the best overlap) is enough along a curve; no 2D optimisation is needed.
- Anyone building textured ribbons should look at US 10,109,083 claim 8 (moving only the inner part of crossing ribs) and claim 14 (corner structures). Input-stroke and exemplar details may distinguish an offline renderer, but this needs a proper check.

### Gaps
- StyLit's exact run time was not confirmed; StyleBlit's teaser lists 56 s for StyLit against 0.05 s in one scene ([arXiv](https://arxiv.org/pdf/1807.03249), search extract).
- The first PatchMatch patents (earlier Adobe filings from 2009) were not checked.

## Image and video diffusion on line renders

### Takeaway
Not suited to final lines: raster output, no per-stroke control, weak frame stability and licences that add conditions. Studios with documented practice used small, supervised learning for line *placement*, and kept curves editable.

### Cited Findings
- Sony Imageworks (*Into the Spider-Verse*): ink lines are curve geometry on characters. About 600 artist-drawn frames per character trained a scikit-learn GradientBoostingRegressor on relative camera angle and expression, in Houdini. The result was a first pass that artists nudged; corrected frames became a second training set — [fxguide](https://www.fxguide.com/?p=246246) **[read]**
- That workflow is patented: **US 11,763,507 B2** (Sony, priority Dec 2018, listed active to Oct 2039). Claims need a model fed with camera angle and expression, artist-drawn lines attached to 3D geometry, nudging, UV-space transfer and two-generation training — [Google Patents](https://patents.google.com/patent/US11763507B2/en) **[claims read in paraphrase]**
- A *Mitchells vs. the Machines* artist said those machine-learned lines were not used on that film — [SIGGRAPH blog](https://blog.siggraph.org/?p=13404) **[search extract only]**
- Pixar's CurveCrafter (UIST 2023) lets animators draw and edit lines on 3D models; edits to silhouettes are propagated between frames by an algorithm, and five professional animators evaluated it — [Pixar](https://graphics.pixar.com/library/CurveCrafter) **[abstract]**
- Disney's SIGGRAPH 2026 paper states that artists want significant control over line rendering and editing, and calls vector graphics the most common approach for line work — [paper](https://igl.ethz.ch/projects/2DGS-vectorization/Paper.pdf) **[read]**
- SPECSIA (arXiv 2607.00525, 2026) notes that stylising each frame independently often breaks temporal coherence — [arXiv](https://arxiv.org/pdf/2607.00525) **[abstract]**. Generative Rendering shares attention features across frames of a mesh animation to counter this — [arXiv 2312.01409](https://arxiv.org/pdf/2312.01409.pdf) **[abstract]**
- ToonCrafter (cartoon in-betweening) is Apache-2.0 in its repository; its model card lists clips of about 2 seconds at 8 fps — [GitHub](https://github.com/ToonCrafter/ToonCrafter), [model card](https://huggingface.co/Doubiiu/ToonCrafter/blob/main/README.md) **[search extract]**
- Stroke2Sketch (Oct 2025) transfers stroke thickness and texture from a reference sketch without training, by exchanging attention in a pretrained diffusion model; the output is raster — [arXiv 2510.16319](https://arxiv.org/html/2510.16319v1) **[abstract]**
- Licences: ControlNet code is Apache-2.0 — [GitHub](https://github.com/lllyasviel/ControlNet). SDXL 1.0 is CreativeML Open RAIL++-M: no claim on outputs, but its use restrictions **must** be passed on with any derivative model — [LICENSE](https://huggingface.co/stabilityai/stable-diffusion-xl-base-1.0/blob/main/LICENSE.md) **[read]**. FLUX.1 [dev] weights and derivatives are for non-commercial use, while outputs are treated separately — [licence](https://huggingface.co/black-forest-labs/FLUX.1-dev/blob/main/LICENSE.md) **[search extract]**

### Inferences
- A style LoRA trained on SDXL is a derivative with use restrictions, so it could not be offered as plain BSD-3 content.
- Diffusion could still be tried as an *optional user step* after the renderer. The renderer helps most by exporting clean guides: line masks, path ids, arc length, depth, normals, motion vectors.
- The Spider-Verse lesson: learning helped with where lines go for a given character, with a very small model and artist correction. It was not used there for stroke texture.

### Gaps
- No solid studio statement was found that explains, in technical terms, why diffusion is rejected for final lines. A press report that the producer of *Beyond the Spider-Verse* ruled out generative AI came from a weak source ([documentarytube](https://www.documentarytube.com/blog/beyond-the-spider-verse-producer-says-the-film-will-never-use-generative-ai/)); do not rely on it.
- No measured flicker figures for line art were found.

## Learned stroke geometry: wobble, pressure, style of movement

### Takeaway
Vector sketch networks invent whole sketches and almost never output width or pressure. For hand-like wobble and pressure along *given* paths, HelpingHand-type matching or simple fitted statistics are the better route.

### Cited Findings
- StrokeFusion (arXiv 2503.23752, 2025): latent diffusion over strokes, 64 resampled points per stroke. No width or pressure modelling and no conditioning on user paths described. Trained on QuickDraw, TU Berlin, FaceX and Creative Birds/Creatures — [arXiv](https://arxiv.org/html/2503.23752v4) **[read]**
- SketchODE (ICLR 2022) models strokes as continuous-time functions with neural ODEs; MIT; old library versions needed — [GitHub](https://github.com/dasayan05/sketchode) **[README read]**
- StrokeStyles (ACM TOG 2022) splits font glyphs into strokes and applies consistent shape-based styling; Adobe is a co-author institution — [Goldsmiths](https://research.gold.ac.uk/id/eprint/31944) **[abstract]**
- AutoSketch (2025) completes vector sketches while considering thickness, smoothness, curvature and opacity — [arXiv 2502.06860](https://arxiv.org/html/2502.06860v3) **[abstract]**
- Sketch-RNN lives in the Magenta repository (Apache-2.0, archived) — [GitHub](https://github.com/magenta/magenta) **[licence field]**
- Robot-drawing work from 2025 plans strokes as sums of lognormal movements — [arXiv 2507.03166](https://arxiv.org/html/2507.03166v1) **[title/abstract]**

### Inferences
- A practical no-network model: record artists tracing simple guide curves, subtract the guide, fit an autoregressive or band-limited noise model of offset, width and speed against curvature and stroke length. A handful of numbers per style, exact repeatability, and no patent-listed neural step. This recipe is a proposal, not a published result.
- Lognormal movement models give a principled link between curvature and speed, and so to pressure or ink load, at almost no cost.

### Gaps
- No dedicated 2023 to 2026 successor to Neural Strokes for learned pressure on 3D line paths was found.

## Datasets of real strokes

### Takeaway
No dataset found combines artist strokes, pressure and tilt, and a clear permissive licence. A small self-made set is realistic: HelpingHand's libraries were only 100 to 200 strokes each.

### Cited Findings

| Dataset | Content | Licence | Usable to ship? |
|---|---|---|---|
| [HelpingHand](https://pixl.cs.princeton.edu/gfx/pubs/Lu_2012_HES/index.php) | Five artists, Wacom Intuos4 with art pen, 140 Hz, position + pressure + tilt + rotation; 100 to 200 strokes per text library, 40 to 80 samples per stroke; 5.9 MB zip | **None stated** | No, ask the authors |
| [RealBrush](https://pixl.cs.princeton.edu/gfx/pubs/Lu_2013_RPW/index.php) | Scanned strokes in paint, charcoal, pastel, marker and others | No download or terms found | No |
| [NeuBE styles](https://research.nvidia.com/labs/toronto-ai/brushstroke_engine/astro_dataset.html) | 146 scribbles, 241 photos | None stated on page; code is non-commercial | No |
| [StrokeDiff oil strokes](https://arxiv.org/html/2603.01103v1) | 520 real oil strokes, one artist, DOI 10.21227/t6bd-cs26 | Not stated in paper | Check the DOI page |
| [OpenSketch](https://repository.tudelft.nl/record/uuid:5121447e-588c-4d59-855f-ce9095659e9e) | 400+ product sketches, 12 objects, 7 to 15 designers, 214 with line-type labels, registered to 3D | **CC0** (per repository text, search extract) | **Yes**; pressure content not confirmed |
| [Quick, Draw!](https://github.com/googlecreativelab/quickdraw-dataset) | Crowd doodles, vector | **CC BY 4.0** [read] | Yes with credit, poor quality for art |
| [IAM On-Line](https://fki.tic.heia-fr.ch/databases/download-the-iam-on-line-handwriting-database) | Pen handwriting | Non-commercial research, registration | No |
| [IRISA-KIHT](https://www-shadoc.irisa.fr/irisa-kiht-s-and-kiht-public-datasets) | Handwriting with pressure and time | Research only | No |
| [UJI Pen Characters](https://archive.ics.uci.edu/dataset/160/uji+pen+characters) | Handwritten characters, x/y only | CC BY 4.0 | Yes, no pressure |
| [Creative Flow+](https://www.cs.toronto.edu/creativeflow/license.html) | 3,000 synthetic animated sequences, 40 line styles, with flow, depth, normals | Per folder; CC0 by default, some folders restricted | Partly; useful as *test* data |
| [MyPaint brushes](https://github.com/mypaint/mypaint-brushes) | Classical brush presets, not strokes | Repository field CC0-1.0; Licenses.md refers to per-file terms | Check per file |

- Neural Strokes data (124 drawings, 12 artists) is downloadable but the README states no data licence — [GitHub](https://github.com/DifanLiu/NeuralStrokes) **[read]**

### Inferences
- Best path to a legally clean library: commission or make scans and tablet recordings, with a signed statement releasing them under CC0 or BSD-3. A few hundred strokes per medium suffice for the classical methods here.

### Gaps
- OpenSketch's d3 download page was not opened, so pressure channels and the CC0 file are unverified at source.

## Embedding a small network in a C++ renderer

### Takeaway
Technically easy. For a per-point MLP, hand-written code is enough and adds no dependency; ONNX Runtime or ncnn are only justified for image networks.

### Cited Findings
- **ONNX Runtime** is MIT — [GitHub](https://github.com/microsoft/onnxruntime). Release 1.32.0 (13 Nov 2026) CPU archives: 13.4 MB Linux x64, 38.7 MB macOS arm64, 96.9 MB Windows x64 (compressed, may include symbols) — [releases](https://github.com/microsoft/onnxruntime/releases/tag/v1.32.0) **[read via API]**. Minimal builds drop ONNX-format loading, need the ORT format and can keep only the operators used; the page gives no size figures — [docs](https://onnxruntime.ai/docs/build/custom.html) **[read]**
- **ncnn** is BSD-3-Clause, with zlib and other third-party parts — [LICENSE.txt](https://github.com/Tencent/ncnn/blob/master/LICENSE.txt) **[read]**. Release 20261020: 13.1 MB macOS zip without Vulkan, 12.1 MB Ubuntu 24.04 shared — [releases](https://github.com/Tencent/ncnn/releases/tag/20261020)
- **RTNeural** is BSD-3-Clause C++, made for real-time audio: dense, 1D/2D convolution, GRU, LSTM and common activations; weights load from JSON — [GitHub](https://github.com/jatinchowdhury18/RTNeural) **[read]**. Its paper finds it faster than PyTorch's C++ API for small layers, with PyTorch scaling better for large ones — [arXiv 2106.03037](https://arxiv.org/pdf/2106.03037) **[partly read]**

### Inferences
- **Own measurement, not a source:** a plain C++ template MLP (16 inputs, two hidden layers, 4 outputs, ReLU, `-O3`) on one core of an Apple M5 Pro took about 40 to 50 ns per evaluation with 16 hidden units (612 weights), and about 260 to 290 ns with 32 or 64 units (1,732 and 5,508 weights). One million path samples therefore cost roughly 0.04 to 0.3 s on one core. Weights fit in 2 to 22 KB. This was a quick micro-benchmark, not a tuned result.
- Such an MLP could map (curvature, arc position, length, depth, light) to (width, opacity, offset x, offset y). Bit-exact results across CPUs need care (no fast-math, fixed summation order, own activation functions).
- Feeding neural *surface* features from a 3D shape into a second stroke network is the pattern claimed in US 11,880,913. Hand-computed features instead of a first network would differ from that claim as paraphrased, but US 12,536,715 looks at the training setup.

### Gaps
- No published size for a minimal ONNX Runtime build was found on the official page.

## Legal state relevant to distributing a style library

### Takeaway
Unsettled for generative models, and it differs by country. The risk is easy to avoid: ship styles made from own or CC0 scans plus fitted numbers, and ship no weights trained on third-party art.

### Cited Findings
- **US, training:** on 29 Sep 2026 the Third Circuit affirmed in *Thomson Reuters v. ROSS* that training a competing legal search tool on protected headnotes was not fair use. It is the first federal appeal ruling on AI training; it does not decide generative AI, and district courts remain split on market harm — [Ballard Spahr](https://www.ballardspahr.com/insights/alerts-and-articles/2026/10/third-circuit-addresses-fair-use-in-ai-training-but-leaves-generative-ai-questions-unresolved) **[read]**; opinion at [CourtListener](https://storage.courtlistener.com/recap/gov.uscourts.ca3.125346/gov.uscourts.ca3.125346.93.0.pdf) **[not read]**
- **US, output:** the Copyright Office's Part 2 report (29 Jan 2025) holds that purely AI-generated output is not protected, while human contribution can be, case by case — [Copyright Office](https://www.copyright.gov/newsnet/2025/1060.html) **[search extract]**. The Supreme Court declined *Thaler v. Perlmutter* on 2 Mar 2026, leaving the human-authorship rule in place — [Mayer Brown](https://www.mayerbrown.com/en/insights/publications/2026/03/supreme-court-denies-review-in-ai-authorship-case), [docket 25-449](https://www.supremecourt.gov/docket/docketfiles/html/public/25-449.html) **[search extract]**
- **UK:** on 10 Dec 2026 the Court of Appeal dismissed Getty's appeal against Stability AI: model weights distributed in the UK are not an infringing copy under the secondary-infringement rules. It does not decide whether training on protected images is lawful — [Hackread](https://hackread.com/getty-images-loses-uk-copyright-appeal-stability-ai/) **[read; press source]**; case page via [CMS](https://cms.law/en/int/publication/artificial-intelligence-and-copyright-case-tracker/united-kingdom-getty-images-us-inc-ors-v-stability-ai-ltd)
- **Germany:** the Munich Regional Court (11 Nov 2025, 42 O 14139/24, *GEMA v. OpenAI*) held that song texts memorised in a model are reproductions and that the text-and-data-mining exception did not cover this; the judgment was not final — [CMS](https://cms.law/en/deu/legal-updates/gema-vs.-openai-munich-regional-court-i-issues-landmark-copyright-decision), [Taylor Wessing](https://www.taylorwessing.com/de/insights-and-events/insights/2025/11/gema-v-openai) **[search extracts]**

### Inferences
- UK and German courts differ on whether weights can hold a copy, so weights trained on third-party artwork are a distribution risk in the EU. A model over-fitted to *one artist's* strokes is the case most exposed to a memorisation argument.
- AI-generated brush textures may be free of copyright in the US. That does not block shipping them, but it weakens any licence claim on them and makes origin hard to prove. Scans by a named person with a written release are cleaner.
- **Patents matter more than copyright here.** Watch list: US 11,880,913 and US 12,536,715 (learned 3D line styles), US 10,109,083 (exemplar strokes, rib crossing, corners), US 8,861,869 (PatchMatch), US 9,881,413 and US 10,176,624 (StyLit), US 10,504,267 (temporal guide), US 11,763,507 (Sony ink lines). Reimplementing a paper or using Apache/public-domain code does not remove third-party patents.

### Gaps
- Status of any appeal in *GEMA v. OpenAI*, and of further review in *ROSS* or *Getty*, was not confirmed. EU AI Act duties were not researched.
- No freedom-to-operate search was done; the watch list contains only patents met by chance.

## Ranked directions

### Takeaway
Build data-driven classical brushes first; add example copying second; treat neural parts as optional research.

### Cited Findings
- Evidence for a small fitted model: 7 numbers match or beat a CNN for a marker and equal it for a brush — [Spline-FRIDA](https://arxiv.org/html/2412.00597v2)
- Evidence for a small repeating texture along the path: Disney's fitted 16×32 texture + degree-8 width — [paper](https://igl.ethz.ch/projects/2DGS-vectorization/Paper.pdf)
- Evidence for CPU-speed example copying: StyleBlit — [ar5iv](https://ar5iv.labs.arxiv.org/html/1807.03249)
- Evidence for artist-specific pressure from few strokes: HelpingHand — [paper](https://gfx.cs.princeton.edu/pubs/Lu_2012_HES/Lu_2012_HES.pdf)

### Inferences
1. **Brush asset format** (now): opacity and height textures per pressure level, caps, width profile, jitter statistics, spacing, seed rule. Everything below writes to it.
2. **Scan-to-brush tool** (offline, may be Python because it is not run time): straighten strokes, extract statistics, optional gradient refinement.
3. **Chunk copying along the path** with seeds tied to path and arc length, for media where stamping looks repetitive (charcoal, dry brush, pastel).
4. **Gesture libraries**: own tablet recordings; match by curvature and length to add pressure, tilt and wobble.
5. **Tiny MLP** for width/pressure only if step 4 proves too coarse, and after a patent check.
6. **Not recommended**: GAN or diffusion strokes in the renderer. Instead export guides for people who want to post-process.

### Gaps
- Steps 3 and 4 on 3D scene lines with animation have no direct published test in the sources read; a small prototype is needed.
