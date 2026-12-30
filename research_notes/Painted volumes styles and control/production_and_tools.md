# Stylized smoke, clouds, fire and explosions in production, and what the tools offer (2015 to 2026)

Researched 30 December 2026. Tags: **[staff]** first-hand by people who made the work, **[press]** article text without a named speaker, **[docs]** product manual, **[observed]** read from code or pictures, **[inferred]** my conclusion.

How far each source was read:

- **Read in full text by me:** the Peanuts, Sea of Thieves, *a kite's tale*, *Soul*, *Raya* and the two *Elemental* papers, the DreamWorks cloud slides, the Godzilla S.P article (Japanese), the SideFX Stylized Fire page, the RenderMan, Flair and Blender manual pages.
- **Opened through a page reader that summarizes:** every other link without a mark. Facts are reliable to the level of a summary, exact wording is not.
- **(snippet)**: known from search results only, page not opened or blocked.

Left out because already known: Arcane drawn by hand, Puss in Boots scalloping and holds, Mitchells cards, Into the Spider-Verse cards, Bad Guys two tones, Nimona ribbons, Turning Red break-up, the Houdini 21 threshold recipe, neural transfer on Elemental and Wish. Only new detail on those is given.

## 1. Films and series: what did they do, and what could artists steer?

### Takeaway
Since about 2020 the strongest productions do not filter a simulation. They let a drawing set the silhouette and timing, and use the simulation for motion, depth or secondary detail. Where a simulation does lead, it is run coarse, cut at a threshold, and its detail is put back by drawing. The first-hand accounts agree on two controls above all others: the outline, and how the effect goes away.

### Cited Findings

