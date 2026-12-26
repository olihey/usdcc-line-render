#!/usr/bin/env python3
"""Writes the corpus: scenes whose lines are hard to hide correctly.

Every point is meant to lie on a grid, `corpus:grid` in the layer's custom data. What the files
hold is off by the rounding of floats and of transforms, as in any real file. The test snaps
points back to the grid, so that "in one plane" has one right answer.

Solids may touch, and the renderer must not draw a line for that. The exact answer has no lines for
solids that run into each other: a scene where they do says so, by `corpus:crossings`.

Usage: make_corpus.py [folder]. Needs only Python. The scenes are committed; run this after a change.
"""
import math
import sys
from pathlib import Path

GRID = 0.001


def num(v):
    v = round(v, 6)
    return repr(int(v)) if v == int(v) else repr(v)


def vec(v):
    return "(" + ", ".join(num(c) for c in v) + ")"


# ---- Meshes: (points, faces). Faces are flat and convex, and wind outwards.

def cells(xs, ys, zs, filled):
    """The surface of the boxes between grid lines that `filled(i, j, k)` names, as one mesh.
    A flat side is then many faces that meet at no angle."""
    points, faces, index = [], [], {}

    def point(i, j, k):
        if (i, j, k) not in index:
            index[i, j, k] = len(points)
            points.append((xs[i], ys[j], zs[k]))
        return index[i, j, k]

    size = (len(xs) - 1, len(ys) - 1, len(zs) - 1)

    def full(c):
        return all(0 <= c[a] < size[a] for a in range(3)) and filled(*c)

    for i in range(size[0]):
        for j in range(size[1]):
            for k in range(size[2]):
                if not full((i, j, k)):
                    continue
                for axis in range(3):
                    for side in (0, 1):
                        other = [i, j, k]
                        other[axis] += 1 if side else -1
                        if full(other):
                            continue
                        u, v = (axis + 1) % 3, (axis + 2) % 3
                        corners = [(0, 0), (1, 0), (1, 1), (0, 1)]
                        if not side:
                            corners.reverse()
                        face = []
                        for a, b in corners:
                            c = [i, j, k]
                            c[axis] += side
                            c[u] += a
                            c[v] += b
                            face.append(point(*c))
                        faces.append(face)
    return points, faces


def box(x, y, z):
    return cells([0, x], [0, y], [0, z], lambda i, j, k: True)


def circle(radius, sides):
    return [(round(radius * math.cos(2 * math.pi * i / sides), 3),
             round(radius * math.sin(2 * math.pi * i / sides), 3)) for i in range(sides)]


def cylinder(radius, height, sides=16):
    ring = circle(radius, sides)
    points = [(x, y, 0) for x, y in ring] + [(x, y, height) for x, y in ring]
    faces = [[i, (i + 1) % sides, sides + (i + 1) % sides, sides + i] for i in range(sides)]
    faces += [list(range(sides))[::-1], list(range(sides, 2 * sides))]
    return points, faces


def tube(inner, outer, height, sides=16):
    points = [(x, y, z) for z in (0, height) for r in (outer, inner) for x, y in circle(r, sides)]
    faces = []
    for i in range(sides):
        j = (i + 1) % sides
        o0, o1, n0, n1 = i, j, sides + i, sides + j
        top = 2 * sides
        faces += [[o0, o1, top + o1, top + o0], [n1, n0, top + n0, top + n1],
                  [o1, o0, n0, n1], [top + o0, top + o1, top + n1, top + n0]]
    return points, faces


# ---- USD text.

def indent(text, by=1):
    return "".join("    " * by + line + "\n" if line else "\n" for line in text.splitlines())


def mesh(name, geometry, ops=()):
    points, faces = geometry
    body = "uniform token subdivisionScheme = \"none\"\n"
    body += "int[] faceVertexCounts = [%s]\n" % ", ".join(str(len(f)) for f in faces)
    body += "int[] faceVertexIndices = [%s]\n" % ", ".join(str(i) for f in faces for i in f)
    body += "point3f[] points = [%s]\n" % ", ".join(vec(p) for p in points)
    return 'def Mesh "%s"\n{\n%s}\n' % (name, indent(body + transform(ops)))


def transform(ops):
    """`ops`: pairs such as ("translate", (1, 2, 3)), the outermost first."""
    if not ops:
        return ""
    kinds = {"translate": "double3", "rotateXYZ": "float3", "scale": "float3"}
    body, order = "", []
    for i, (op, value) in enumerate(ops):
        name = "xformOp:%s:op%d" % (op, i)
        body += "%s %s = %s\n" % (kinds[op], name, vec(value))
        order.append('"%s"' % name)
    return body + "uniform token[] xformOpOrder = [%s]\n" % ", ".join(order)


