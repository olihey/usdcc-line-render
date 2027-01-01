"""A bust with long hair and a fringe that swings while the head turns, for the spike beside this file.

    PYTHONPATH=$HOME/deps/usd-26.11/lib/python3.13/site-packages \\
        uv run --no-project --python 3.13 --with numpy python make_hair.py hair.usdc

Y is up, the face looks along Z, and a head is two units high. Nothing is simulated: strands follow the head the later the
farther from their root a place is, and are pushed out of the bust.
"""
import argparse

import numpy as np
from pxr import Gf, Sdf, Usd, UsdGeom, Vt

POINTS = 16  # of a strand in the file
STEPS = 48   # of its way while it is made

# The bust: middle and half sizes of its round parts.
HEAD = (np.array([0.0, 0.0, 0.0]), np.array([0.80, 1.00, 0.88]))
NECK = (np.array([0.0, -1.25, -0.12]), np.array([0.36, 0.75, 0.36]))
CHEST = (np.array([0.0, -2.60, -0.15]), np.array([1.25, 0.90, 0.62]))


def smooth(low, high, x):
    t = np.clip((x - low) / (high - low), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def pushed_out(points, parts, gap):
    """Points that are inside of a part, moved to `gap` above it."""
    for middle, sizes in parts:
        size = sizes + np.reshape(gap, (-1, 1))
        way = (points - middle) / size
        far = np.linalg.norm(way, axis=-1, keepdims=True)
        points = np.where(far < 1.0, middle + way / np.maximum(far, 1e-9) * size, points)
    return points


def turned(points, angle):
    """Points turned around the vertical axis, each by an angle of its own."""
    c, s = np.cos(angle), np.sin(angle)
    x, y, z = np.moveaxis(points, -1, 0)
    return np.stack([c * x + s * z, y, c * z - s * x], axis=-1)


def scalp(count, random):
    """Where strands start, as directions from the middle of the head, and whether they are of the fringe."""
    found = np.zeros((0, 3))
    while len(found) < count:
        d = random.normal(size=(count * 4, 3))
        d /= np.linalg.norm(d, axis=1, keepdims=True)
        # The hair starts above the forehead and goes down to the neck behind the ears.
        line = 0.62 * smooth(-0.1, 0.75, d[:, 2]) - 0.35 * (1.0 - smooth(-0.1, 0.75, d[:, 2]))
        found = np.concatenate([found, d[d[:, 1] > line]])
    d = found[:count]
    return d, (d[:, 2] > 0.52) & (np.abs(d[:, 0]) < 0.42)


def ways(d, fringe, lengths, gap):
    """How strands lie at rest: over the head away from the parting, then down."""
    at = d * (HEAD[1] + gap[:, None])
    side = np.where(d[:, 0] >= 0.0, 1.0, -1.0) * np.maximum(np.abs(d[:, 0]), 0.25)
    way = np.stack([side, np.full(len(d), 0.15), np.where(fringe, 1.3, 0.1 * d[:, 2] - 0.25)], axis=1)
    way /= np.linalg.norm(way, axis=1, keepdims=True)
    points, step = [at], (lengths / (STEPS - 1))[:, None]
    for _ in range(STEPS - 1):
        way = way + np.array([0.0, -5.0, 0.0]) * step
        way /= np.linalg.norm(way, axis=1, keepdims=True)
        to = pushed_out(at + way * step, (HEAD, NECK, CHEST), gap)
        way = to - at
        way /= np.maximum(np.linalg.norm(way, axis=1, keepdims=True), 1e-9)
        at = at + way * step
        points.append(at)
    return np.stack(points, axis=1)


def groom(count, locks, seed):
    """The strands at rest, and the number of the lock that each is of."""
    random = np.random.default_rng(seed)
    d, fringe = scalp(count, random)
    # Locks start evenly over the scalp, and closer together at the fringe, whose hair is short.
    far, starts = np.full(count, np.inf), [int(np.argmax(d[:, 1]))]
    for _ in range(locks):
        away = np.linalg.norm(d - d[starts[-1]], axis=1) * np.where(fringe, 2.2, 1.0)
        away[fringe != fringe[starts[-1]]] = np.inf
        far = np.minimum(far, away)
        starts.append(int(np.argmax(np.where(np.isinf(far), 9.0, far))))
    starts = np.array(starts)
    away = np.linalg.norm(d[:, None] - d[starts][None], axis=2)
    away[fringe[:, None] != fringe[starts][None]] = np.inf
    away[(d[:, None, 0] >= 0.0) != (d[starts][None, :, 0] >= 0.0)] += 9.0
    lock = np.argmin(away, axis=1)

    of_lock = np.where(fringe[starts], random.uniform(1.15, 1.5, len(starts)), random.uniform(3.4, 4.6, len(starts)))
    above = random.uniform(0.05, 0.16, len(starts))
    lengths = of_lock[lock] * random.uniform(0.88, 1.0, count)
    gap = above[lock] + random.uniform(-0.03, 0.03, count)
    own, middle = ways(d, fringe, lengths, gap), ways(d[starts], fringe[starts], of_lock, above)
    # The strands of a lock come together at its end.
    u = np.linspace(0.0, 1.0, STEPS)[None, :, None]
    strands = own + (middle[lock] - own) * 0.82 * smooth(0.15, 1.0, u)
    # And each lock bends its own way.
    bend = random.normal(size=(len(starts), 3)) * np.array([0.35, 0.0, 0.25]) * (of_lock / 4.6)[:, None]
    return strands + bend[lock][:, None] * u ** 3, lock


def posed(rest, lock, time, seed):
    """The strands at a time in seconds."""
    random = np.random.default_rng(seed + 1)
    phase = random.uniform(0.0, 2.0 * np.pi, lock.max() + 1)[lock][:, None]
    strength = random.uniform(0.6, 1.4, lock.max() + 1)[lock][:, None]
    u = np.linspace(0.0, 1.0, STEPS)[None, :]
    points = turned(rest, turn(time - 0.28 * u ** 1.3))
    sway = u ** 2 * strength
    points[..., 0] += 0.16 * sway * np.sin(3.1 * time - 2.2 * u + 0.5 * phase)
    points[..., 2] += 0.12 * sway * np.sin(2.3 * time - 1.7 * u + phase)
    head = (HEAD[0], np.array([0.84, 1.0, 0.84]))
    flat = pushed_out(points.reshape(-1, 3), (head, NECK, CHEST), np.full(points.shape[0] * STEPS, 0.03))
    return flat.reshape(points.shape)


def turn(time):
    return 0.75 * np.sin(2.0 * np.pi * time / 2.0)


def ball(middle, sizes, rows=48, columns=72):
    """A round part as a mesh, with a nose on the head."""
    v, u = np.meshgrid(np.linspace(0.0, np.pi, rows + 1)[1:-1], np.arange(columns) * 2.0 * np.pi / columns, indexing="ij")
    d = np.stack([np.sin(v) * np.sin(u), np.cos(v), np.sin(v) * np.cos(u)], axis=-1).reshape(-1, 3)
    points = d * sizes
    if sizes is HEAD[1]:
        nose = np.exp(-((points[:, 0] / 0.09) ** 2) - ((points[:, 1] + 0.22) / 0.14) ** 2) * (points[:, 2] > 0.0)
        points[:, 2] += 0.17 * nose
        points[:, 0] *= 1.0 - 0.3 * smooth(-0.1, -1.0, points[:, 1])  # the chin
    points = np.concatenate([points, [[0.0, sizes[1], 0.0], [0.0, -sizes[1], 0.0]]]) + middle
    top, counts, faces = len(points) - 2, [], []
    for c in range(columns):
        n = (c + 1) % columns
        faces += [top, c, n]
        counts.append(3)
        for r in range(rows - 2):
            faces += [r * columns + c, (r + 1) * columns + c, (r + 1) * columns + n, r * columns + n]
            counts.append(4)
        last = (rows - 2) * columns
        faces += [last + c, top + 1, last + n]
        counts.append(3)
    return points, counts, faces


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("file")
    parser.add_argument("--strands", type=int, default=9000)
    parser.add_argument("--locks", type=int, default=80)
    parser.add_argument("--frames", type=int, default=60)
    parser.add_argument("--seed", type=int, default=3)
    options = parser.parse_args()

    stage = Usd.Stage.CreateNew(options.file)
    UsdGeom.SetStageUpAxis(stage, UsdGeom.Tokens.y)
    stage.SetStartTimeCode(1)
    stage.SetEndTimeCode(options.frames)
    stage.SetTimeCodesPerSecond(30)
    stage.SetFramesPerSecond(30)
    for name, part in (("Head", HEAD), ("Neck", NECK), ("Chest", CHEST)):
        points, counts, faces = ball(*part)
        mesh = UsdGeom.Mesh.Define(stage, f"/Bust/{name}")
        mesh.CreatePointsAttr(Vt.Vec3fArray.FromNumpy(points.astype(np.float32)))
        mesh.CreateFaceVertexCountsAttr(counts)
        mesh.CreateFaceVertexIndicesAttr(faces)
        mesh.CreateSubdivisionSchemeAttr("none")
        mesh.CreateDisplayColorAttr([(0.80, 0.62, 0.52)])
        if name == "Head":
            angle = mesh.AddRotateYOp()
            for frame in range(1, options.frames + 1):
                angle.Set(float(np.degrees(turn((frame - 1) / 30.0))), frame)

    rest, lock = groom(options.strands, options.locks, options.seed)
    picked = np.round(np.linspace(0, STEPS - 1, POINTS)).astype(int)
    hair = UsdGeom.BasisCurves.Define(stage, "/Hair")
    hair.CreateTypeAttr("cubic")
    hair.CreateBasisAttr("catmullRom")
    hair.CreateWrapAttr("pinned")
    hair.CreateCurveVertexCountsAttr([POINTS] * options.strands)
    thin = np.tile(0.012 * (1.0 - 0.8 * np.linspace(0.0, 1.0, POINTS) ** 3), options.strands)
    hair.CreateWidthsAttr(Vt.FloatArray.FromNumpy(thin.astype(np.float32)))
    hair.SetWidthsInterpolation("vertex")
    hair.CreateDisplayColorAttr([(0.45, 0.20, 0.07)])
    at_rest = Vt.Vec3fArray.FromNumpy(rest[:, picked].reshape(-1, 3).astype(np.float32))
    UsdGeom.PrimvarsAPI(hair).CreatePrimvar("rest", Sdf.ValueTypeNames.Point3fArray, "vertex").Set(at_rest)
    points = hair.CreatePointsAttr()
    extent = hair.CreateExtentAttr()
    for frame in range(1, options.frames + 1):
        now = posed(rest, lock, (frame - 1) / 30.0, options.seed)[:, picked].reshape(-1, 3).astype(np.float32)
        points.Set(Vt.Vec3fArray.FromNumpy(now), frame)
        extent.Set([Gf.Vec3f(*map(float, now.min(0))), Gf.Vec3f(*map(float, now.max(0)))], frame)

    camera = UsdGeom.Camera.Define(stage, "/Camera")
    camera.CreateFocalLengthAttr(50.0)
    camera.CreateHorizontalApertureAttr(36.0)
    camera.CreateVerticalApertureAttr(20.25)
    camera.CreateClippingRangeAttr((0.1, 100.0))
    camera.AddTranslateOp().Set((0.0, -1.3, 13.0))
    stage.GetRootLayer().Save()
    print(f"{options.strands} strands in {lock.max() + 1} locks, {options.frames} frames: {options.file}")


if __name__ == "__main__":
    main()
