# Painted volumes: which new styles are worth building, and how can artists steer them?

Investigation of 30 December 2026, read against commit 7bfd1ab. It follows [Painted volumes](Painted%20volumes.md),
which covers Arcane, the first production recipes and the spike, and does not repeat it.

**Nothing was built, prototyped or measured when this was written.** All ten styles have been built since, as settings that
can be combined: see [Volumes](../README.md#volumes) in the README. The first two were tried before that: see
[What the prototype showed](#what-the-prototype-showed). Sizes are estimates from reading the code. All rankings are
judgement. Every attribute, style or schema name that the renderer does not have today is a proposal.

Tags: **[staff]** first-hand by people who made the work, **[observed]** read from a picture of the work,
**[inferred]** a conclusion of this study, **[extract]** only a search extract or abstract was seen, so treat it as a
pointer. A link without a tag was opened, some of them through a reader that summarizes.

## Answer in short

- **Build line styles first.** Two stand out: stacked contour lines that get thick and thin with the light, and
  engraved lines whose width is the tone. Both are only lines, need no velocity, and place no marks that could pop.
- **Then change how smoke ends.** Productions stopped fading smoke. They break it into pieces. East Asian painting goes
  further: mist is the bare paper, and only what it hides is drawn.
- **Hatching, dots and depth layers come next.** They need more code, but share it.
- **For control, one mechanism does most of the work:** add an offset to the tone before it is cut. A light, a sphere
  placed in the scene, a mask, a rim or a distance ramp can all be that offset. It then serves outlines, shapes, strokes
  and every new style.
- **The offset has a limit.** It moves the borders between tones. It does not move the silhouette, which comes from how
  much the smoke hides, nor the fire, which comes from heat. Region edits need those two as well.
- **First four controls:** a light that can be turned, one number for detail, region edits, held frames.
- **Some control is there already and hidden.** Six settings are missing from the panel, and good candidates are
  constants in the code.

## New styles worth building

This merges three rankings: from papers, art and production. Engraving is first in papers and in art, and absent in
production. Breaking up is first in production and absent in the papers. The order below asks for the most new look for
the least work, within "lines only".

| # | Style | Looks like | Model in art or production | Model in research | Needs | In animation [inferred] | Size |
|---|---|---|---|---|---|---|---|
| 1 | **Contour lines with relief** | A relief map, or a print in bold bands | [Munch's *Scream* print](https://www.nga.gov/artworks/11546-geschrei-scream): about ten wavy bands, ink and paper in turn [observed] | Tanaka's lit contours: line width follows the light ([record](https://pure.psu.edu/en/publications/modifications-of-tanakas-illuminated-contour-method/)) [extract] | Tone map; better with optical depth | Like today's tone borders | Small |
| 2 | **Engraved lines** | A banknote, an old book plate | [Wood engraving](https://en.wikipedia.org/wiki/Wood_engraving): all tones from white lines of varying width and spacing | [Rosin and Lai](https://ar5iv.labs.arxiv.org/html/2008.05336): even lines whose width follows tone | Tone map; depth to bend the lines | Lines stay, tone slides under them | Small to medium* |
| 3 | **Broken and lost edges** | Smoke that ends in pieces; outlines that open to the light | [The Bad Guys 2](https://beforesandafters.com/2025/11/18/how-the-bad-guys-2-filmmakers-approached-stylization-and-combining-2d-and-3d-fx) [staff]; [Speed](https://www.gutenberg.org/files/14264/14264-h/14264-h.htm) on soft and sharp edges | None found for volumes | Tone map, depth | Pattern slides through the smoke without velocity | Small; pieces small to medium* |
| 4 | **Mist as bare paper** | Mountains that fade down into nothing | [Mi Youren, *Cloudy Mountains*](https://www.metmuseum.org/art/collection/search/40007) | Nearest: color that shifts to the background with depth ([Ebert and Rheingans](https://userpages.cs.umbc.edu/ebert/npr/volillus.pdf)) | How much the smoke lets through; a scene behind it | Calm: no marks of its own | Medium* |
| 5 | **Hatching** | Pen and ink, denser in the dark | [Dürer, *Four Horsemen*](https://www.metmuseum.org/art/collection/search/336215): parallel lines set a middle tone | [Gerl](https://www.cg.tuwien.ac.at/research/publications/2006/gerl-2006-vhi/gerl-2006-vhi-pdf.pdf): pen down only where it is dark, four layers | Tone map, direction | Holds only if the marks keep their places | Medium |
| 6 | **Dots** | Scientific ink; Kirby's black energy dots; print screens | [Kirby Krackle](https://kirbymuseum.org/blogs/simonandkirby/archives/3997) | [Busking et al.](https://repository.tudelft.nl/file/File_83323481-10f2-49ed-806f-6ad37b055dc5?preview=1): each dot keeps a random limit and shows if the tone is darker | Tone map, places | Good if dots grow and shrink, not switch | Medium; small on a fixed grid |
| 7 | **Depth layers** | Cut paper; puff in front of puff | [Mist bands](https://projects.mcah.columbia.edu/jaanus/record/kasumi) that split near, middle and far | [Feature peeling](https://eprints.cs.univie.ac.at/4958/1/2007_-_feature_peeling.pdf): split the ray where the smoke thins | Depth; for overlaps new outputs of the ray | Fixed slabs calm, peeling can jump | Small to medium by mean depth; medium to large with overlaps |
| 8 | **Flow ribbons and flame tongues** | Tangled threads; nested flames that end in curls | [*Night Attack on the Sanjo Palace*](https://collections.mfa.org/objects/24523/): long parallel tongues in red, orange and pale [observed] | [Everts et al.](https://tobias.isenberg.cc/personal/papers/Everts_2009_IRD.pdf): lines with a white margin that cuts those behind | Velocity; heat for flames | Good if the smoke carries the seeds | Medium; curls large |
| 9 | **Scalloped or jagged edges** | Round comic puffs, pointed flames | [Peanuts](https://history.siggraph.org/wp-content/uploads/2022/10/2015-Talks-Gabai_Hand-Drawn-looking-volumetric-effects-in-the-Peanuts-Movie.pdf) and [Elemental](https://graphics.pixar.com/library/ElementalFire/paper.pdf) [staff] | None found that computes scallops | Borders; depth layers for inner ones | Lobes pop without a lasting identity | Large |
| 10 | **Facets** | Smoke cut into straight planes | [Kanada's angular effects](https://animetudes.com/2021/07/21/yoshinori-kanada-and-the-nature-of-animation/) | None found for volumes | Mean normal | Patches flicker | Medium to large |

\* My estimate; this size is not in the study of the code.

### How the top ones work here [inferred]

**1. Contour lines.** `findBorders` in [shapes.cpp](../src/core/shapes.cpp) already traces a field at any level, and the
paint of flat shapes is made of such lines side by side. New is to choose many even levels, leave gaps, and draw them as
lines with a hand. For relief, a line is wide where it faces the light or its opposite, white on the lit side and dark on
the other. A stroke has one color, so it is cut where the light turns, where it is thinnest anyway.

**2. Engraved lines.** One family of parallel lines or one spiral covers the volume, fixed to the picture. At each point
the width comes from the tone. Ink, pencil and pastel take a width at each point
([rasterizer.cpp](../src/core/rasterizer.cpp)), but the strokes of a volume all have one width today. Shifting the lines
by depth makes them bulge over the billows. Two abstract looks are close by: lines of one width that are only displaced,
as in Op art, and [ridgelines as on the pulsar
plot](https://www.scientificamerican.com/blog/sa-visual/pop-culture-pulsar-origin-story-of-joy-division-s-unknown-pleasures-album-cover-video).
The first can shimmer and be unpleasant to watch. Close lines give moiré in small pictures.

**3. Broken and lost edges.** This is a way to end, for every style. Smoke is cut today where it hides half of what is
behind it. Cut it against a pattern of cells instead, so that thin smoke becomes fewer and smaller pieces of full paint.
Depth gives the point in space that the pattern hangs on. Lost edges are simpler: `_addBorders` in
[volumePaint.cpp](../src/core/volumePaint.cpp) can already leave out parts of a border. It needs a test by light, and an
end that tapers.

**4. Mist as bare paper.** The volume is not drawn. It takes away the lines behind it. Today smoke hides a line fully or
not at all, at one half. A line of ink could get thinner instead, the more smoke lies before it. A line under a pixel wide
is drawn paler, so it would fade out without a new kind of stroke. It suits fog, and is empty if nothing stands behind the
smoke.

**5 and 6. Hatching and dots.** Carried strokes already have places, a direction, a tone they stop at, and an identity
over frames. Missing are more marks where it is darker, open paper between them, and a dot as a mark. One shared "trace a
mark" function, pulled out of today's code, serves both.

**9. Edges: two recipes without machine learning.** Peanuts filled a drawing with balls, each as large as its
distance to the edge. Turned around, discs along the border give lobes. Elemental kept its simulation slow and smooth,
because enough turbulence for "cusps and curves" distracted. It shaped the flame in a later step: a displacement masked to
the silhouette, with a calm core [staff]. Their displacement came from a network, but the masking does not need one. A plain
shape pattern can push the border in and out. That has no discs to keep track of, so I would try it first.

**Left out.** Schlieren and painted-sphere shading rank fifth and seventh in the papers, but give smooth tones, not lines
or areas. They can return as another source of the tone. Neural transfer does not fit, as before.

## What art teaches beyond single styles

The traditions differ less by period than by **what carries the picture** [inferred]. The strongest opposites:

- **Bare paper against black dots.** Mi Youren leaves mist empty. Kirby shows energy as clusters of solid black.
- **Hard against soft.** Japanese [mist bands](https://projects.mcah.columbia.edu/jaanus/record/kasumi) have clean round
  heads, often with a crisp outline. [Splashed ink](https://www.metmuseum.org/art/collection/search/53228) has neither
  firm contour nor explicit detail.
- **Sign against tone.** The Chinese [cloud scroll](https://en.wikipedia.org/wiki/Xiangyun_(Auspicious_clouds)) is a motif
  that repeats. A stippled cloud has no line at all.
- **Figure against ground.** In Dürer's woodcut the clouds are white because the sky around them is hatched [observed].

These opposites are ends of a few axes. As settings they reach further than a list of fixed styles [inferred]:

| Axis | One end | Other end | Here today |
|---|---|---|---|
| Edge | None | Hard and closed | Hard, the same everywhere |
| What carries tone | Width, spacing or overlap of marks | Color of areas | Color of areas |
| Direction of marks | Fixed to the picture | Along the form, or the flow | Along the form |
| Number of tones | Two | Many | As many as there are colors |
| Figure and ground | Smoke is drawn | Smoke is what is left empty | Drawn |
| Meaning of color | Light | Heat, depth, or free | Light and heat |

Three rules follow:

- **Let any field drive any channel.** Many styles are only "what drives width, spacing, direction, color, edge".
- **Keep a budget.** Strong pictures limit something hard: one line, two tones, three inks. A cap is a control.
- **Control emptiness.** In 1786 Cozens' [plates of skies](https://www.metmuseum.org/art/collection/search/738558)
  already varied how much is covered, whether clouds are lighter or darker than the sky, and which side is dark.

## Artistic control

### One offset before the cut

`tone = blur(mean along the ray of (light + offsets))`, then the cuts [inferred].

Research and a product reached this separately. [Todo et al.](https://www-ui.is.s.u-tokyo.ac.jp/~takeo/papers/todo_siggraph2007_shading.pdf)
add a painted offset to the shading before the threshold and leave lights alone. Pencil+ has a [map that shifts the
tone](https://docs.psoft.co.jp/pcl400w/en/latest/reference/Material_AdvancedSettings.html). Todo's successor, [Shading
Rig](https://lohit.dev/assets/papers/ShadingRig_TOG_Supplemental.pdf), replaces paint with movable shapes, because painted
key frames blend badly: one shape vanishes and another appears. Smoke has no surface to paint on, so shapes fit it better.

Add the offset before the blur, so an artist's shape gets the same rounded border as the smoke's own. For the silhouette,
scale density. For fire, add to heat. The code confirms the split: `shapesOf` takes the silhouette from opacity alone.

### The controls, ranked

| # | Control | What the artist does | USD form (proposal) | Size | Main risk |
|---|---|---|---|---|---|
| 1 | **Light** | Turns it, or picks a light of the stage | `npr:volume:lightDirection`, `lightSpace` (camera or world), later `rel npr:volume:light` | Small; medium with a light prim | Relief of paint keeps its own light |
| 2 | **Detail** | One slider from poster to rich, and apart from it how calm the light is inside a lively edge | `npr:volume:detail`, `formSmooth` | Small | A hard limit on small shapes pops |
| 3 | **Region edits** | Places a soft sphere or box that lightens, darkens, thins or calms | `rel npr:volume:edits` to shapes with an API schema | Medium | Tone may look painted on the air as smoke streams through |
| 4 | **Hold** | Sets ones, twos or fours, keyed within a shot | `npr:volume:hold` | Medium | Smoke, places and camera must agree on the time |
| 5 | **Form, shadow, rim** | Weighs lumps against large shadow masses, adds a lit edge | Two or three numbers | Small to medium | Rim is noise in soft smoke |
| 6 | **Second palette** | Gives colors for far, high or out of focus | Colors, an axis, a range | Small to medium | Few |
| 7 | **Focus** | Puts a point where detail is kept | A prim or point, near and far | Small after 2 and 3 | Few |
| 8 | **Strokes by tone** | Large calm strokes in shadow, small busy ones in light | Size and amount per tone | Medium | Only for strokes and marks |
| 9 | **Mask grid** | Computes any mask in Houdini | `rel field:tone` | Medium | Needs another program |
| 10 | **Guide curves** | Combs the direction in a few places | `rel` to curves | Medium to large | The delegate reads no curves |

What stands behind the order:

- **Light.** `kLight` in [paint.h](../src/core/paint.h) is a constant, turned by the inverse view in
  [toneMap.cpp](../src/core/toneMap.cpp). So it is fixed to the camera, and lights of the stage do nothing.
- **Detail.** Soul used [normals much softer than the shape](https://graphics.pixar.com/library/SoulVolumetricChars/paper.pdf)
  to make volumes readable [staff]. Here one radius blurs both. Two radii may be the best value on this list [inferred].
- **Region edits.** Disney gave lighters [placed grading volumes](https://media.disneyanimation.com/technology/publications/2021/the-atmosphere-of-raya-and-the-last-dragon.pdf)
  for finished smoke on Raya, so they need not ask the effects department for every shot [staff]. No use on
  stylized smoke was found.
- **Hold.** It gives rhythm, not calm. The spike found that holding on twos did not lower the change between drawings. In
  Peanuts, effects held whenever the [character's geometry did not
  change](https://history.siggraph.org/wp-content/uploads/2022/10/2015-Talks-Gabai_Hand-Drawn-looking-volumetric-effects-in-the-Peanuts-Movie.pdf)
  [staff]: a good second mode.
- **Focus.** With 13 viewers, places with [more emphasis were looked at
  more](https://gfx.cs.princeton.edu/pubs/Cole_2006_DGI/cole06_stylizedfocus.pdf), and color worked better than lines.

A region edit could look like this:

```usda
def Volume "Smoke" (prepend apiSchemas = ["LineVolumeAPI"])
{
    vector3f npr:volume:lightDirection = (-0.55, 0.62, 0.56)
    token npr:volume:lightSpace = "world"
    rel npr:volume:edits = [</Edits/WarmCore>]
}
def Sphere "WarmCore" (prepend apiSchemas = ["LineVolumeEditAPI"])
{
    float npr:edit:softness = 0.6
    float npr:edit:tone = 0.35      # added before the cut
    float npr:edit:density = 1      # factor; 0 cuts a hole
    float npr:edit:heat = 0         # added to the heat
    float npr:edit:detail = 0
}
```

The shape can be keyed or parented to a character with no new code. The delegate must keep it out of its surfaces, or the
helper gets an outline.

**Few combined controls beat many small ones.** On Elemental one anger control made the pattern tighter, the style harsher
and the motion faster, together ([Hoffman et al.](https://graphics.pixar.com/library/ElementalFire/paper.pdf)) [staff]. In
a study of lighting tools, [painting the goal and letting a solver find the
lights](https://digitalcommons.dartmouth.edu/cs_tr/318) was more cumbersome than setting them [extract]. So "calm to wild"
sliders are worth having if they write plain attributes, and solvers are not.

### What is there already, but hidden

- **Missing from the panel, but can be authored:** `smooth`, `strokes`, `frames`, `resolution`, `heatCuts`, `places`. To
  show them needs no renderer code.
- **Constants:** the light; how much shadow and ambient light count; the smallest shape (120 square pixels); sizes, length
  and tints of strokes; the blur of the direction field.
- **Hand settings that paint throws away:** `paintOf` resets taper, pressure, wobble and others. That is right for fills,
  where strokes side by side must leave no gap. Letting some through makes sense only for carried strokes and new open
  styles. Outlines and tone borders have a hand already.

## Shared groundwork

The ray march computes more than it keeps. The first four outputs below are each a few lines in one loop, plus a blur.
Depth layers are medium to large work [inferred]. Time and memory were not measured.

| Output | State today | Unlocks |
|---|---|---|
| **Optical depth** as a float | Follows from opacity, but the ray stops when 0.3 % is left to see | Even contour levels, engraving, gradation in thick smoke |
| **Mean normal** | The direction in which smoke thins is computed at every sample, used for light, dropped | Rim, facets, painted-sphere tones, a direction for hatching |
| **Shadow and form apart** | Multiplied into one number | The "form or shadow" slider |
| **Entry depth** | Only the mean depth is kept | Fold lines between puffs, a better anchor for patterns |
| **Depth layers**, 4 to 7 | None | Cut paper, true overlaps, inner scallops |
| **Velocity for every fill** | Read only for `strokes` | Flow lines, patterns that travel with the smoke |

## A suggested order

Judge each step on a file with real eddies: the spike's puff has none. The spike also has older copies of the tone map and
shapes. So take its sheets and its flicker measure, but draw from the core's present tone map.

1. **Show the hidden settings in the panel.** Proves which of them artists touch.
2. **Prototype contour lines and engraved lines, as pictures only.** Proves whether tone by line width reads as smoke. Add
   72 frames, to see if tone sliding under fixed lines disturbs.
3. **One small package:** light direction, detail with two radii, smallest shape, lost edges. They share the plumbing of
   about eight files for each attribute. Proves that control helps all three present looks. Defaults keep today's picture.
4. **Ship the line style that won in step 2.** Proves a volume style with no areas, the first fit for SVG, which has no
   volumes today.
5. **Region edits**, with tone, density and heat. Proves the one mechanism, and answers how an edit looks in streaming
   smoke.
6. **Break-up, mist as paper, hold.** Proves that smoke can end without fading.
7. **Marks:** the shared tracing function, then hatching, then dots.
8. **Normals and layers:** rim, fold lines, cut paper. After that decide on scallops, ribbons and facets.

## Risks and open points

- **Motion is the main unknown.** Marks fixed to the picture are steady, but smoke slides under them. Marks on the smoke
  need places that last. Marks placed anew in each frame flicker. No paper was found that hatches or stipples moving smoke
  and reports how it holds.
- **Frames must stand alone.** Elemental replaced a costly coherence step by a [moving average over
  frames](https://graphics.pixar.com/library/ElementalNST/paper.pdf) [staff]. That is cheap, but needs the result of the
  frame before, so frames drawn alone or out of order would differ. `npr:volume:frames = 3` reads neighbors instead, and
  keeps the rule. Carried strokes are the one exception, with their places file.
- **Tiles.** Line families and dot grids must count from the whole picture, as rays do now.
- **Names.** The [full-frame styles of #65](../src/core/frame.h) include hatching and comic dots. They are Metal filters on
  another renderer's picture, macOS only. Painted volumes lie over their result and are not stylized by them. They overlap
  in name only, so the docs should say so.
- **License.** All of this can be written from papers. Copyleft code is for study only.
- **Patents. Not legal advice, and no systematic search.** Status is what Google Patents lists.
  - Active: [US 10,467,794](https://patents.google.com/patent/US10467794B2/en) (Autodesk, to 2037), drawn objects moved by
    flow particles. Read its claims before moving drawn shapes by flow.
  - Active: [US 8,988,461](https://patents.google.com/patent/US8988461) (Disney, to 2033), a user's strokes placed in 3D by
    a field. Guide curves that only turn our own strokes look different, but have it checked.
  - Active: [US 9,396,580](https://patents.google.com/patent/US9396580B1/en) (Disney, to 2034), artistic light by photon
    beams. Nothing here uses those.
  - Listed as expired: [US 8,446,413](https://patents.google.com/patent/US8446413B2/en) on engraved images, and
    [US 8,115,766](https://patents.google.com/patent/US8115766B2/en) on illustrating flow.
- **Not verified:** whether usdcc passes lights, helper shapes and their attributes to the delegate; the cost of extra
  outputs; whether the spike still builds; how many real caches carry velocity.

## Decisions this needs

1. **Which direction first:** graphic line styles (1, 2), or painterly endings (3, 4)? I would take the lines.
2. **Is a line style a new `fill`, or a layer of marks over any fill?** Relief contours want a middle tone under them. A
   separate setting (proposal: `npr:volume:marks`) allows that. I would take the separate setting.
3. **Is the default light fixed to the camera or to the world?** Keep the camera, so no picture changes, and offer both.
4. **May helper shapes in the stage steer the paint?** It is the largest gain in control, and a new kind of prim for this
   renderer.
5. **What does a hold keep still:** the smoke and its marks, or the camera too? I would hold the smoke and its marks.
6. **May a style need velocity?** If not, ribbons and flame tongues are out, and patterns stay fixed in space.

## What the prototype showed

[spikes/volume_lines](../spikes/volume_lines/README.md) drew contour lines and engraved lines on 30 December 2026, from the
core's own tone map: stills, 72 frames of simulated smoke, a camera that turns, and two real files. What it changes here:

- **Engraved lines should come first,** before contour lines. They show form better than flat tones, and seen from afar they
  flash less than half as much as today's flat shapes: 0.089 against 0.196 % of the way from black to white, and 0.044 with
  softer forms.
- **Contour lines with relief work as well.** Loops that open and join between two frames are their weak spot.
- **They have to follow the depth, not the tone.** Contour lines of the tone are noise. Mean depth is enough: neither style
  needed a new output of the ray march.
- **Two radii are worth it.** Soft light and depth inside a sharp border took a third to a half off the flicker.
- **Cost is no issue.** The lines take 4 to 15 ms a picture, after the tone map.
- **Tone sliding under fixed lines** gave no high numbers. Whether it disturbs is for the eye, on the film.