def group(name, children, ops=(), kind="def"):
    return '%s Xform "%s"\n{\n%s}\n' % (kind, name, indent(transform(ops) + "\n".join(children)))


def instance(name, prototype, ops=()):
    return 'def Xform "%s" (\n    instanceable = true\n    references = </%s>\n)\n{\n%s}\n' % (
        name, prototype, indent(transform(ops)))


def at(*p):
    return [("translate", p)]


# ---- Cameras. `towards` points from the scene to the camera, in whole numbers.

VIEWS = {
    "Front": (0, -1, 0),
    "Side": (1, 0, 0),
    "Top": (0, 0, 1),
    "Isometric": (1, -1, 1),   # opposite corners of a cube fall on one point
    "Dimetric": (1, -1, 2),
    "Oblique": (2, -7, 3),
    "Perspective": (3, -5, 4),
    # Barely past a side: planes seen almost edge-on, and rays that all but lie in them.
    "GrazingFront": (1, -60, 0),
    "GrazingTop": (0, -1, 50),
    "GrazingEdge": (40, -40, 1),
    "Askew": (-5, -3, 2),
    "Behind": (-3, 7, 5),
    "PerspectiveBehind": (-4, 3, 2),
    # From 200 times as far, with nothing clipped in between, as many files have it.
    "Distant": (2, -7, 3),
}
BELOW = {
    "Bottom": (0, 0, -1),
    "IsometricBelow": (1, -1, -1),
    "ObliqueBelow": (2, -7, -4),
    "PerspectiveBelow": (3, -5, -6),
}


def camera(name, towards, center, size, grid):
    length = math.sqrt(sum(c * c for c in towards))
    z = [c / length for c in towards]
    up = (0, 1, 0) if towards[0] == towards[1] == 0 else (0, 0, 1)
    x = [up[1] * z[2] - up[2] * z[1], up[2] * z[0] - up[0] * z[2], up[0] * z[1] - up[1] * z[0]]
    n = math.sqrt(sum(c * c for c in x))
    x = [c / n for c in x]
    y = [z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]]
    perspective = name.startswith("Perspective")
    distance = (200 if name == "Distant" else 2.2) * size
    eye = [c + distance * d for c, d in zip(center, z)]
    if perspective:
        eye = [round(round(e / grid) * grid, 6) for e in eye]
    rows = ", ".join("(%r, %r, %r, 0)" % tuple(r) for r in (x, y, z))
    body = "custom int3 corpus:towards = %s\n" % vec(towards) if not perspective else ""
    body += 'token projection = "%s"\n' % ("perspective" if perspective else "orthographic")
    aperture = 24 if perspective else 10 * size
    body += "float horizontalAperture = %s\nfloat verticalAperture = %s\n" % (num(aperture), num(aperture))
    body += "float focalLength = 48\n" if perspective else ""
    near = 1 if name == "Distant" else distance - size
    body += "float2 clippingRange = (%s, %s)\n" % (num(near), num(distance + size))
    body += "matrix4d xformOp:transform = ( %s, (%r, %r, %r, 1) )\n" % ((rows,) + tuple(eye))
    body += 'uniform token[] xformOpOrder = ["xformOp:transform"]\n'
    return 'def Camera "%s"\n{\n%s}\n' % (name, indent(body))


SCENES = {}


def scene(name, about, center, size, prims, prototypes=(), views=VIEWS, grid=GRID, crossings=False):
    text = '#usda 1.0\n(\n    doc = """%s"""\n    customLayerData = {\n' % about
    if crossings:
        text += '        bool "corpus:crossings" = true\n'
    text += '        double "corpus:grid" = %r\n    }\n    defaultPrim = "World"\n' % grid
    text += '    metersPerUnit = 0.001\n    upAxis = "Z"\n)\n\n'
    text += "\n".join(list(prototypes) + [group("World", prims),
                      group("Cameras", [camera(n, t, center, size, grid) for n, t in views.items()])])
    SCENES[name] = text


# ---- CAD.

scene("cad_flush_blocks",
      "Twenty-seven blocks that touch on all sides. In the front views every ray to the camera runs "
      "inside a plane where blocks meet; in the isometric one every edge lies on others.",
      (15, 15, 15), 56,
      [mesh("Block_%d%d%d" % (i, j, k), box(10, 10, 10), at(10 * i, 10 * j, 10 * k))
       for i in range(3) for j in range(3) for k in range(3)])