**The Peanuts Movie (Blue Sky, 2015): a drawing turned into a volume, and holds read from the cast** [staff] — [Gabai and Lai, SIGGRAPH 2015 talk](https://history.siggraph.org/wp-content/uploads/2022/10/2015-Talks-Gabai_Hand-Drawn-looking-volumetric-effects-in-the-Peanuts-Movie.pdf)
- *Look:* Schulz's round poofs and Pigpen's pen-arc dirt, as real volumes.
- *Poof pipeline:* a sequence of 2D drawings gives two point sets, Fill and Edge. Points go into 3D and keep their place in the frame; artists set the depth. Each Fill point gets a radius equal to its distance to the nearest Edge point. The union is a volume whose silhouette is exactly the drawing.
- *Rejected first:* volumes built procedurally to resemble the drawings. They looked good but could not hit the art department's notes on shape, and changing each element to match draw-overs took too long.
- *Pigpen's dirt:* broken down into four parts (pen-stroke arcs, highlights, filler dust, specks), all driven by one particle system so they move together. Semicircles sit on particles, become volumes, and get volumetric noise for uneven line quality. Arcs are extruded away from the camera and used to cut the arcs behind them, so overlaps read cleanly. Highlights are "baked" as volumes of their own, so the look is the same in every light. Specks are scans of original drawings.
- *Named controls of the drawing:* varying line quality, asymmetry, arc overlap. Everything faces the camera on purpose.
- *In time:* a tool compares the incoming character cache from frame to frame. If the geometry did not change, the effect is locked to its previous frame, so it follows a mix of 1s, 2s and 3s without anyone typing it in.

**The Wild Robot and The Bad Guys 2 (DreamWorks, 2024 and 2025): Doodle** [staff]
- Doodle is a set of tools inside a node-based effects package: paint and sculpt in 3D space, change and simulate the drawn geometry procedurally, and turn drawings into reusable 3D sprites for large effects. It is built to work with 3D light and moving cameras — [Losure, SIGGRAPH 2025 abstract](https://history.siggraph.org/?p=227390) (abstract only; the paper is paywalled).
- The drawing can lead the simulation: a drawn explosion emits a smoke simulation, that smoke pushes brush strokes around, and compositing smears the strokes — Jeff Budsberg, [befores & afters 2025](https://beforesandafters.com/2025/01/10/if-you-want-a-painterly-bush-paint-the-bush/).
- Fire: simulated at low resolution, converted to geometry, cut with a threshold, then given drawn detail. Volumes from fluid simulations are deformed by hand-drawn patterns. Explosions and light shafts are processed into brush strokes. Lightning is drawn with a paint tool but has a place in 3D — Budsberg at SIGGRAPH 2025, reported by [CGWORLD (Japanese)](https://cgworld.jp/article/202510-siggraph-roz.html).
- Edges are broken with smears like a dry badger brush; lighters can add paint splatters per shot ("scene sprites") — [befores & afters](https://beforesandafters.com/2025/01/10/if-you-want-a-painterly-bush-paint-the-bush/).
- Lit side and shadow side use different textures: detail appears in key light and is removed in shadow — same interview; for pines the two textures switch with the light, [CGWORLD](https://cgworld.jp/article/202510-siggraph-roz.html).
- "Level of Artistic Detail": shapes simplify with distance from camera, for looks and not for speed — [CGWORLD](https://cgworld.jp/article/202510-siggraph-roz.html).
- Soft, smeared edges broke ordinary flat data passes. The answer was an extended Cryptomatte that stores position, normal and more for each layer in a pixel — [befores & afters](https://beforesandafters.com/2025/01/10/if-you-want-a-painterly-bush-paint-the-bush/); talk by Offertaler et al. [abstract](https://history.siggraph.org/?p=227387) (snippet).
- *Rejected:* render it realistic and filter it afterwards (inefficient and not pleasing); standard deep images (slow, and pixel filtering is lost) — [befores & afters](https://beforesandafters.com/2025/01/10/if-you-want-a-painterly-bush-paint-the-bush/).
- **The Bad Guys 2:** steam and dust no longer fade by opacity. Artists carve the shapes in which they dissipate, as 2D animators do. Some effects are painted frame by frame instead of simulated. Film grain breaks up gradients that look too clean — Matt Baer, [befores & afters 2025](https://beforesandafters.com/2025/11/18/how-the-bad-guys-2-filmmakers-approached-stylization-and-combining-2d-and-3d-fx).
- New detail on **The Bad Guys (2022):** a doodle could be rendered directly, rendered in two tones, or drive a simulation — [VFX Voice](https://www.vfxvoice.com/the-return-of-hand-drawn-and-stylized-effects-animation/).

**Spider-Man: Across the Spider-Verse (Imageworks, 2023)** [staff]
- One effect style per world: Gwen's has sketchy lines and graphic highlights over 3D simulations, 2099 has anime-like 2D smoke, Mumbattan follows Indrajal Comics. The first film's reusable library gave way to drawings made per shot — [Toon Boom interview](https://www.toonboom.com/?p=16859).
- Drawings are exported from Harmony as curves and drive secondary effects in Houdini. A Houdini tool interpolates drawings, so artists draw keyframes only. Shots go 2D to 3D and back to 2D — [Toon Boom](https://www.toonboom.com/?p=16859).
- Lines come as curves lifted off the surface, with sliders for the artist; lighting can change their thickness or remove them. Lines draw on and erase off as the form turns, which refreshes the drawing. *Rejected:* edge detection in shader or compositing — Pav Grochola, [befores & afters 2024](https://beforesandafters.com/2024/01/10/giving-spider-man-across-the-spider-verse-that-crucial-hand-made-quality/). (Characters and sets, not smoke.)
- Painting commands grouped per frame were replayed through the watercolor simulation of Rebelle, with layers for color, water, impasto and masks, and handled in Houdini for Spot — [SIGGRAPH 2023 talk entry](https://history.siggraph.org/?p=129567), [Escape Motions](https://escapemotions.com/blog/from-brush-to-big-screen-role-of-rebelle-in-crafting-spider-man-across-the-spider-verse) (both snippet).
- New detail on **Into the Spider-Verse (2018):** the attempt that failed was particles and spheres eroded by solvers and shaders; it never felt drawn enough. The tool that replaced it gave a library with live viewport preview, delivered smoke tone, smoke layer and hot layer separately, and passed age and alpha to the shader. Explosions often started on 2s and moved to 1s — Ian Farnsworth, [SideFX](https://www.sidefx.com/community/spider-man-into-the-spider-verse/); layer split, [VFX Voice](https://www.vfxvoice.com/the-return-of-hand-drawn-and-stylized-effects-animation/).

**KPop Demon Hunters (Imageworks, 2025): drawn flames as masks for a simulation** [staff] — Filippo Maccari and Nikolaos Finizio, [Toon Boom interview](https://www.toonboom.com/?p=22128)
- Gwi-Ma is a giant of stylized fire. Rough 3D animation set the timing, 2D artists drew the flames, and the drawings became masks for custom stylized fire simulations. Modular 2D fire elements were placed in 3D where more detail was needed.
- Rule of the team: 2D sets design and rhythm, 3D adds depth and detail, compositing ties them together.
- Shape language separates the sides: demon effects are jagged and organic, the heroes' effects glossy.
- Ribbons animated in Harmony were imported as 3D curves and enriched with sparks and glowing edges, keeping the drawn shape.

**Teenage Mutant Ninja Turtles: Mutant Mayhem (Mikros, 2023)** [staff] — Matthieu Rouxel, [befores & afters](https://beforesandafters.com/2023/09/07/we-wanted-to-imply-teenage-imperfection-everywhere/)
- 2D effects were stepped, and the hard part was to keep them from strobing under a handheld camera. Effects, volumetrics and paintings were placed or tracked in 3D in several layers.
- The shader could tone-map and add scribbles, hatching, stepping and color transitions **per light**. Lighters moved the step position and colors; long shots needed animated tweaks.
- *Rejected:* a Photoshop-filter feel, baked light, soft blur of any kind (defocus, motion blur, glow) as too digital. Scribbles replace motion blur.
- A large part of the effects was drawn, the rest 3D, and work began from 2D layouts in Harmony — Mikros pages (snippet, [lead FX interview](https://www.mikrosanimation.com/en/news/behind-the-shell-with-kevin-simorre-lead-fx/), now a 404).

**The Willoughbys (Bron, 2020): sculpted cotton-candy smoke on 2s** [staff] — Helén Ahlberg, [befores & afters](https://beforesandafters.com/2020/04/22/how-the-willoughbys-used-2d-effects-in-a-3d-world)
- Every effect was drawn in 2D first, which fixed timing and shape language. Smoke shapes were then sculpted, given a fiber material, placed by hand and timed on 2s. Fire was sculpted and animated frame by frame.
- Clouds: about six modeled shapes scattered in the scene, with curves wound around them for the cotton look. Trails follow guide curves, with colors kept apart so they do not mix.
- *Rejected:* simulation, except for snow, and motion blur there.

**Soul (Pixar, 2020): how to shade a volume so it reads** [staff] — [Coleman et al., SIGGRAPH 2020](https://graphics.pixar.com/library/SoulVolumetricChars/paper.pdf) (read in an archived copy)
- A shading node looks up a color ramp by the **normals** of the volume and fakes diffuse and specular lobes, instead of integrating real light.
- The normals are deliberately softer than the shape: surface to distance field, dilate, blur repeatedly, back to a surface, then project the normals through the volume from the camera. Projected face normals are blended over that where detail matters.
- Volumes are cut to the camera so hidden layers do not show through. Every shading signal (cheeks, shadow, lips) is a volume of its own.
- Lines clarify a soft body: silhouettes are the zero contour of normal times view direction, made into ribbons facing the camera. Animators control visibility, density and size of the lines.

**Elemental (Pixar, 2023), new detail on control** [staff]
- Animators had sliders for how much the fire roils, its intensity, jaggedness, brightness, and a shift from red to purple. These also fed the simulation — Sanjay Bakshi, [Cartoon Brew](https://cartoonbrew.com/?p=238185).
- A shader carved brushstroke-like ribbons into the volume of Ember's head, and a flowing color line decorates her outline although fire has none — [Cartoon Brew](https://cartoonbrew.com/?p=238185). The outline carving is made for one camera and breaks when the camera moves — [befores & afters 2023](https://beforesandafters.com/2023/06/30/the-ai-volumetric-and-animation-tools-that-helped-make-pixars-elemental-possible/).
- *Rejected:* looping a few fluid frames (did not feel like fire), raw realistic flames, and designing fire in drawings alone.
- The goal in one phrase from the art side was "cusps and curves" in the silhouette. Getting that from the simulation needed so much turbulence that it distracted. So the simulation was kept slow and smooth, and the shaping was a step after it — [Hoffman et al., SIGGRAPH 2023](https://graphics.pixar.com/library/ElementalFire/paper.pdf), [Kanyuk et al., SIGGRAPH 2023](https://graphics.pixar.com/library/ElementalNST/paper.pdf) (both read in archived copies).
- The shaping is a **displacement** of the volume, **masked so it acts mainly on the silhouette** and leaves the core calm. Changing the velocity given to it changes the apparent speed of the fire — Hoffman et al.
- Anger is a rig: it raises the tiling frequency of the style (tighter, sharper flames), blends to a harsher set of style pictures, and speeds up the pattern — Hoffman et al.
- Four painted style pictures were mixed, because each alone failed: one made too many holes and circles, one was too vertical, two together were so sharp the character looked angry — Kanyuk et al.
- Coherence in time was approximated with an **exponential moving average**, far cheaper than the full optimization, which helped cut a frame from 5 GPU minutes to 18 seconds before faster hardware — Kanyuk et al.
- Two simulations: one makes the velocity, a second carries the flame that is seen, so each can be changed alone. Fire also lags one to three frames behind the animation, which had to be corrected — Hoffman et al.

**Raya and the Last Dragon (Disney, 2021)** [staff] — [Navarro and Rice](https://media.disneyanimation.com/technology/publications/2021/stylizing-volumes-with-neural-networks.pdf)
- Artist picks a style image; its patterns go into the density of an energy blast. Runs on particles with persistent ids for coherence, in a camera-normalized space so perspective does not distort the pattern. Offline and learned, so not a fit here.

**a kite's tale (Disney, 2019): painted attributes on cloud shapes** [staff] — [Wright et al.](https://media.disneyanimation.com/technology/publications/2019/2DAnimationintheVRClouds.pdf)
- Artists start from a rough mesh, comb vectors on its surface for the wind direction, and **paint maps** of density, billows, blur and noise type on it, with a live preview. Edge wisps come from a noise shown by view angle.

**DreamWorks clouds, How to Train Your Dragon: The Hidden World (2019)** [staff] — [Lee, SIGGRAPH Asia 2020 course slides](https://history.siggraph.org/wp-content/uploads/2025/09/2020-SA_Courses_Lee_How-to-Train-Your-Cloud.pdf)
- Model the shape, make a level set, displace, add wisps, fill as a volume. The stated design rules: serve the story, believable is not realistic, simpler is better.

**Orion and the Dark (DreamWorks and Mikros, 2024)** [staff] — Scott McKee, [Cartoon Brew](https://cartoonbrew.com/feature-film/bring-on-the-night-a-detailed-look-at-the-stunning-lighting-and-vfx-work-in-dreamworks-orion-and-the-dark-237424.html)
- Dark is an inky cloak: broken edges, opacity that drops when light hits him. Real ink drops were filmed on paper as reference and sometimes used directly. Volumes carried ink trails, but the leading edge of a trail was always a projected, more drawn element.

**Nimona (DNEG, 2023), new detail** [staff] — Archie Donato, [befores & afters](https://beforesandafters.com/2023/07/25/why-the-animated-feature-nimona-could-not-have-been-achieved-without-compositing/)
- *Rejected:* transformations hidden in smoke and dust. The directors wanted a graphic change of shape. Action lines were simulated along the motion arcs because the action was too fast for drawing.

**Turning Red (Pixar, 2022), new detail** [staff] — Carl Kaphan and others, [VFX Voice](https://www.vfxvoice.com/the-return-of-hand-drawn-and-stylized-effects-animation/)
- Clouds are subdivided over time, with the timing of the splits following a modified power law. Velocities are pushed toward the camera plane so shapes spread flat in the picture, and simulated velocity is mixed with sculpted velocity.

**Godzilla Singular Point (2021): the other route, a plain simulation made to belong** [staff] — [CGWORLD (Japanese)](https://cgworld.jp/feature/202106-godzillasp-3.html)
- Explosions come from Phoenix FD, FumeFX and an EmberGen library with little styling of the volume. The anime look is held by painted 2D backgrounds, which are **repainted in the light of the explosion** so both belong together.

**Wolfwalkers (2020):** fire and smoke were drawn, shapes simplified and made angular, with scratchy frame-by-frame texture — effects lead Narissa Schander (snippet, found through [Yahoo/TheWrap](https://news.yahoo.com/wolfwalkers-cartoon-saloon-made-most-201825287.html)).

**Klaus (2019):** a tool tracks light and shadow shapes onto the drawn lines, and a second one gives oil, watercolor or wash with control of brush size and type — [80.lv](https://80.lv/articles/klaus-look-development-simulating-3d-effects-in-2d/) [press]. Nothing found on its smoke.

**Blue Eye Samurai (2023):** heavy volumetric light on characters was avoided to keep the 2D look; values are planned light over dark or dark over light — Toby Wilson, [VFX Voice](https://www.vfxvoice.com/?p=13139779) [staff]. Nothing found on how its smoke or fire was made.

### Inferences
- [inferred] Three pipelines cover nearly everything found: (a) the drawing owns the outline and the volume fills it (Peanuts, KPop, Doodle), (b) a coarse simulation cut at a threshold with detail put back (Wild Robot fire, Houdini), (c) drawn or sculpted elements placed in 3D (Willoughbys, Spider-Verse, TMNT). The renderer today does (b). Adding (a) as a mask or guide curves is the largest gain in control.
- [inferred] Soul's separation is the most transferable shading idea: the field that decides *light* is smoothed much more than the field that decides the *outline*.

### Gaps
- No first-hand source found on smoke or fire style for: Strange World, Moana 2, Entergalactic, Love Death + Robots, Flow, Studio Orange, Ne Zha 2 (only promotional press about an "ink wash engine"), Wish beyond the known talk, Dog Man.
- The ACM papers on Doodle and Repainting the Spider-Verse were blocked; abstracts and interviews were used.

## 2. Games: which shader tricks carry over?

### Takeaway
Games solved the "do not fade" problem first: opaque shapes eaten away by a threshold that rises with age, and separate curves for fire, shading and dissolve. Most accounts are by artists recreating a look, not by the studios.

### Cited Findings
- **Sea of Thieves (Rare, 2018)** [staff]: raymarching was rejected for cost and lack of control. Clouds are opaque meshes with light per vertex, drawn to a small buffer, blurred together with their depth, and laid back with a distortion texture. The mix of coarse and fine noise depends on distance, and **far clouds get an alpha threshold** for a cartoon edge while near ones stay soft. Level artists place zones of high and low pressure that open or fill the sky. Skull-shaped clouds are just meshes — [Ang et al., SIGGRAPH 2018](https://history.siggraph.org/wp-content/uploads/2022/09/2018-Talks-Ang_The-Technical-Art-of-Sea-of-Thieves.pdf).
- **Breath of the Wild style explosion** (recreation by Gregory Silva, not Nintendo) [staff of the recreation]: one drawn smoke texture packs four masks: shading, fire noise, erosion noise, outline. Four curves over life drive fire erosion, how much shadow the smoke has, alpha erosion, and the rotation of the erosion noise through a twirl flow map. Five stages: three very fast, two slow — [80.lv 2018](https://80.lv/articles/making-zelda-like-vfx-with-unity).
- **Depth trick for lobes and dissolve** (Quirkbit developer) [staff]: a sphere pushed out by 3D noise, faster at the top. Pixels are clipped, never blended: threshold = 0.15 + noise − age. Swirl by rotating the noise space around three random axes. Light is cheap: places pushed out are light, valleys dark. Color follows a gradient over age — [devlog](https://quirkbit.itch.io/adrift-arena/devlog/122433/creating-stylised-explosions).
- **One material with parameters** (forum artist Brais): posterize, inflate, noise, dissolve with a glowing edge, gradient over life, fake light, swirl. A second copy with inverted faces and another color makes the inside read differently from the outside — [realtimevfx](https://realtimevfx.com/t/brais-sketchbook/31406).
- **Matching the fade mask to the form** (Simon Trümpler, on The Showdown Effect): the erosion pattern should follow the same structure as the normals; a mismatch destroys the sense of volume while the smoke goes away — [simonschreibt.de](https://simonschreibt.de/gat/stylized-vfx-in-rime/) [staff]. RiME's own fire and smoke are explained there only in video. Its fire is simple textures with UV distortion and its smoke geometry with changed normals — [Unreal Fest page](https://www.unrealengine.com/events/unreal-fest-europe-2018/stylized-vfx-in-rime) (snippet).
- **Stepped time inside the shader**: procedural fire that imitates a drawn flipbook by quantizing time — Mirza Beig, [80.lv 2024](https://80.lv/articles/check-out-this-fully-procedural-stylized-fire-vfx-made-with-shaders) [press].
- **Six-way lighting**: smoke is baked under six lights and mixed at run time. Remapping the lightmaps gives denser or more stylized looks from one bake; an optional mask turns smoke into fire. Weak point: it looks flat — [Unity](https://unity.com/blog/engine-platform/realistic-smoke-with-6-way-lighting-in-vfx-graph) [staff].
- **League of Legends rules**: hand-paint shapes, do not stack many transparent ones, keep pure black and white out of the body, save the brightest value for the impact, non-linear timing, and clear away quickly — [VFX Apprentice summary](https://www.vfxapprentice.com/blog/10-league-of-legends-vfx-design-tips) [press; the Riot PDF itself now redirects].

### Inferences
- [inferred] A per-pixel tone map can use erosion directly: compare opacity with a pattern plus an age or density term, instead of blending. Depth gives a point in space on which to anchor the pattern, so it holds under a moving camera.

### Gaps
- No studio source found on smoke or explosions in Wind Waker, Breath of the Wild, Guilty Gear, Hi-Fi Rush, Genshin, Okami, Hades or Gris. The talks that exist cover characters and lines. A forum reader judged one Guilty Gear Strive effect to be drawn flipbooks ([realtimevfx](https://realtimevfx.com/t/please-help-me-reverse-engineer-this-effect-from-guilty-gear-strive/30609), snippet).

## 3. Tools: what exactly is there for volumes?

### Takeaway
No mainstream toon shader found shades a volume directly. The usual answer is to turn it into a mesh first. Two products truly work on the volume or its picture: Houdini (Copernicus) and EmberGen, and EmberGen exposes by far the most style controls.

### Cited Findings: tools that do something for volumes
- **Houdini Copernicus** [docs]. The Integrate Volume node takes a VDB and a camera and returns one value per pixel: **integral, transmittance, minimum or maximum**. Controls: input range, a density ramp that can be clamped or **periodic**, scale, near and far limits per pixel, step size, jitter, cutoff — [node page](https://www.sidefx.com/docs/houdini/nodes/cop/integratevolume.html). The Stylized Fire tool (still in the Houdini 22 manual) has three things to turn: Iso on `monotosdf` for the size of a layer, range and ramp on `monotorgb` for color, and a switch that holds even frames — [shelf page](https://www.sidefx.com/docs/houdini/shelf/spyro_stylizedfire.html). It has no light, no strokes and no motion-carried texture.
- **EmberGen** [docs] — [node list](https://docs.jangafx.com/embergen/pages/references/node_list.html). Whole-picture styles: Kuwahara, Anisotropic Kuwahara, Colored Thin, Thick, High Contrast and Colored Thick Strokes (flow smoothness, stroke length and width, contrast), edge detection by alpha or Sobel, pixels. Quantization apart for RGB, hue, saturation and value, with dither patterns; remap to a gradient or use the gradient as a palette. In the volume: density limits and clamps, translucency sharpening, shadow sharpness, powder effect, occlusion with a color of its own, and fire masked by smoke density with separate weights for low, medium and high detail.
  - Artist recipe for anime explosions: large voxels, large but weak forces so the silhouette stays clean, density remapped, thin strokes with low quantization, strong occlusion, and a high **smoke dilate** to fill small holes — Nello Fontani, [80.lv](https://80.lv/articles/making-anime-inspired-stylized-3d-explosions-with-jangafx-s-embergen) [staff].
- **Blender** [docs]. Geometry nodes have Volume to Mesh, Grid to Mesh, and distance-field operations (offset, fillet, mean, median, Laplacian, curvature), so smoothing and rounding a smoke shape needs no add-on — node list in the [manual](https://docs.blender.org/manual/en/latest/render/eevee/limitations/nodes_support.html). The Line Art modifier takes Mesh, Text, Curve and Surface objects; **volumes are not in its list** — [manual](https://docs.blender.org/manual/en/latest/grease_pencil/modifiers/generate/line_art.html). EEVEE lists Toon BSDF as unsupported, and its volumes have single scattering only and cast no shadow on solids — [nodes](https://docs.blender.org/manual/en/latest/render/eevee/limitations/nodes_support.html), [limits](https://docs.blender.org/manual/en/latest/render/eevee/limitations/limitations.html). In practice smoke is rendered as its own pass and filtered with Kuwahara — [80.lv 2026](https://80.lv/articles/how-to-achieve-a-2d-look-with-3d-smoke) [press].
- **V-Ray / Phoenix**: smoke can be drawn as an isosurface or mesh, which takes any material and so also a toon one; VRayToon itself draws only outlines — [3ds Max docs mirror](https://initdc.github.io/VMAX_docs/VRayVolumeGrid.html) (snippet).
- **Unity**: six-way lighting with remapping, see section 2. No toon mode for volumes found.

### Cited Findings: tools with nothing, or nothing documented, for volumes
- **Arnold toon**: Autodesk support stated that volumes, motion blur, depth of field and the VR camera do not work with the Toon shader; the workaround is volume-to-mesh — [forum](https://forums.autodesk.com/t5/arnold-for-cinema-4d-forum/toon-shader-volumes/td-p/11058105) (snippet, thread from about 2021; not confirmed for the newest release).
- **RenderMan Stylized Looks**: a per-pixel process after the render that quantizes a signal **per light** and adds lines and up to eight hatching layers. The four manual pages I read (Stylized Looks 26, Lines, Hatch and Light Control 27) never mention volumes, and several signals are based on surface normals and curvature — [Stylized Looks](https://rmanwiki-26.pixar.com/space/REN26/19661559/Stylized+Looks), [Hatch Control](https://rmanwiki-27.pixar.com/space/REN27/869007420/Stylized+Hatch+Control) [docs]. So: undocumented, not proven impossible.
- **Redshift Toon**: ramps for base, reflection and rim, light lists; the page does not mention volumes, which have a separate physical shader — [Maxon](https://help.maxon.net/r3d/katana/en-us/Content/html/Material+Toon.html.md) [docs].
- **Octane toon**: a user could not get it to shade a VDB and was pointed to meshing — [Otoy forum](https://render.otoy.com/forum/viewtopic.php?p=390076) (snippet).
- **Flair (successor of MNPR)**: stylized objects must be meshes. Only global effects reach other things in the viewport. Its painting of style on vertices also needs vertices — [limitations](https://docs.artineering.io/flair/limitations/) [docs].
- **Unreal**: experimental Substrate Toon Shading in 5.8, with ramps, dither, hatching in self-shadow — release notes (snippet). A guide lists translucency as a rough edge and does not cover volumes — [StraySpark](https://www.strayspark.studio/blog/substrate-toon-shader-ue5-8-tutorial) [press].
- **Pencil+ 4**: no statement about smoke or volumes found; line detection is described for polygon edges ([PSOFT](https://psoft.co.jp/en/product/pencil), snippet).

### Table: the controls artists have

| Tool | On volumes? | Shape | Tone and light | Color | Edge and line | Texture and stroke | Time | Local control |
|---|---|---|---|---|---|---|---|---|
| Houdini Stylized Fire / Integrate Volume | Yes, by ray sum | Iso level, density range, ramp | None | Range and ramp | Only what Iso gives | None built in | Hold even frames, on or off | Near and far limits per pixel; any image node |
| EmberGen | Yes | Voxel size, dilate, density limits, translucency sharpening | Shadow sharpness, occlusion, powder, scattering | Gradient by density or heat, palette, quantize hue, value, saturation | Edge detect by alpha or Sobel | Four stroke styles, two Kuwahara | No hold found in the pages read | Fire masked by smoke |
| Blender | Through a mesh, or a filter on a pass | Distance-field offset, fillet, blur, median | Toon on the mesh | Ramps on the mesh | Line Art on the mesh | Kuwahara, Grease Pencil | By nodes | Attributes on the mesh |
| V-Ray / Phoenix | Through isosurface or mesh | Iso level | Toon material | Toon material | VRayToon outlines, width in pixels or world | None found | None found | None found |
| Unity six-way | Baked smoke pictures | At bake | Lightmap remap | Color, absorption | None | None | Flipbook | Per particle |
| RenderMan Stylized Looks | Not documented | – | Steps per light | Ramps | Thickness and color by light, object or albedo | 8 hatching layers, remap, jitter | Coherent under projection | Per object, or a light as a brush |
| Arnold toon | No | Volume to mesh first | Ramps | Ramps | Contour filter | None | – | – |
| Redshift, Octane toon | Not documented / no | Mesh first | Ramps, light lists | Ramps | Contour on surfaces | None | – | – |
| Flair | Global effects only | – | – | – | Global only | Watercolor, hatching for meshes | – | Painted on vertices, meshes only |
| Unreal Substrate Toon | Not documented | – | Ramp, dither | Toon profile | – | Hatching in shadow | – | – |
| DreamWorks Doodle (in-house) | Yes | Draw it | Two tones, or lit in 3D | Artist | Drawn | Strokes pushed by smoke | Drawn | Everything, by hand |

### Gaps
- About five sixths of the EmberGen node page was read; a node for hold or posterize may be in the rest. Karma has no toon volume documentation that I could find.
- No tool found exposes scallop size, a dissolve by break-up, or guide curves for tones. [inferred] That is open ground.

## 4. Concepts that recur, and what they mean in practice

### Takeaway
Nine ideas come back again and again, independent of studio and software.

### Cited Findings
| Concept | Who says it | What the artist gets |
|---|---|---|
| **Shape language per world or character** | [Across the Spider-Verse](https://www.toonboom.com/?p=16859), [KPop](https://www.toonboom.com/?p=22128), [Willoughbys](https://beforesandafters.com/2020/04/22/how-the-willoughbys-used-2d-effects-in-a-3d-world) | A chosen vocabulary: jagged, round, cotton, diamond |
| **Outline first** | [Peanuts](https://history.siggraph.org/wp-content/uploads/2022/10/2015-Talks-Gabai_Hand-Drawn-looking-volumetric-effects-in-the-Peanuts-Movie.pdf), [KPop](https://www.toonboom.com/?p=22128), [Elemental](https://beforesandafters.com/2023/06/30/the-ai-volumetric-and-animation-tools-that-helped-make-pixars-elemental-possible/) | Draw the outline, or carve it |
| **Break up, do not fade** | [Bad Guys 2](https://beforesandafters.com/2025/11/18/how-the-bad-guys-2-filmmakers-approached-stylization-and-combining-2d-and-3d-fx), [Turning Red](https://www.vfxvoice.com/the-return-of-hand-drawn-and-stylized-effects-animation/), [games](https://80.lv/articles/making-zelda-like-vfx-with-unity) | Size and timing of the pieces |
| **Layers with their own life** (tone, body, heat) | [Spider-Verse](https://www.vfxvoice.com/the-return-of-hand-drawn-and-stylized-effects-animation/), [Silva](https://80.lv/articles/making-zelda-like-vfx-with-unity) | Different timing and edges for each |
| **Few tones, set per light** | [TMNT](https://beforesandafters.com/2023/09/07/we-wanted-to-imply-teenage-imperfection-everywhere/), [RenderMan](https://rmanwiki-26.pixar.com/space/REN26/19661559/Stylized+Looks) | Where the step falls, per shot |
| **Held frames that match the cast** | [Peanuts](https://history.siggraph.org/wp-content/uploads/2022/10/2015-Talks-Gabai_Hand-Drawn-looking-volumetric-effects-in-the-Peanuts-Movie.pdf), [Spider-Verse](https://www.sidefx.com/community/spider-man-into-the-spider-verse/) | 1s, 2s, 3s, changing inside a shot |
| **Curves and fields as guides** | [Spider-Verse](https://www.toonboom.com/?p=16859), [Turning Red](https://www.vfxvoice.com/the-return-of-hand-drawn-and-stylized-effects-animation/), [kite's tale](https://media.disneyanimation.com/technology/publications/2019/2DAnimationintheVRClouds.pdf) | Direction and flow |
| **Painted attributes** | [kite's tale](https://media.disneyanimation.com/technology/publications/2019/2DAnimationintheVRClouds.pdf), [Flair](https://docs.artineering.io/flair/limitations/) (meshes) | Where to be crisp, soft, dense |
| **Less with distance and in shadow** | [Wild Robot](https://cgworld.jp/article/202510-siggraph-roz.html), [Sea of Thieves](https://history.siggraph.org/wp-content/uploads/2022/09/2018-Talks-Ang_The-Technical-Art-of-Sea-of-Thieves.pdf) | Detail as a means to lead the eye |

### Gaps
- "Scalloped" as a term was found only for Puss in Boots. Others describe the same thing as poofs, lobes or puffs. No production published how it computes scallops.

## 5. What was tried and rejected, and why

### Takeaway
The same four things fail everywhere: filtering a realistic render, letting the simulation design the shape, fading by opacity, and CG softness.

### Cited Findings
| Rejected | By | Reason | Used instead |
|---|---|---|---|
| Procedural volumes made to resemble drawings | [Peanuts](https://history.siggraph.org/wp-content/uploads/2022/10/2015-Talks-Gabai_Hand-Drawn-looking-volumetric-effects-in-the-Peanuts-Movie.pdf) | Could not hit shape notes | Volume built from the drawing |
| Spheres and particles eroded by solvers | [Into the Spider-Verse](https://www.sidefx.com/community/spider-man-into-the-spider-verse/) | Never felt drawn | Layered drawn elements |
| Realistic render, then a filter | [Wild Robot](https://beforesandafters.com/2025/01/10/if-you-want-a-painterly-bush-paint-the-bush/), [TMNT](https://beforesandafters.com/2023/09/07/we-wanted-to-imply-teenage-imperfection-everywhere/), [Puss in Boots](https://beforesandafters.com/2023/01/11/heres-how-dreamworks-lent-a-whole-new-brand-of-stylized-look-and-feel-to-puss-in-boots-the-last-wish/) | Looks like a filter, wasted detail | Paint decided per element |
| Fading by opacity | [Bad Guys 2](https://beforesandafters.com/2025/11/18/how-the-bad-guys-2-filmmakers-approached-stylization-and-combining-2d-and-3d-fx) | Reads as CG | Carved shapes |
| Everything repainted every frame | [Puss in Boots](https://beforesandafters.com/2023/01/11/heres-how-dreamworks-lent-a-whole-new-brand-of-stylized-look-and-feel-to-puss-in-boots-the-last-wish/); also the Wild Robot production designer, [Creative Bloq](https://www.creativebloq.com/3d/3d-animation/creating-the-artisan-aesthetic-for-the-wild-robot) | Noise, distracting | Texture held in a reference space |
| One technique for smoke and fire | [Puss in Boots](https://beforesandafters.com/2023/01/11/heres-how-dreamworks-lent-a-whole-new-brand-of-stylized-look-and-feel-to-puss-in-boots-the-last-wish/) | Scalloping did not fully work for some fire | Developed further, plus drawing |
| Looped fluid frames | [Elemental](https://beforesandafters.com/2023/06/30/the-ai-volumetric-and-animation-tools-that-helped-make-pixars-elemental-possible/) | Did not feel like fire | Real simulation, then styled |
| Blur, defocus, glow | [TMNT](https://beforesandafters.com/2023/09/07/we-wanted-to-imply-teenage-imperfection-everywhere/) | Too digital | Scribbles |
| Edge detection in the picture | [Across the Spider-Verse](https://beforesandafters.com/2024/01/10/giving-spider-man-across-the-spider-verse-that-crucial-hand-made-quality/) | Not how artists draw | Curves in 3D |
| Raymarched clouds | [Sea of Thieves](https://history.siggraph.org/wp-content/uploads/2022/09/2018-Talks-Ang_The-Technical-Art-of-Sea-of-Thieves.pdf) | Cost and control | Lit meshes, blurred |
| Clean gradients | [Bad Guys 2](https://beforesandafters.com/2025/11/18/how-the-bad-guys-2-filmmakers-approached-stylization-and-combining-2d-and-3d-fx) | Too clean | Grain |

### Inferences
- [inferred] Sources disagree on repainting: Puss in Boots and The Wild Robot avoid it, while hand-drawn effects boil by nature. It works for short events and fails for large, standing areas. Make it a setting, off for clouds and haze.

## 6. Ranking: ten production ideas for a CPU stroke renderer with a per-pixel tone map (opacity, light, heat, depth)

### Takeaway
All ten work on the maps that exist. Ranked by effect on the look and gain in control against effort; the ranking and every implementation note are **[inferred]**, the production source is named for each.

### Inferences
1. **Break up instead of fading.** Cut opacity against a cell or stroke pattern whose level rises as the smoke thins, so thin smoke becomes fewer, smaller pieces of full paint. Anchor the pattern to the point in space that depth gives. *Controls:* piece size, when it starts, how ragged. *From:* Bad Guys 2, Turning Red, game erosion. *Risk:* the pattern does not travel with the smoke without velocity; held frames hide that.
2. **Smooth light much more than the outline.** Two blur radii: small for opacity, large for the field that gives light, with a slight dilate first. Gives big calm tones inside a lively edge. *Controls:* outline smooth, form smooth, fill holes. *From:* Soul's soft normals, EmberGen dilate. *Cost:* small, the highest value for the least work.
3. **Artist guides that add, cut or shift the tones.** A mask picture, or curves and spheres in the scene, that raise or lower opacity, light or heat before the cut. *Controls:* strength, softness, which map. *From:* KPop masks, Doodle, Elemental's carved outline, Sea of Thieves pressure zones. The largest gain in control. Shapes in the scene hold under a moving camera, masks do not.
4. **Layers for smoke, shadow and heat with their own settings.** Each its own cuts, smoothing, medium, edge and hold. Heat should not use the smoke's shape recipe. *From:* Spider-Verse's three layers, Silva's separate curves, Puss in Boots finding that fire needs its own.
5. **Scalloped edge as a real parameter.** Push the border in and out with a shape pattern, masked to the silhouette, or rebuild a tone's shape as a union of discs: at points inside the shape take the distance to its edge as radius, keep only discs above a size, spaced along the border. Gives round lobes; triangles or flame shapes instead of discs give jagged ones. *Controls:* lobe size, variation, overlap, jaggedness. *From:* the Peanuts fill-point recipe, turned around, and Elemental's masked displacement, without its neural part. *Risk:* discs must persist from frame to frame or they pop.
6. **Holds that follow the scene.** On 1s, 2s, 3s or 4s per volume, able to change in the shot, and an automatic mode that holds while a chosen object does not move. *From:* Peanuts, Into the Spider-Verse. Easy, and hides flicker. The camera can still move on 1s if the paint is placed by depth; TMNT names strobing under a moving camera as the danger.
7. **Crispness and detail by depth.** Far: harder cut, fewer tones, larger shapes. Near: softer, more strokes. Or the reverse as a focus control. *Controls:* two distances and what changes between them. *From:* Sea of Thieves, Wild Robot's level of artistic detail.
8. **A different brush in light and in shadow.** Strokes and texture on the lit side, flat calm paint in the dark, or hatching only in shadow. *Controls:* medium, stroke density and size per tone. *From:* Wild Robot, Peanuts highlights, Unreal and RenderMan hatching.
9. **Lines inside the smoke.** Where depth jumps between lobes, draw a fold line that starts strong and tapers; hidden parts are cut by the lobe in front. A periodic ramp on opacity gives stacked contour lines for an abstract, woodcut-like look. *Controls:* smallest depth step, length, taper. *From:* Peanuts arcs, Soul silhouettes, Houdini's periodic ramp.
10. **Light for the shot, not for the scene.** A light direction per volume, light from pushed-out against sunken places when no light helps, step positions that can be animated, plus a map of the glow the fire throws on its surroundings for the host to use. *From:* TMNT per-light steps, Quirkbit's peaks and valleys, Godzilla S.P's repainted backgrounds.

Close behind: palette quantized by hue or value and grain in the paint (EmberGen, Bad Guys 2); velocity flattened into the picture plane for stroke direction (Turning Red); smeared, dry-brush edges (Wild Robot); another color for the inside of a lobe (Brais).

Suggested order: 2, 6, 1, 4 first, since they need no new input from the artist, then 3 and 5, which bring the control.

### Gaps
- None of these was built or measured here. How 1 and 5 behave in motion can only be judged from rendered sequences.
