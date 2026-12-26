# The visibility corpus

Scenes in which it is hard to tell which lines are hidden: faces that lie in one plane, solids that
touch, rays that run along a seam, coordinates that no float holds. Twelve scenes are CAD parts, one of
them curved, and five are LEGO. Each has 14 cameras or more: straight from the front, side and top,
isometric, barely past a side, in perspective, and from far away. That makes 242 views.

`corpus_test` renders each view with the delegate, as a host does, and compares the picture with an
exact answer.

## The exact answer

[exact_lines.cpp](../exact_lines.cpp) works out which parts of which lines are visible, in whole
numbers and without a tolerance. It shares no code with the renderer, and uses neither Embree nor
Hydra. It can do so because every point of a scene is meant to lie on a grid, `corpus:grid` in the
layer's custom data. The files hold what floats and transforms make of the points; the reference snaps
them back.

- A triangle hides a point of a line when it crosses the way to the camera strictly before the point.
- A triangle's border belongs to it: no ray gets through a seam.
- A face seen edge-on hides nothing.

Two numbers come out, both in pixels of line at 900 x 900: visible lines without ink (missing), and ink
where no line is visible (extra). More than one pixel of either fails.

- A triangle seen edge-on has a contour on both sides: they lie on each other in the picture.

## The methods

`line:visibility` chooses how the renderer hides lines.

- `rounding`, the default: rays from points 3 pixels apart. A hit is ignored only when the point lies in
  the plane of the triangle, as far as the rounding of floats lets one tell, so that a line can lie on
  another object's face.
- `clip`: no rays and no samples. The shadow that each triangle throws away from the camera is cut out of
  the line. Between two meshes a shadow is wider by the rounding, which closes seams; within one mesh
  the triangles share their points, and it is not.

The rounding is worked out for each instance from the size of its coordinates and its transform. No
length has to be chosen by hand.

Both replaced `offset`, which is gone: the same rays, but blind to hits in the first ten-thousandth of
their way to the near plane. It is in the table to show what the corpus found.

| | `offset` | `rounding` | `clip` |
|---|---|---|---|
| Views of the corpus that fail, of 242 | 19 | 0 | 0 |
| Made-up views off by more than 3 pixels of line, of 3400 | 494 | 0 | 0 |
| 3000 bricks, 1000 pixels | 44 ms | 48 ms | 732 ms |
| 3000 bricks, 3000 pixels | 380 ms | 517 ms | 1700 ms |
| 490,000 triangles, 1000 pixels | 15 ms | 21 ms | 41 ms |
| Visible pieces of 3000 bricks at 1000 pixels | 197,484 | 197,484 | 207,599 |
| The same at 3000 pixels | 197,534 | 197,534 | 207,599 |

The times are of whole frames in the oblique view, on an Apple M5 Pro with 18 cores, from when the three
were compared. `clip` has since learned to look at the nearest triangles first and to stop when nothing is
left of a line: the bricks now take 420 ms at 1000 pixels and 170 ms at 3000, and `rounding` takes 56 and
64 ms. Made-up views get 3
pixels instead of 1, because of one close-up 15 meters from the origin: two lines of different parts
run less than 0.7 pixels apart there, which is as near as `clip` can tell from touching, and it drops
one of them for a few pixels.

Another 3400 views, from the same generator, had one failure for each method: that place again for
`clip`, and for `rounding` lines 2.4 pixels long, shorter than the distance between its rays.

`clip` finds the same pieces at any resolution. The rays find about one in twenty fewer, most likely
pieces shorter than their 3 pixels. The pictures pass all the same, but a vector file would lack them:
[SVG files](../../README.md#svg-files) are always made with `clip`.

No fixed offset does as well. Before the contours were corrected, of the 228 views there were then, 19
failed with an offset of 1e-4, 2 with 1e-5 and with 1e-6, 3 with 1e-7, 17 with 1e-8, and 177 with none.

## Known failures

[known_failures.txt](known_failures.txt) lists the views a method gets wrong, today none. The
test passes while a view fails as listed. It fails when it gets worse, and when it becomes good and is
still on the list.

## What it does not show

- Errors of less than about 2 pixels, such as a line that ends a little early. Also anything that falls
  on or beside another visible line: a gap narrower than that looks the same whatever is behind it.
- Authored edges, and lines where solids run into each other. Those are drawn, so every view shows that
  there are none where solids only touch. In `lego_sideways` studs do run into each other, and there they
  are off. [intersection_test.cpp](../intersection_test.cpp) has the rest.
- Files whose parts miss each other by more than rounding, say by a thousandth of a unit: to both
  methods such a gap is a gap.
- Which of several lines at one place was drawn. Priorities will need to know.

## Run

```bash
ctest --test-dir build -j 4 -R corpus
```

With a folder as its last argument, the test writes a picture of each view: missing lines are red, extra
ones blue.

```bash
PXR_PLUGINPATH_NAME=$PWD/build/plugin/usd build/tests/corpus_test tests/corpus/cad_thin_sheets.usda rounding tests/corpus/known_failures.txt /tmp
```

It can also make up cameras of its own, here 200 of them:

```bash
PXR_PLUGINPATH_NAME=$PWD/build/plugin/usd build/tests/corpus_test tests/corpus/lego_wall.usda clip --sweep 200
```

## Add a scene

Add it to [make_corpus.py](make_corpus.py) and run that, which needs only Python. Any other file works
too, if it has `corpus:grid`, cameras under `/Cameras` with `corpus:towards` where they are
orthographic, and only meshes with flat, convex faces and no subdivision.