scene("cad_flush_decimals",
      "Blocks a tenth of a unit wide, placed by nested transforms: planes meant to be one differ by "
      "the rounding of 0.1, 0.3 and 0.7.",
      (1.05, 1.05, 1.05), 4,
      [group("Row_%d" % k,
             [mesh("Block_%d%d" % (i, j), box(0.7, 0.7, 0.7), at(0.7 * i, 0.7 * j, 0)) for i in range(3)
              for j in range(3)], at(0, 0, 0.7 * k)) for k in range(3)])

scene("cad_inlays",
      "Panels that lie exactly in the faces of a block, on the sides one sees and on those one does "
      "not. Nothing tells which of the two surfaces is in front.",
      (20, 15, 10), 58,
      [mesh("Block", box(40, 30, 20)),
       mesh("TopPanel", ([(5, 5, 20), (35, 5, 20), (35, 25, 20), (5, 25, 20)], [[0, 1, 2, 3]])),
       mesh("TopPanelInPanel", ([(10, 10, 20), (30, 10, 20), (30, 20, 20), (10, 20, 20)], [[0, 1, 2, 3]])),
       mesh("FrontPanel", ([(5, 0, 5), (35, 0, 5), (35, 0, 15), (5, 0, 15)], [[0, 1, 2, 3]])),
       # To the very border of the face.
       mesh("SidePanel", ([(40, 0, 0), (40, 15, 0), (40, 15, 20), (40, 0, 20)], [[0, 1, 2, 3]])),
       mesh("BackPanel", ([(5, 30, 5), (5, 30, 15), (35, 30, 15), (35, 30, 5)], [[0, 1, 2, 3]])),
       mesh("BottomPanel", ([(5, 5, 0), (5, 25, 0), (35, 25, 0), (35, 5, 0)], [[0, 1, 2, 3]]))])

scene("cad_stairs",
      "One mesh whose treads and risers are cut into many flat faces, on a slab it touches.",
      (25, 20, 10), 84,
      [mesh("Slab", box(60, 50, 4), at(-5, -5, -4)),
       mesh("Stairs", cells([10 * i for i in range(6)], [0, 10, 25, 40], [5 * i for i in range(6)],
                            lambda i, j, k: k <= i))])

scene("cad_bracket",
      "A bracket with rectangular holes, a bar through one of them that touches its rim on all "
      "sides, and a plate against its back that the bar ends at.",
      (25, 17, 20), 88,
      [mesh("Bracket", cells([0, 10, 20, 30, 40, 50], [0, 5, 15, 25, 35, 40], [0, 5, 15, 25, 35, 40],
                             lambda i, j, k: (k == 0 and not (i in (1, 3) and j == 2)) or
                             (j == 4 and not (i in (1, 3) and k == 2)))),
       mesh("Bar", box(10, 50, 10), at(10, -10, 15)),
       mesh("BackPlate", box(50, 5, 40), at(0, 40, 0))])

scene("cad_thin_gaps",
      "Slabs with gaps of 2 units down to 0.05 before a rack of rods. Through a gap one sees pieces "
      "of rods, many shorter than a pixel or three.",
      (25, 10, 15), 60,
      [mesh("Slab_%d" % n, box(w, 2, 30), at(x, 0, 0)) for n, (x, w) in enumerate(
          [(0, 8), (10, 8), (19, 8), (27.5, 8), (35.7, 8), (43.75, 6)])] +
      [mesh("Rod_%d" % n, box(50, 1, 1), at(0, 15, 1 + 4 * n)) for n in range(7)])

scene("cad_thin_sheets",
      "Sheets 0.5, 0.1, 0.02 and 0.005 above panels that they cover: the lines below have to go, "
      "however close they are.",
      (25, 25, 0), 75,
      [mesh("Base", box(50, 50, 5), at(0, 0, -5))] +
      [p for n, (x, y, gap) in enumerate([(3, 3, 0.5), (27, 3, 0.1), (3, 27, 0.02), (27, 27, 0.005)])
       for p in (mesh("Panel_%d" % n, ([(0, 0, 0), (12, 0, 0), (12, 12, 0), (0, 12, 0)], [[0, 1, 2, 3]]),
                      at(x + 4, y + 4, 0)),
                 mesh("Sheet_%d" % n, ([(0, 0, 0), (20, 0, 0), (20, 20, 0), (0, 20, 0)], [[0, 1, 2, 3]]),
                      at(x, y, gap)))])

