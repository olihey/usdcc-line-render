# Production looks and hand inking: how expressive lines are made in film, games, comics and technical illustration

Reading notes. Checked December 2026. Tags used below:
- **[studio]** a named crew member, studio paper or studio slide deck said it.
- **[manual]** product documentation.
- **[commentary]** journalist, teacher or third party.
- **[snippet]** seen only in a search-result extract, not read on the page. Treat as a lead.

Most web pages were read through a page-summarising fetch tool, so paraphrases of articles may miss nuance. These PDFs were read as extracted text: Paperman, Wish (two talks), Peanuts (Heller), Noris 2011, Active Strokes, Isophote Distance, Winkenbach & Salesin, Memphis drawing standards.

## 1. Films and series: how were drawn-looking 3D lines made?

### Takeaway
Studios used five families of method: 2D drawing carried by motion fields (Paperman), rigged or drawn 3D curves (Spider-Verse, Bad Guys, Mutant Mayhem), learned prediction of an artist's curves (first Spider-Verse), procedural curves offset from the surface that redraw themselves (Across the Spider-Verse), and image-space edge detection in comp (Wish). The recurring lesson is that lines glued to geometry end up in the wrong place. Studios that generated lines from edges then spent effort removing them, and the best-regarded looks gave a line its own life: drawing on, erasing off, tapering and sitting off the surface.

### Cited Findings

**Paperman / Meander (Disney, 2012): 2D drawing carried by motion fields**
- Forward and backward motion fields are rendered per frame and per element. Each pixel stores the 2D offset to the next or previous frame. Artists draw vector strokes over the CG render and the fields move them. [studio] — [Whited et al. 2012](https://media.disneyanimation.com/uploads/production/publication_asset/122/asset/pman.pdf)
- "Silhouette ribbons": the character is split into cylinder-like parts and each silhouette is offset perpendicular to the view. A loosely drawn outline outside the body still follows the right limb, even with an arm in front of the body. The field can also be dilated in the image. [studio] — [Whited et al. 2012](https://media.disneyanimation.com/uploads/production/publication_asset/122/asset/pman.pdf)
- "Motion pasting" carries strokes from one frame through the next frames. "Motion betweening" matches strokes of two key drawings with linear programming, moves one forward and the other backward, and blends them, favouring the nearer key. [studio] — [Whited et al. 2012](https://media.disneyanimation.com/uploads/production/publication_asset/122/asset/pman.pdf)
- Stroke texture is a tiled paper texture moved by the same fields, with a "boil" parameter that sets how much it changes over time. [studio] — [Whited et al. 2012](https://media.disneyanimation.com/uploads/production/publication_asset/122/asset/pman.pdf)
- The authors note that few new strokes were needed even though the lines only loosely match the 3D model. [studio] — [Whited et al. 2012](https://media.disneyanimation.com/uploads/production/publication_asset/122/asset/pman.pdf)
- Meander is described as a hybrid vector/raster animation system started in 2010; it received a SciTech award in 2017 and was reused on Moana for tattoo clean-up. [studio, snippet] — [Disney Animation](https://disneyanimation.com/technology/meander-1/)

**Spider-Man: Into the Spider-Verse (Sony Pictures Imageworks, 2018): drawn curves plus learned prediction**
- Pav Grochola's reasons for the approach: toon shaders looked mechanical because artists do not work from a small rule set; lines painted into textures broke when the character turned, especially at the jaw. [studio] — [fxguide](https://www.fxguide.com/?p=246246)
- Paperman-style screen-space velocity fields were tried and rejected as cumbersome with overlapping geometry (a hand crossing a face), and because drawings could not be stored and reused across shots. [studio] — [fxguide](https://www.fxguide.com/?p=246246)
- Manual mode: the artist draws on the character, then nudges curves with a soft brush in 2D screen space. Nudges are keyed and interpolated automatically in screen or UV space and mapped back to 3D. [studio] — [fxguide](https://www.fxguide.com/?p=246246)
- Learned mode: scikit-learn's GradientBoostingRegressor predicts how curve points move in an arbitrary UV space. Inputs are relative camera angle, deformation and expression. It gives a first pass that artists then correct. [studio] — [fxguide](https://www.fxguide.com/?p=246246)
- Training data: about 600 hand-drawn frames per character from turntables with expression changes, plus a second set made by correcting the first model's predictions. The second model was better; no error metric was published. [studio] — [fxguide](https://www.fxguide.com/?p=246246)
- Two line types: acting lines (expression) and form lines (structure), both independent of the geometry. Acting lines start as hand-drawn strokes with illustration-style taper and become animatable curves; artists adjust weight and taper. Animators used them instead of sculpted wrinkles. [studio] — [VFX Voice](https://vfxvoice.com/?p=5908138)
- Shadows were often built from hatching with thick-to-thin lines; halftone and hatching were mostly done in comp from render passes. [studio] — [VFX Voice](https://vfxvoice.com/?p=5908138)

**Spider-Man: Across the Spider-Verse (2023): Kismet**
- Kismet is a Houdini tool that outputs curves offset from the surface, so lines sit in 3D around the silhouette. It is driven by dials and sliders. Lighting can thin or remove curves. [studio] — [befores & afters, Jan 2024](https://beforesandafters.com/2024/01/10/giving-spider-man-across-the-spider-verse-that-crucial-hand-made-quality/)
- Lines "draw on" and "erase off" as the character turns. This was needed because lines fixed to the geometry ended up in the wrong place when limbs moved. [studio] — [befores & afters, Jan 2024](https://beforesandafters.com/2024/01/10/giving-spider-man-across-the-spider-verse-that-crucial-hand-made-quality/)
- Hand-drawn curves from Blender on key frames were interpolated and combined with procedural Houdini curves. The learned face-line tool from the first film was improved and also used for one-off jobs such as garment folds. [studio] — [befores & afters, Jan 2024](https://beforesandafters.com/2024/01/10/giving-spider-man-across-the-spider-verse-that-crucial-hand-made-quality/)
- Scale: per-character templates ran automatically when animation was published, so artists rarely tuned lines per shot across about 1,000 shots. The "hundred million lines" figure in the article reads as a figure of speech. [studio] — [befores & afters, Jan 2024](https://beforesandafters.com/2024/01/10/giving-spider-man-across-the-spider-verse-that-crucial-hand-made-quality/)
- The film had a dedicated inking team. Line types included clean architectural, messy sketch, painterly, textured, and lines attached to lights so that cast shadows filled with linework. The Vulture had about four layers of linework. [studio] — [befores & afters, Jun 2023](https://beforesandafters.com/2023/06/28/this-was-the-first-cg-animated-movie-ive-ever-heard-of-that-actually-had-a-dedicated-inking-team/)
- Lines had to stay in step with mixed frame rates, from 1s to 6s; Spider-Punk was pushed to 4s and 6s. [studio] — [befores & afters, Jun 2023](https://beforesandafters.com/2023/06/28/this-was-the-first-cg-animated-movie-ive-ever-heard-of-that-actually-had-a-dedicated-inking-team/)
- Kismet also made sketch lines that run past object edges. Hatching on Ben Reilly followed muscle curvature through painted flow maps. A MaskToInk tool made plain masks look like wet ink. [studio/vendor] — [Foundry](https://www.foundry.com/insights/film-tv/across-the-spider-verse-nuke-mari-katana)
- The SIGGRAPH 2023 talk says artists can explicitly animate and redraw lines while the lines still follow the animation. Only the abstract was available. [studio] — [SIGGRAPH archive](https://history.siggraph.org/learning/linework-in-spider-man-across-the-spider-verse-by-grochola-maccari-lee-and-boulet-gilly)
- April 2026: Imageworks' linework tools Superdraw and Kismet received an Academy Technical Achievement award (St. Clair, Davignon, Grochola, Boulet-Gilly). — [befores & afters, Apr 2026](https://beforesandafters.com/2026/04/28/how-the-artistic-innovations-behind-the-spider-verse-films-led-to-a-scientific-and-technical-award/)

**The Mitchells vs. the Machines (Imageworks, 2021)**
- Facial lines were animated by hand. The learned line tool was not used because the character designs lacked the form lines (nose bridge, chin) it was built for. Outlines that float off the surface could be pulled in with dials. The machine world switches to clean, sharp lines as a story contrast. [studio] — [ACM SIGGRAPH blog](https://blog.siggraph.org/?p=13404)

**Wish (Disney, 2023): edge detection in comp**
- "Depth lines" come from edge detection on geometry depth and give major silhouettes. "Normal lines" come from edges in surface normals. "Custom lines" come from an RGB map such as a hair clump map. Line colour is driven by a map or expression. [studio] — [Kaur & Stratton 2024](https://cdn.disneyanimation.com/uploads/publications/WishCharStylization_sig2024_talk.pdf)
- Because lines appear at hard edges and creases, modelling, rigging, grooming and cloth were changed so that lines appeared only where wanted; folds were limited in simulation. [studio] — [Kaur & Stratton 2024](https://cdn.disneyanimation.com/uploads/publications/WishCharStylization_sig2024_talk.pdf)
- Linework strongly changes a character's perceived age (lips, hands, face). Extra lines for knuckles and wrinkles were separate modifiers that lighters switched on for close-ups. For distant crowds, lines were offset from the bodies. [studio] — [Kaur & Stratton 2024](https://cdn.disneyanimation.com/uploads/publications/WishCharStylization_sig2024_talk.pdf)
- What broke: generating many lines and erasing most of them was inefficient, so artists often removed computed lines and drew a few by hand. Slightly off-straight architecture made lines shimmer, treated with a seven-frame denoiser using motion vectors. Comps became much heavier. Lines rendered directly in the renderer arrived late and were used in only a shot or two. [studio] — [befores & afters, Nov 2023](https://beforesandafters.com/2023/11/22/its-actually-what-an-illustrator-wouldve-done/)

**The Bad Guys (2022), The Bad Guys 2 (2025), The Wild Robot (2024) (DreamWorks)**
- Some of Wolf's expression lines were built into the rig so animators could move them; others were painted into the fur. The studio also wanted to add linework late. [studio] — [VFX Voice](https://vfxvoice.com/dreamworks-animation-hangs-out-with-the-bad-guys/)
- On the first film JP Sans drew all animation lines by hand, and hatch lines on Wolf's shoulder rim light were a manual task per shot. The sequel added a post-lighting workflow for hand-drawn lines, tears and sweat. Drawn lines have to look as if one artist made them. [studio] — [befores & afters, Nov 2025](https://beforesandafters.com/2025/11/18/how-the-bad-guys-2-filmmakers-approached-stylization-and-combining-2d-and-3d-fx)
- Motion blur was reduced in favour of trained smears, which keep silhouettes clean and avoid strobing. Steam and dust dissolve by carving the shape, not by fading opacity, because a fade looks like CG. [studio] — [befores & afters, Nov 2025](https://beforesandafters.com/2025/11/18/how-the-bad-guys-2-filmmakers-approached-stylization-and-combining-2d-and-3d-fx)
- Doodle (SIGGRAPH 2025) lets effects artists draw in 3D space, then change and simulate the result and reuse it as 3D sprites. [studio] — [SIGGRAPH archive](https://history.siggraph.org/?p=227390)
- A toolset called "Squiggles" for adding custom linework to any asset is mentioned in one search extract, but neither article I read contains the name. [snippet, unverified] — [VFX Voice](https://vfxvoice.com/?p=13135652)

**TMNT: Mutant Mayhem (Mikros / Cinesite, 2023): modelled pencil ribbons**
- Pencil strokes were curves built as 3D ribbons in Maya, made by the modellers as part of each asset. A curve shader kept their width and texture constant at any distance; without it they vanished about 30 m from camera. [studio] — [befores & afters](https://beforesandafters.com/2023/09/07/we-wanted-to-imply-teenage-imperfection-everywhere/)
- Outlines came separately from a toon shader with adjustable thickness and were rendered as their own pass. Hatching and scribbles could be applied per light, with seven light channels. Motion blur was replaced by scribbles drawn in comp. [studio] — [befores & afters](https://beforesandafters.com/2023/09/07/we-wanted-to-imply-teenage-imperfection-everywhere/)
- Cinesite wrapped Maya Paint Effects with a brush preset manager and exported strokes as USD curves for rendering in Gaffer. [studio] — [befores & afters](https://beforesandafters.com/2023/09/07/crafting-new-tools-and-hacking-existing-ones-to-hit-a-stylized-aesthetic/)

**The Peanuts Movie (Blue Sky, 2015)**
- Eyes, brows and expression lines slide on surfaces shrink-wrapped to the face. The lines had to blend with the skin, so the rig drives "poseable" textures and the line geometry is not rendered directly. [studio] — [Heller et al. 2015](https://history.siggraph.org/wp-content/uploads/2022/10/2015-Talks-Heller_Head-Shoulders-Knees-and-Toes-Interpreting-Schulz-in-3D.pdf)
- Motion lines were drawn in 2D by the same animator who animated the shot in 3D, blocked roughly first, then polished for pen thickness and wobble. [studio] — [fxguide](https://www.fxguide.com/?p=183586)
- The film was animated on twos and avoided motion blur, using multiple limbs and smears. The set team had to train itself to find the right wobble frequency for edges. [studio] — [CGW](https://www.cgw.com/Publications/CGW/2015/Volume-38-Issue-5-Sep-Oct-2015-/Simply-Audacious.aspx)

**Klaus (SPA, 2019) and Wolfwalkers (Cartoon Saloon, 2020): 2D films with 3D-style help**
- Klaus: most outlines were removed; lines stayed only where they carried information, such as inside hands and faces. A tracker derives motion from the drawn lines, bitmap or vector, to carry light shapes. The M.O.E. tool then adds texture that moves with the character. [studio] — [befores & afters](https://beforesandafters.com/2019/11/14/heres-what-made-the-2d-animation-in-klaus-look-3d/). Where tracking failed, frames were done by hand. — [Cartoon Brew](https://cartoonbrew.com/feature-film/how-klaus-draws-on-centuries-old-artistic-principles-to-push-2d-animation-forward-182325.html)
- Wolfwalkers uses line style as story: thick black woodcut-like outlines for the town, loose pencil with visible under-drawing for the forest. [commentary/studio] — [CGW](https://www.cgw.com/Publications/CGW/2021/Jan-Feb-March-2021/Between-Two-Worlds.aspx)
- Its "wolfvision" was blocked in VR and Blender, printed in magenta, then redrawn frame by frame in graphite and charcoal. Nine months went into the prototype and the paper stack was about four feet high for roughly three minutes. [studio via press] — [Yahoo Entertainment](https://www.yahoo.com/entertainment/animators-built-magic-wolfvision-wolfwalkers-151558870.html). Sources disagree on team size (three or four, seven, or nine people).

**Others**
- Nimona (DNEG, 2023): transformations use 3D action lines made in Houdini, modelled on drawn ones and driven by the motion arcs of the animation. They steer the eye through the change. Drawn 2D lines were considered and dropped. [studio] — [befores & afters](https://beforesandafters.com/2023/07/25/why-the-animated-feature-nimona-could-not-have-been-achieved-without-compositing/)
- KPop Demon Hunters (Imageworks, 2025): 2D ribbon effects drawn in Toon Boom Harmony were exported as vector data into Houdini as 3D curves, then given particles and glow. [studio via vendor] — [Toon Boom](https://www.toonboom.com/?p=22128)
- Ultraman: Rising (ILM, 2024): shared toolsets for cross-hatching and linework across three sites; consistency across many artists was a main problem. [studio] — [ILM](https://www.ilm.com/?p=38685)
- Khara, Evangelion:3.0(-46h) (2023): Pencil+ 4 Line for Blender, output as a separate line pass. Only distance-based thinning was used, for depth and to stop far lines clogging to black; stroke taper was available but not used. Lines were stable without flicker. [studio] — [CGWORLD 299](https://cgworld.jp/article/202307-cgw299-eva.html)
- Look Back (2024): key animators' rough lines went to the screen almost as drawn because tracing loses nuance. [commentary citing the director] — [Sakugabooru blog](https://blog.sakugabooru.com/2024/06/13/look-back-an-exceptional-production-to-embrace-the-paradox-of-the-artist-annecy-2024)

**Patents (status text is from Google Patents, not a legal opinion)**
- US 9,041,717 B2, Disney (Kaschalk, Daniels, Whited, Odermatt, Osborne), filed 2011, granted 2015, listed as active with adjusted expiry in September 2033. Claim 1, paraphrased: make a screen-space velocity map per rendered frame, receive 2D image data to lay over one frame, and animate that data with the maps. — [Google Patents](https://patents.google.com/patent/US9041717B2/en)
- US 11,763,507 B2, Sony (inventor Pawel Grochola), priority December 2018, granted September 2023, expected expiry October 2039. It covers attaching artist-drawn ink lines to characters, nudging and keying them, moving them to UV space, and retraining a model with two passes of data. — [Google Patents](https://patents.google.com/patent/US11763507B2/en)
- US 8,451,277, Disney, "Tight inbetweening" (Whited, Rossignac, Simmons), granted 2013. [snippet] — [Google Patents](https://patents.google.com/patent/US8451277B2/en)
- US 8,988,461, Disney (Schmid, Senn, Gross, Sumner), painting strokes in 3D with a scalar field, granted 2015, estimated expiry April 2033. Claims not read. — [Google Patents](https://patents.google.com/patent/US8988461B1/en)

### Inferences
- Four controls recur across studios and suit a geometric line renderer: offset from the surface, draw-on/erase-off trimming along the line, taper, and thinning by light or distance.
- The renderer should make it cheap to turn lines off (by class, object, distance, shot). Wish spent more effort erasing than adding.
- Constant screen-space width with a floor matters for a drawn look; Mutant Mayhem's 30 m failure is the evidence.
- Exporting strokes as USD curves with stable identity fits what Cinesite and Imageworks did when passing lines between tools.
- The Disney and Sony patents centre on artist-drawn input that is propagated or learned. Lines generated from geometry are a different workflow, but features such as "draw on one frame and propagate" or "learn from corrections" need legal review first.

### Gaps
- No primary source found for how drawn lines on Arcane's characters are made, or for ink lines in Puss in Boots: The Last Wish. The Last Wish talk lists edge breakup and graphic rims among its techniques [snippet] — [SIGGRAPH archive](https://history.siggraph.org/?p=131616).
- The full text of the Spider-Verse 2023, Bad Guys 2022 and Doodle 2025 talks was not accessible.
- No published figures on artist hours per shot for any line system.
- No linework talk dated 2026 was found beyond the Academy award coverage.

## 2. Games: screen-space versus geometry lines

### Takeaway
Games split between back-face shells, which give per-vertex pen control but no lines at intersections, and post-process edges, which cover everything evenly but are hard to art-direct. Production teams mix both and draw inner lines into textures. Uneven, hand-made variation was the expensive part.

### Cited Findings
- Guilty Gear (Arc System Works) uses back-face shells. Vertex alpha sets width (0 none, 0.5 standard, 1.0 double). Vertex blue pushes the shell away from camera so only the outer rim shows, used on hair. A second normal set for the outline is stored in the tangent channel, because lighting normals and hard edges break the shell. [studio] — [Arc System Works slides](https://docswell.com/s/ASW_Academy/5LVY67-GG-Toonline-Eng)
- Width must compensate for both distance and lens: width = A × tan(FOV/2), where A is camera distance. Fixed width looks too thick in close-ups and too thin in wide shots. [studio] — [Arc System Works slides](https://docswell.com/s/ASW_Academy/5LVY67-GG-Toonline-Eng), [GAME Watch, CEDEC 2024](https://game.watch.impress.co.jp/docs/kikaku/1617901.html)
- Part-based weight: thin on hair, feathers and small details; thick on muscles and large volumes. [studio] — [Arc System Works slides](https://docswell.com/s/ASW_Academy/5LVY67-GG-Toonline-Eng)
- Failures: lines float in valleys (fixed by closing the shell in wrinkles, cuffs and nose bridges), stray lines on faces at some angles, cloth linings poking through, and no lines where meshes intersect. [studio] — [Arc System Works slides](https://docswell.com/s/ASW_Academy/5LVY67-GG-Toonline-Eng)
- Inner lines are painted in textures with straightened UVs so that they stay sharp up close and can vary in width. [snippet; the primary PDF was unreachable] — [Motomura slides](https://www.ggxrd.com/Motomura_Junya_GuiltyGearXrd.pdf)
- Hi-Fi Rush (Tango Gameworks): backgrounds use three textures — colour, edge (outline) and "nuance" (dirt and line variation) — on separate UV sets. To make outlines less uniform, artists distorted UVs, moved vertices and added edge loops by hand per object, which was laborious. [studio] — [CGWORLD](https://cgworld.jp/article/202306-hifirush02.html)
- Hi-Fi Rush replaces ambient occlusion with hatching, finer in detailed areas so it does not look dirty. Applying halftone to all bright areas and hatching to all dark areas was annoying in play, so each lighting term got its own treatment. [studio] — [CGWORLD](https://cgworld.jp/article/202306-hifirush02.html)
- Borderlands: heavy procedural outer outlines, with ink strokes hand-painted into colour textures for inner lines. Outlines cost frame rate early on. More ink on the character Lilith hurt her appeal, while the bulky Brick took more. [studio] — [CGW 2009](https://www.cgw.com/Publications/CGW/2009/Volume-32-Issue-11-Nov-2009-/A-Fine-Line.aspx). Gearbox's technical art director Brian Cozzens is quoted calling the outline a Sobel edge pass [snippet; which page carried the quote was not confirmed, likely lead: [80.lv](https://80.lv/articles/how-borderlands-devs-created-franchise-s-signature-art-style)]. The CGW article does not name the method
- Return of the Obra Dinn: about 100 hours went into stopping the dither pattern from swimming. Texture-space pinning, per-pixel warping and cube mapping each failed in their own way; a sphere mapping tuned by hand and thresholded at 2× was best. Offset rule: screen size × camera rotation / FOV. It is stable for rotation, not translation. [studio] — [Lucas Pope devlog](https://dukope.com/devlogs/obra-dinn/tig-32/)
- Mœbius-style shader: Sobel on depth and normals, with the sampling position displaced by low-frequency sine waves (frequency 0.08) plus a per-pixel hash. Hatching switches on by luminance steps (about 0.35, 0.55, 0.80) with an 8 px period: diagonal, then vertical, then horizontal lines. Highlights are flattened to white so the edge filter outlines them. [commentary/tutorial with code] — [Maxime Heckel](https://blog.maximeheckel.com/posts/moebius-style-post-processing)

### Inferences
- A vector renderer already avoids the shell's gaps and missing intersection lines. What it should copy is the authoring model: per-vertex or per-face width multipliers and "outer rim only" for hair.
- Outlining the highlight boundary is a cheap, characteristic Mœbius trait and can be computed as an isophote curve.
- Low-frequency wobble of the path reads as a drawn line; high-frequency noise reads as error.

### Gaps
- No developer source found on how Okami renders its brush outlines.
- Hi-Fi Rush character outlines: the exact method is not confirmed.

## 3. Manga, comic and pen-and-ink practice: rules and what can be computed from 3D

### Takeaway
Many inking rules reduce to scene quantities: depth, distance from light, curvature, contact, edge class and speed. The strongest link between craft and maths is Isophote Distance, which derives contour thickness from depth and radial curvature. Practice is not uniform, though: some professionals recommend constant width, and one study's authors warn that no single theory explains artists' choices.

### Cited Findings

**Tools and taper**
- G-pen width follows pressure and is the usual choice for main contours; maru-pen gives fine, variable lines for hair and eyes; school and spoon pens are uniform. Panel borders are often 0.5–0.8 mm. [commentary] — [Too Corp.](https://www.too.com/manga/en/inking.html)
- Tool roles in one tutorial: brush for large body contours, G-pen for face and muscle detail, 0.3 mm liner for outlines and 0.1 mm for detail. [commentary] — [Clip Studio (JP)](https://www.clipstudio.net/oekaki/archives/161516)
- Taper and feathering are different things: taper is one stroke going thick to thin; feathering is a set of fine strokes fading from black to white. [commentary] — [Houghton](https://cmerritthoughton.substack.com/p/art-inking-defining-core-principles)
- Feathering is easier to align when strokes start at the thin end and run into the black. A thin white gap is left along the lit edge of a solid black as rim light. [commentary] — [Clip Studio (JP)](https://www.clipstudio.net/oekaki/archives/161516)

**Line weight**
- Nearest objects heaviest, middle ground thinner, background thinnest; outer contours heavier than interior detail; thicker away from the light; break the outline where strong light hits; add weight in creases, folds and under the chin. [commentary] — [Clip Studio](https://www.clipstudio.net/how-to-draw/archives/163108)
- Counter-view: Jesse Hamm advises uniform width as the default, with a thinner line for distance and, above all, less detail far away. [commentary, professional] — [Comic-Con Toucan](https://www.comic-con.org/toucan/carousel-023-inking-tips/)
- "Occlusion shadows" are thin black slivers where surfaces meet or overlap; receding objects get thinner lines, lighter hatching and less detail. [commentary] — [Houghton](https://cmerritthoughton.substack.com/p/art-inking-defining-core-principles)

**Isophote Distance (Goodwin, Vollick, Hertzmann, NPAR 2007)**
- Thickness at a contour point equals the image distance from the contour to the nearest isophote, i.e. the width of the dark rim. With the light at the camera: d ≈ f / (κ · ‖p − c‖) · r₀² / (2(1 − r₀²)), where f is focal length, κ is radial curvature, ‖p − c‖ is depth and r₀ is the darkness threshold. Clamp to [Tmin, Tmax]. (Fraction layout reconstructed from flattened PDF text and re-derived for a cylinder.) — [Goodwin et al. 2007](https://www.dgp.toronto.edu/~todd/isophote/npar2007.pdf)
- For very flat areas the formula saturates at Tmax and needs a curvature adjustment. Suggestive contours get an extra taper where they become unstable; occluding contours do not. The stroke is built between contour and isophote, so it grows inward. Thickness stays coherent when a suggestive contour becomes a contour. — [Goodwin et al. 2007](https://www.dgp.toronto.edu/~todd/isophote/npar2007.pdf)
- Hertzmann's later rules of thumb: legs thicker than arms thicker than fingers; thinner at high curvature; thicker on undersides; taper at isolated ends but not where another object covers the line. He states the theory is for smooth objects, is unvalidated, and that viewers are less sensitive to thickness than it suggests. — [Hertzmann 2021](https://aaronhertzmann.com/2021/05/19/how-to-draw-line-thickness.html)

**Pen-and-ink principles collected by Winkenbach & Salesin (SIGGRAPH 1994)**
- Even-weight lines look lifeless; thickness should vary along the line. Wavy lines signal that a drawing is schematic. Crisp straight lines suit hard objects and glass; more varied lines suit soft or old ones. — [Winkenbach & Salesin](https://www.cin.ufpe.br/~sbm/p91-winkenbach.pdf)
- Thick outlines suggest shadow or bring an object forward. Thick junctions suggest darkness where objects overlap and add snap. Outlines should halo and fade where one object passes behind another. — [Winkenbach & Salesin](https://www.cin.ufpe.br/~sbm/p91-winkenbach.pdf)
- Implemented rules: draw an edge only if the tones of its two faces are too similar to tell apart; thicken edges that cast shadow and drop lit ones (shown on brick edges); fade lines by viewing direction (shingles). — [Winkenbach & Salesin](https://www.cin.ufpe.br/~sbm/p91-winkenbach.pdf)

**Hatching, focus and speed lines**
- Kakeami shades with small patches of parallel lines. The count of directions gives the tone (1-kake to 4-kake and up); the second layer is perpendicular to the first. Unlike ordinary hatching, each set covers only a fragment and fragments usually do not cross. Kake-gura is a gradient made by changing the count. [commentary] — [Japanese with Anime](https://www.japanesewithanime.com/2020/03/kakeami.html)
- A regular 0°/90° grid makes the tiles obvious; 45° variants exist for that reason. [snippet] — [Clip Studio Assets](https://assets.clip-studio.com/en-us/detail?id=1789156)
- Focus lines: mark centre and range, rule from the outside inward, thick at the outer end and thin at the centre. Speed lines: direction, density and weight show direction and speed; uneven width is fine, but slow careful strokes look weak. [commentary, Shogakukan course] — [Clip Studio (JP)](https://www.clipstudio.net/oekaki/archives/151280)
- Prioritised stroke textures: draw the highest-priority strokes first and add the next level until the tone is reached. For cross-hatching the order is vertical, horizontal, then diagonals. — [Winkenbach & Salesin](https://www.cin.ufpe.br/~sbm/p91-winkenbach.pdf)
- Learned hatching (Kalogerakis et al. 2012) maps geometry and shading features to hatching level, orientation, spacing, intensity, length and thickness from one drawing. [snippet] — [Autodesk Research](https://www.research.autodesk.com/publications/learning-hatching-for-pen-and-ink-illustration-of-surfaces/)

**Which lines people draw**
- Cole et al. 2008: 75 % of artists' lines are within 1 mm of another artist's line; occluding contours explain about 50–65 % of lines; all tested computer line types together 80–90 %. [snippet of the authors' slides; the file was too large to fetch] — [Princeton slides](https://gfx.cs.princeton.edu/pubs/Cole_2008_WDP/cole_2008_wdp_slides.pdf). The abstract puts the share not explained by any tested local property at 14 % [snippet] — [Princeton](https://collaborate.princeton.edu/en/publications/where-do-people-draw-lines/)

### Inferences
**Rules mapped to data a 3D line renderer has**

| Hand rule | Computable from | Confidence |
|---|---|---|
| Near thick, far thin | camera depth, with a floor and optional steps per depth band | high; used in Pencil+ and at Khara |
| Outer contour heavier than inner | edge class; depth jump across the line | high |
| Spatial edge heavier than planar corner | depth gap behind the edge | high (section 4) |
| Shadow side thick, lit side thin or broken | normal · light direction at the line | high |
| Big smooth forms thick, small forms thin | radial curvature × depth (Isophote Distance) | medium; smooth surfaces only |
| Weight in creases and at contact | concave edge angle, ambient occlusion, distance to the touching surface | medium |
| Taper at free ends, none where occluded | visibility chain: end type is "free" or "hidden by" | high |
| Halo behind a nearer object | occluder identity and a screen-space gap | high |
| Drop an edge between clearly different tones | face tones, if the user supplies them | medium; needs surface colour |
| Focus and speed lines | target point or object; screen velocity | medium |
| Emphasis on the main subject | user-set importance value | needs input |
| Which wrinkle or acting line to draw | not derivable from geometry | needs an artist or authored curves |

- Offer constant width as a legitimate style, not a fallback; professionals argue for it.
- Spotting blacks needs area fills, so it sits outside a lines-only renderer except as very thick clamped strokes or contact slivers.

### Gaps
- Iri/nuki lengths, gap sizes and hatch spacing: no reliable numeric values found, in English or Japanese.
- No source found stating a rule for nuki gaps where one line passes behind another in manga specifically; the halo rule above comes from pen-and-ink illustration.
- Inking textbooks (Janson, Martin, Guptill) were not accessible at source.

## 4. Technical and architectural illustration with a hand-drawn touch

### Takeaway
CAD tools share a small, proven control set: overshoot, multiple offset strokes, wobble, end emphasis, depth cue, profile weight and halo. The two that use real scans (SketchUp Style Builder, Archicad Sketch) sort scanned strokes by length and pick variants at random, avoiding the stretch that exposes a texture.

### Cited Findings

**SketchUp**
- Edge settings: Profiles (thicker outer shapes), Depth Cue (thicker foreground), Extension (runs past the end), Endpoints (extra weight at the ends, given as a length), Jitter (draws each line several times with a slight offset). [manual] — [SketchUp edge styles](https://help.sketchup.com/en/sketchup/edge-styles)
- Style Builder stroke sets: lengths must be powers of two from 16 to 1024 px. For a hand-drawn look use five or more sets (32, 64, 128, 256, 512 px) with at least three strokes each. Every set has the same number of strokes. [manual] — [Drawing strokes](https://help.sketchup.com/en/style-builder/drawing-strokes-style-library)
- Workflow: generate a PNG template, draw or scan, clean to pure white, rotate to horizontal, crop so ink fills the full length, centre on the midline marks, paste back. Strokes are greyscale images laid over the model's vector edges. [manual] — [Drawing strokes](https://help.sketchup.com/en/style-builder/drawing-strokes-style-library)
- Long edges use long strokes. A mismatch is stretched or shrunk to fit. Zooming out moves each edge down one length level. [manual] — [Drawing strokes](https://help.sketchup.com/en/style-builder/drawing-strokes-style-library)
- Halo stops a line a set number of pixels before an overlap (example 15 px). Dropout Length removes short strokes, as a percentage of the screen diagonal; Fade Factor is a multiple of that where fading starts (5 % × 4 = fading from 20 %). [manual] — [Effects and widths](https://help.sketchup.com/en/style-builder/choosing-effects-widths-and-more-your-strokes)
- Style Builder is no longer shipped or supported. [manual] — [Effects and widths](https://help.sketchup.com/en/style-builder/choosing-effects-widths-and-more-your-strokes)

**Archicad Sketch engine**
- Line styles are scanned line images. The manual recommends adding scans of varied length because the program picks at random. Line colour can be custom, per element, or from the scan. [manual] — [Archicad 20 help](https://help.graphisoft.com/AC/20/INT/AC20Help/Appendix_Settings/Appendix_Settings-158.htm)
- Controls: Thickness, Line Distortion, Line Overstretch (positive crosses past the end, negative stops short), Air Perspective (fades far lines), Paper Roughness (ink drops out on paper bumps), and Clarify Remote Area (paler, thinner far hatching so it does not clog). Edge, hatch and shadow lines each have their own set. [manual] — [Archicad 20 help](https://help.graphisoft.com/AC/20/INT/AC20Help/Appendix_Settings/Appendix_Settings-158.htm)

**Revit, AutoCAD, Vectorworks**
- Revit: Jitter 0–10 and Extension 0–10. At Jitter 10 each line becomes several wavier strokes. [manual] — [Revit help](https://help.autodesk.com/cloudhelp/2023/ENU/Revit-DocumentPresent/files/GUID-EFB20F79-5E88-48F9-9F05-117DF0B62345.htm). Extension is reported to scale with line length and long lines to get more jitter; surface patterns cannot be sketchy. [snippet, commentary] — [RevitCat](https://revitcat.blogspot.com.au/2014/04/new-sketchy-lines-in-revit-2015.html)
- AutoCAD: edge overhang 1–100 px (stored default 6, off) and jitter in three levels. [manual] — [VSEDGEOVERHANG](https://help.autodesk.com/cloudhelp/2015/ENU/AutoCAD-Core/files/GUID-08C892BF-D630-4EE2-9259-E6CA012B1AB7.htm), [VSEDGEJITTER](https://help.autodesk.com/cloudhelp/2022/ENU/AutoCAD-Core/files/GUID-16BCE894-58CB-4644-B5CD-CAF34EA3B968.htm)
- Vectorworks: overstrike and understrike at line ends, wobble (offset from the true line), and stroke length (number of wobble points), each with its own randomness. [manual, snippet] — [Vectorworks help](https://app-help.vectorworks.net/2023/eng/VW2023_Guide/Rendering1/Editing_sketch_styles.htm)

**Pencil+ 4 (used in anime production)**
- Lines are drawn as repeated brush stamps along edges. Brush controls: image map, stretch, angle, grooves, multiple points, each with a random partner. Stroke angle mode is fixed, rake (follows direction) or random. [manual] — [Brush Detail](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_BrushDetail.html)
- Stroke controls: extend past the end, line copies, normal/X/Y offset, dash, split angle, minimum length, link length, width and alpha curves from start to end, wave distortion with amount, cycle and phase. Nearly all have a random partner. [manual] — [Brush Detail](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_BrushDetail.html)
- Per-edge-type brushes, separate visible and hidden settings, set-level priority, and welding edges between objects so taper runs over one long stroke. Thinning by distance to the camera or to a chosen object. [manual] — [Line Set](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html)
- Boil control: the random seed changes every N frames, with an option to change it only while the object moves. [manual] — [Line Set](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html)
- A size map set on the geometry gives stable width between frames; start-to-end size reduction works in screen space. [manual] — [Brush Settings](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_BrushSetting.html)

**Piranesi**
- EPix files store depth and material per pixel next to colour; an Edge render action makes a silhouette drawing. [commentary, snippet] — [Wikipedia](https://en.wikipedia.org/wiki/Piranesi_(software)), [Architosh 2004](https://architosh.com/features/2004/product_reviews/piranesi3/review_piranesi3_2.html)

**Hand-drafting rules**
- Weights by meaning: heavy for section cuts and spatial edges (solid against void), medium for edges and meeting planes, light for shallow depth changes, very light for changes of material without change of form. At least four weights. [teaching handout citing Ching] — [Univ. of Memphis](https://memphis.edu/architecture/docs/drawing.standards.pdf)
- Lines are heavier at both ends and cross slightly at corners; missed corners look sloppy, small overlaps look deliberate. [commentary, snippet] — [Architizer](https://architizer.com/blog/practice/details/young-architect-guide-improve-your-sketching/amp/)

### Inferences
- The scanned-stroke recipe carries over directly: a set per length step, at least three variants, a stable hash per edge to choose one, and a limit on stretch. Length bins in powers of two keep the scale factor between about 0.71 and 1.41 if the nearest bin is chosen on a log scale.
- For vector output, a scan can be traced to outline shapes or reduced to three signals along its length (centre offset, half-width, darkness) and re-applied to any path.
- Ching's hierarchy fits brick and technical models well: silhouette against void heavy, plane corners medium, seams between coplanar parts light. All three come from depth gap and face angle.
- Overshoot needs a cap relative to line length, otherwise short edges grow whiskers. Revit is reported to scale by length; AutoCAD uses fixed pixels.
- A sensible core parameter set, supported by at least three products: extension (signed), copies, wobble amplitude and wavelength, end weight, width curve, alpha curve, minimum length, halo gap, seed interval.

### Gaps
- No source found describing how LEGO instructions or box art are given a hand-drawn look.
- SketchUp does not document whether stroke choice is random or fixed per edge, or how much stretch it allows.
- No official Piranesi manual found.

## 5. Temporal behaviour: boil, twos, and what texture is anchored to

### Takeaway
Flatness, motion coherence and temporal continuity cannot all be met at once. Studios chose per show: stable but redrawing lines (Spider-Verse), texture that rides the motion with a dial for boil (Paperman), 2D-looking texture anchored to 3D points (Wish), or constant noise accepted as style (Look Back, wolfvision). Uncontrolled flicker is never the choice; controlled change on held frames is.

### Cited Findings
- Bénard, Bousseau and Thollot (2011) frame temporal coherence as three goals: flatness (looks 2D), motion coherence (marks move with the scene) and temporal continuity (no popping). They call the goals inherently conflicting. [snippet; full text unreachable] — [Eurographics DL](https://diglib.eg.org/handle/10.1111/v30i8pp2367-2386)
- Rough sketches are rich as stills but unpleasant in sequence: stroke variation in one drawing becomes noise over time. Noris et al. (with Disney) let the artist dial noise continuously from 0 % reduction (input) to 100 % (noise-free) by matching strokes and interpolating. They note some noise can express fear or tension. — [Noris et al. 2011](https://media.disneyanimation.com/uploads/production/publication_asset/119/asset/Noris11-NPAR.pdf)
- Wish: plain screen-space texture gives a "shower-door" effect. The fix blends camera-facing copies of a texture anchored to 3D points: lattice points for rigid objects, chosen mesh vertices for deforming ones. It uses 8 nearest anchors at 2 power-of-two scales with histogram-preserving blending. In motion the texture belongs to the object; at rest it belongs to the paper. Used in virtually every shot. [studio] — [Burley et al. 2024](https://cdn.disneyanimation.com/uploads/publications/Dynamic%20Screen%20Space%20Textures%20for%20Coherent%20Stylization.pdf)
- Anchor spacing matters: too close breaks up the texture, too far makes it slide. [studio] — [Burley et al. 2024](https://cdn.disneyanimation.com/uploads/publications/Dynamic%20Screen%20Space%20Textures%20for%20Coherent%20Stylization.pdf)
- Active Strokes (Bénard et al. 2012) keeps persistent 2D curves that track feature lines, with separate brush paths carrying the texture parameter. Merging strokes with different parameters is refused; nearby parameters are slowly pulled together. New or vanishing strokes fade over about 3 frames. A cap on step size softens sudden shape changes. It ran at 20–30 fps in 2012. — [Bénard et al. 2012](https://gfx.cs.princeton.edu/pubs/Benard_2012_ASC/Benard_2012_ASC.pdf)
- Its stated limits: strokes tear for 2–3 frames at occlusions, and it suits organic, view-dependent lines better than fixed edges such as architecture. — [Bénard et al. 2012](https://gfx.cs.princeton.edu/pubs/Benard_2012_ASC/Benard_2012_ASC.pdf)
- Holds: Spider-Verse was usually on twos but mixed ones, twos and holds inside a shot, aiming to avoid both strobe and mush. [studio] — [VFX Voice](https://vfxvoice.com/?p=5908138). Peanuts and Mutant Mayhem were also on twos. [studio] — [fxguide](https://www.fxguide.com/?p=183586), [befores & afters](https://beforesandafters.com/2023/09/07/crafting-new-tools-and-hacking-existing-ones-to-hit-a-stylized-aesthetic/)
- Pencil+ ties boil to a seed interval in frames, and can freeze it while the object is still. [manual] — [Line Set](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_LineSet.html)
- Obra Dinn chose rotation-only stability because it removed the discomfort at full screen, and accepted errors under translation. [studio] — [Pope](https://dukope.com/devlogs/obra-dinn/tig-32/)

### Inferences
**Anchoring options for a stroke renderer**

| Anchor | Good at | Fails at | Use for |
|---|---|---|---|
| Paper (screen) | flatness; stills | shower door in motion | stills, held frames, grain that inks unevenly |
| Object (surface or edge) | motion coherence | texture scales and foreshortens; useless for silhouettes that slide over the surface | fixed creases, brick edges, seams |
| Stroke (arc length) | brush looks | sliding and popping when lines split or merge | silhouettes, with stroke tracking |
| 3D points, camera-facing | balance of all three | blend softness | grain and paper in animation |

- Fixed edges on rigid models have natural identity, so object-anchored seeds are both easy and stable. Silhouettes need tracking or a tolerance for redraw.
- Three separate clocks are useful: when geometry updates (1s, 2s, 4s), when the wobble seed changes, and when grain changes. "Change only while moving" is a good default.
- Expose boil as amount × interval rather than on/off, with the amount able to reach zero.
- If the host renders motion on twos, wobble must use the held frame's time, or lines shiver over a frozen pose.

### Gaps
- No studio published a preferred boil amplitude or interval.
- Survey definitions were confirmed only through abstracts and extracts.

## 6. Junctions, line ends and composition of many strokes

### Takeaway
Artists treat ends by cause: free ends taper, hidden ends stop short with a gap, corners cross or gain weight, overlaps get a dark accent. Automatic methods exist for density (measure, then omit or merge) and for halos, but automatic choice of where to put detail was already called unsolved in 1994, and studios still do it by hand.

### Cited Findings
- T-junctions: halo and fade the line that goes behind; thicken junctions where objects overlap. — [Winkenbach & Salesin 1994](https://www.cin.ufpe.br/~sbm/p91-winkenbach.pdf). As product features: Halo in pixels in [SketchUp](https://help.sketchup.com/en/style-builder/choosing-effects-widths-and-more-your-strokes).
- Free ends taper; ends covered by another object do not. — [Hertzmann 2021](https://aaronhertzmann.com/2021/05/19/how-to-draw-line-thickness.html)
- Corners: extension, endpoint weight and negative overstretch are the shipped controls. — [SketchUp](https://help.sketchup.com/en/sketchup/edge-styles), [Archicad](https://help.graphisoft.com/AC/20/INT/AC20Help/Appendix_Settings/Appendix_Settings-158.htm). Whether two edges form one stroke or two is a split angle in Pencil+. — [Brush Detail](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Line_BrushDetail.html)
- Density (Grabli et al. 2004): a-priori density is measured on all candidate lines, including direction and scale; causal density is measured as strokes are added, so later strokes can be dropped or restyled. Reduction can be uniform or concentrated in chosen areas ("indication"). — [MIT CSAIL abstract](https://publications.csail.mit.edu/abstracts/abstracts05/fredo3/fredo3.html)
- Earlier work found good results by removing only lines that overlap and also share direction. — [Bénard et al. 2012, citing Grabli 2004 and Barla 2005](https://gfx.cs.princeton.edu/pubs/Benard_2012_ASC/Benard_2012_ASC.pdf)
- Active Strokes thresholds for screen-size images: a line is covered if a stroke lies within 10 px with tangent agreement above 0.85; trim within 5 px; extend or merge within 20 px; split where neighbouring tangents agree less than 0.5. Processing longest strokes first protects long lines. Zooming out keeps line density constant. — [Bénard et al. 2012](https://gfx.cs.princeton.edu/pubs/Benard_2012_ASC/Benard_2012_ASC.pdf)
- Overdraw can be controlled statistically: set a target number of overlapping strokes above one and randomly extend or trim ends towards it. Short target length plus random offsets looks sketchier. — [Bénard et al. 2012](https://gfx.cs.princeton.edu/pubs/Benard_2012_ASC/Benard_2012_ASC.pdf)
- Speed lines from tracked strokes: seed where motion opposite to the outline normal exceeds the mean plus half a standard deviation, then chain that point over past frames and trim the length. — [Bénard et al. 2012](https://gfx.cs.princeton.edu/pubs/Benard_2012_ASC/Benard_2012_ASC.pdf)
- Indication: the 1994 authors called fully automatic placement a research problem and let the user place "detail segments"; texture strokes appear near them, with a slightly randomised threshold. — [Winkenbach & Salesin 1994](https://www.cin.ufpe.br/~sbm/p91-winkenbach.pdf)
- Production practice against clutter: distance thinning (Khara) — [CGWORLD](https://cgworld.jp/article/202307-cgw299-eva.html); finer hatching in detailed areas (Hi-Fi Rush) — [CGWORLD](https://cgworld.jp/article/202306-hifirush02.html); paler, thinner far hatching (Archicad); short-stroke dropout (SketchUp); removing computed lines and drawing a few (Wish) — [befores & afters](https://beforesandafters.com/2023/11/22/its-actually-what-an-illustrator-wouldve-done/)

### Inferences
**Looks a line renderer could offer, with the evidence behind each**

| Look | Recipe in line terms | Evidence | Risk |
|---|---|---|---|
| Technical pen, Ching weights | constant width per class; weight from depth gap | drafting standards | low |
| Architect's sketch | extension, 2–3 copies, long-wave wobble, heavier ends | SketchUp, Revit, AutoCAD, Archicad | short-edge whiskers |
| Scanned pencil or marker | stroke sets by length, ≥3 variants, hashed choice | Style Builder, Archicad | visible repeats; raster in vector output |
| G-pen manga | taper in and out, shadow-side weight, depth weight, halo gaps | inking tutorials, Pencil+ curves | taper flicker when chains change |
| Brush ink | Isophote thickness, inward growth, high maximum width | Goodwin 2007 | smooth surfaces only |
| Comic offset ink | lines offset from the surface, draw-on/erase-off ends | Kismet | needs stroke tracking |
| Teen sketchbook | loose copies, scribble hatching per light, constant far width | Mutant Mayhem | clutter |
| Woodcut | very thick outer contour, few inner lines, hard angles | Wolfwalkers town | loss of detail |
| Rough pencil with construction lines | straight or arc abstraction, visible overshoot, under-drawing | Wolfwalkers forest, Active Strokes | drift from the model |
| Mœbius | thin constant line, slow wobble, outlined highlights, stepped hatching | Heckel shader | needs isophotes and light |
| Kakeami tone | patches of parallel lines, layer count = darkness, 45° turn | manga references | patches swim in motion |
| Action lines | focus lines to a target; speed lines from motion | manga course, Nimona, Active Strokes | needs velocity |

- Order of work suggested by the evidence: (1) end types and chains, (2) weight rules, (3) sketch controls, (4) scanned stroke sets, (5) density control, (6) stroke tracking for animated silhouettes. Items 1–3 need no new science.
- Store the reason a line ends (free, corner, hidden by object X, merged, clipped by the frame). Taper, gap, overshoot and accent all depend on it.
- Density control should respect priority: remove same-direction neighbours first, lightest class first, longest strokes last.
- Omission decided per frame will pop. It needs hysteresis or a fade, as with the 3-frame lifespan above.

### Gaps
- No numeric rule from artists for gap size, overshoot length or junction accent size; only product examples (15 px halo, 6 px stored overhang).
- No published studio description of an automatic density control for lines in a feature film.
- "Ink pooling" at junctions is discussed only as a dip-pen fault or an effect, not as a rule.