scene("cad_t_junctions",
      "A wall of tiles of different sizes, whose corners lie on the sides of their neighbours, "
      "before a lattice it hides. A ray through a seam must not get to the camera.",
      (30, 10, 20), 75,
      [mesh("Tile_%d" % n, box(w, 2, h), at(x, 0, z)) for n, (x, z, w, h) in enumerate(
          [(0, 0, 20, 40), (20, 0, 10, 10), (20, 10, 10, 10), (20, 20, 10, 20), (30, 0, 15, 5),
           (30, 5, 15, 15), (30, 20, 5, 20), (35, 20, 10, 20), (45, 0, 15, 13), (45, 13, 15, 14),
           (45, 27, 15, 13)])] +
      # The lattice's rods are where the seams are.
      [mesh("Post_%d" % n, box(1, 1, 30), at(x, 6, 5)) for n, x in enumerate([20, 30, 35, 45])] +
      [mesh("Rail_%d" % n, box(50, 1, 1), at(5, 8, z)) for n, z in enumerate([10, 20, 27])])

_part = cells([0, 10, 20], [0, 10], [0, 5, 10], lambda i, j, k: i == 0 or k == 0)
scene("cad_turned_parts",
      "One part placed by turns of 90 degrees and mirrored, so that its copies touch: sines and "
      "cosines leave zeros that are none.",
      (20, 15, 15), 66,
      [group("Part_%d" % n, [mesh("Part", _part)], ops) for n, ops in enumerate([
          at(0, 0, 0),
          [("translate", (30, 10, 20)), ("rotateXYZ", (0, 180, 0)), ("translate", (0, -10, 0))],
          [("translate", (40, 0, 0)), ("scale", (-1, 1, 1))],
          [("translate", (0, 20, 0)), ("scale", (1, -1, 1))],
          [("translate", (40, 10, 0)), ("rotateXYZ", (0, 0, 90))],
          [("translate", (20, 10, 20)), ("rotateXYZ", (90, 0, 0)), ("scale", (1, 1, -1))],
          [("translate", (10, 10, 30)), ("rotateXYZ", (-90, 90, 0)), ("scale", (1, -1, 1))]])])



def far(name, about, offset, grid):
    placed = [mesh("Placed_%d" % n, box(10, 10, 10), at(offset[0] + 10 * n, offset[1], offset[2])) for n in range(3)]
    points, faces = box(10, 10, 20)
    baked = [mesh("Baked_%d" % n, ([(x + offset[0] + 10 * n, y + offset[1] + 10, z + offset[2])
                                    for x, y, z in points], faces)) for n in range(3)]
    scene(name, about, tuple(c + o for c, o in zip((15, 10, 10), offset)), 50, placed + baked, grid=grid)


far("cad_far_away",
    "Touching blocks 15 meters from the origin, half of them placed by a transform, half by their "
    "points. A float has steps of a thousandth of a unit there, but holds these numbers exactly.",
    (12000, -8000, 4000), GRID)
far("cad_far_away_decimals",
    "The same where no float holds the numbers: points and transforms disagree by up to half of a "
    "thousandth of a unit about where the blocks touch.",
    (12000.3, -8000.7, 4000.1), 0.1)


def sheet(columns, rows, place, closed):
    """Triangles between rows of points, `place(u, v)` for u and v from 0 to 1, on the grid."""
    points = [tuple(round(c, 3) for c in place(i / columns, j / rows))
              for j in range(rows if closed else rows + 1) for i in range(columns if closed else columns + 1)]
    across = columns if closed else columns + 1
    faces = []
    for j in range(rows):
        for i in range(columns):
            a, b = j * across + i, j * across + (i + 1) % across
            c, d = (((j + 1) % rows if closed else j + 1) * across + k for k in ((i + 1) % across, i))
            faces += [[a, b, c], [a, c, d]]
    return points, faces


def ring(u, v):
    a, b = 2 * math.pi * u, 2 * math.pi * v
    r = 14 + 5 * math.cos(b)
    return r * math.cos(a), r * math.sin(a), 5 * math.sin(b)


def waves(u, v):
    return 60 * u - 30, 50 * v - 25, 2.5 * math.sin(14 * u) * math.cos(11 * v)


scene("cad_curved",
      "Fine triangles: a ring before itself, over a wavy sheet and a post it surrounds. Their "
      "contours are cut off by the surface they are on, a hair before it.",
      (0, 0, -1), 96,
      [mesh("Ring", sheet(72, 28, ring, True), at(0, 0, 4)),
       mesh("Sheet", sheet(60, 50, waves, False), at(0, 0, -10)),
       mesh("Post", cylinder(6, 18, 48), at(0, 0, -5))])

# ---- LEGO, in millimeters: studs 8 apart, a plate 3.2 high, a brick three plates.

P, H, PLATE = 8, 9.6, 3.2


def studs(nx, ny, z):
    return [mesh("Stud_%d%d" % (i, j), cylinder(2.4, 1.8), at(4 + P * i, 4 + P * j, z)) for i in range(nx)
            for j in range(ny)]


def brick(name, nx, ny, height=H, studded=True):
    return group(name, [mesh("Body", box(P * nx, P * ny, height))] + (studs(nx, ny, height) if studded else []),
                 kind="class")


def hollow_brick(name, nx, ny):
    x, y, wall, top = P * nx, P * ny, 1.5, 1
    body = cells([0, wall, x - wall, x], [0, wall, y - wall, y], [0, H - top, H],
                 lambda i, j, k: k == 1 or not (i == 1 and j == 1))
    tubes = [mesh("Tube_%d%d" % (i, j), tube(2.4, 3.255, H - top), at(P * (i + 1), P * (j + 1), 0))
             for i in range(nx - 1) for j in range(ny - 1)]
    return group(name, [mesh("Body", body)] + tubes + studs(nx, ny, H), kind="class")


scene("lego_wall",
      "A wall in running bond. The studs of a course are inside the bricks above it and must not show.",
      (32, 8, 15), 76,
      [instance("Brick_%d_%d" % (row, n), "Brick2x4" if w == 4 else "Brick2x2", at(x * P, 0, row * H))
       for row, course in enumerate([[(0, 4), (4, 4)], [(0, 2), (2, 4), (6, 2)], [(0, 4), (4, 4)]])
       for n, (x, w) in enumerate(course)],
      [brick("Brick2x4", 4, 2), brick("Brick2x2", 2, 2)])

scene("lego_plates",
      "Three plates beside one brick: tops and seams that agree only up to the rounding of 3.2. "
      "Tiles close the top at one height.",
      (24, 8, 7), 56,
      [instance("Brick_0", "Brick2x2", at(16, 0, 0))] +
      [instance("Plate_%d_%d" % (s, n), "Plate2x2", at(x, 0, PLATE * n)) for s, x in enumerate([0, 32])
       for n in range(3)] +
      [instance("Tile_%d" % n, "Tile2x2", at(16 * n, 0, H)) for n in range(2)],
      [brick("Brick2x2", 2, 2), brick("Plate2x2", 2, 2, PLATE), brick("Tile2x2", 2, 2, PLATE, False)])

scene("lego_baseplate",
      "Bricks on a plate with studs, seen past rows of studs that line up.",
      (32, 32, 6), 96,
      [instance("Base", "Plate8x8", at(0, 0, -PLATE)),
       instance("Brick_0", "Brick2x4", at(0, 24, 0)),
       instance("Brick_1", "Brick2x4", [("translate", (56, 16, 0)), ("rotateXYZ", (0, 0, 90))]),
       instance("Brick_2", "Brick2x2", at(40, 16, H))],
      [brick("Plate8x8", 8, 8, PLATE), brick("Brick2x4", 4, 2), brick("Brick2x2", 2, 2)])

scene("lego_underside",
      "Hollow bricks from above and below. Tubes end in the plane of the walls, and touch the studs "
      "of the brick underneath.",
      (24, 8, 10), 60,
      [instance("Lower", "Hollow2x4", at(0, 0, 0)), instance("Upper", "Hollow2x4", at(16, 0, H))],
      [hollow_brick("Hollow2x4", 4, 2)], {**VIEWS, **BELOW})

scene("lego_sideways",
      "Plates turned on their side against a brick, five plates to two studs: 5 x 3.2 = 16, nearly. "
      "Their studs run into those of the brick, by 0.2.",
      (24, 8, 13), 64,
      [instance("Below", "Brick2x4", at(0, 0, 0))] +
      [instance("Turned_%d" % n, "Plate2x2", [("translate", (PLATE * n, 0, H + 16)), ("rotateXYZ", (0, 90, 0))])
       for n in range(5)] +
      [instance("Beside", "Brick2x2", at(16, 0, H)),
       instance("Mirrored", "Brick2x2", [("translate", (48, 0, 0)), ("scale", (-1, 1, 1))])],
      [brick("Brick2x4", 4, 2), brick("Brick2x2", 2, 2), brick("Plate2x2", 2, 2, PLATE)], crossings=True)

if __name__ == "__main__":
    folder = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).parent
    for name, text in SCENES.items():
        (folder / (name + ".usda")).write_text(text)
    print("%d scenes" % len(SCENES))
