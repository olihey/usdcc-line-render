"""Line styles on a stage: what the panel does, without a window and without usdcc.

The renderer's rules are in the README under "Line styles". A prim asks for a LineStyle prim
with a relationship, one for each kind of line. That goes for everything below the prim, until
a prim there has the same relationship. A relationship without a target asks for no style.

Where the schemas of usdcc Line are installed, a style has every attribute with a default, and a
prim with LineStyleBindingAPI every relationship. As in the renderer, only what is authored counts.
"""

from __future__ import annotations

import os
from dataclasses import dataclass

from pxr import Sdf, Tf, Usd

STYLE_TYPE = "LineStyle"
SCOPE_NAME = "LineStyles"

# The relationships of a prim, in the order the panel shows them.
SLOTS = (
    ("line:style", "All lines"),
    ("line:outline:style", "Outline"),
    ("line:authored:style", "Authored edges"),
    ("line:border:style", "Border"),
    ("line:crease:style", "Crease"),
    ("line:intersection:style", "Intersection"),
    ("line:motion:style", "Motion"),
    ("line:hidden:style", "Hidden lines"),
    ("line:under:style", "Under the lines"),
    ("line:reflection:style", "In mirrors"),
    ("line:through:style", "Through glass"),
)

# The values the panel has fields for. A style has many more: the Attribute Editor shows them.
FIELDS = {
    "line:show": Sdf.ValueTypeNames.Bool,
    "line:width": Sdf.ValueTypeNames.Float,
    "line:color": Sdf.ValueTypeNames.Color3f,
    "line:opacity": Sdf.ValueTypeNames.Float,
    "line:dashes": Sdf.ValueTypeNames.FloatArray,
}

# What shows that a prim moves, as the panel names it. "none" is one too: it stops what the prims above say.
MOTION = "line:motion"
MOTIONS = (("lines", "Lines"), ("multiples", "Multiples"), ("smear", "Smear"))
JOINTS = "line:motion:joints"

# What goes with a motion. A smear reads all of it from the prim that says so, and from no other.
MOTION_FIELDS = {
    JOINTS: Sdf.ValueTypeNames.TokenArray,
    "line:motion:length": Sdf.ValueTypeNames.Float,
    "line:motion:lead": Sdf.ValueTypeNames.Float,
    "line:motion:smearThreshold": Sdf.ValueTypeNames.Float,
}
_TYPES = {**FIELDS, **MOTION_FIELDS, MOTION: Sdf.ValueTypeNames.Token}

_GROUPS = {"drymedia": "Dry media", "linewash": "Line and wash", "spray": "Airbrush"}


@dataclass(frozen=True)
class Binding:
    """What a prim's lines of one kind are drawn with."""

    style: Sdf.Path | None  # None: no style
    source: Sdf.Path | None  # The prim that says so: the prim itself or one above. None: nothing says anything


@dataclass(frozen=True)
class Motion:
    """What shows that a prim moves."""

    kind: str | None  # As in MOTIONS, or "none". None: nothing says anything
    source: Sdf.Path | None  # The prim that says so: the prim itself or one above


@dataclass(frozen=True)
class Preset:
    """One of the looks that come with the renderer."""

    name: str
    group: str
    file: str
    doc: str


def is_style(prim) -> bool:
    return bool(prim) and prim.GetTypeName() == STYLE_TYPE


def binding(prim, relationship: str) -> Binding:
    """The style the renderer finds for `prim`, as its scene index does."""
    at = prim
    while at and not at.IsPseudoRoot():
        asked = at.GetRelationship(relationship)
        if asked and asked.IsAuthored():
            targets = asked.GetForwardedTargets()
            return Binding(targets[0] if targets else None, at.GetPath())
        at = at.GetParent()
    return Binding(None, None)


def set_style(prims, relationship: str, style: Sdf.Path | None) -> None:
    """Makes `prims` ask for `style`, or for no style with None."""
    for prim in prims:
        prim.CreateRelationship(relationship, custom=False).SetTargets([style] if style else [])


def clear_style(prims, relationship: str) -> None:
    """Takes back what `prims` ask for in the layer that is edited, so that the prims above decide."""
    for prim in prims:
        prim.RemoveProperty(relationship)


def can_move(prim) -> bool:
    """Whether a motion goes for a prim. On a RenderSettings prim it is a setting of the picture."""
    return bool(prim) and prim.GetTypeName() != "RenderSettings"


def motion(prim, time=Usd.TimeCode.Default()) -> Motion:
    """What the renderer and the smear filter find for `prim`: what the nearest prim says, itself or above."""
    at = prim
    while at and not at.IsPseudoRoot():
        kind = value(at, MOTION, time)
        if kind is not None:
            return Motion(str(kind), at.GetPath())
        at = at.GetParent()
    return Motion(None, None)


def set_motion(prims, kind: str) -> None:
    for prim in prims:
        set_value(prim, MOTION, kind)


def clear_motion(prims) -> None:
    """Takes back all that `prims` say about their motion in the layer that is edited, so that the prims above decide."""
    for prim in prims:
        for name in (MOTION, *MOTION_FIELDS):
            prim.RemoveProperty(name)


def styles(stage) -> list[Sdf.Path]:
    """Every LineStyle prim of the stage."""
    return [prim.GetPath() for prim in stage.Traverse() if prim.GetTypeName() == STYLE_TYPE]


def styles_scope(stage) -> Sdf.Path:
    """Where the panel puts styles: below the default prim, so that a reference to the stage has them too."""
    root = stage.GetDefaultPrim()
    return (root.GetPath() if root else Sdf.Path.absoluteRootPath).AppendChild(SCOPE_NAME)


def label(stage, style: Sdf.Path) -> str:
    """A short name for a style: without the scope, where it is in it."""
    scope = styles_scope(stage)
    return str(style.MakeRelativePath(scope)) if style.HasPrefix(scope) else str(style)


def _define_scope(stage) -> Sdf.Path:
    scope = styles_scope(stage)
    if not stage.GetPrimAtPath(scope):
        stage.DefinePrim(scope, "Scope")
    return scope


def create_style(stage, name: str = "Style") -> Sdf.Path:
    """A new, empty style in the scope, with a name no prim there has yet."""
    scope = _define_scope(stage)
    base = Tf.MakeValidIdentifier(name.strip() or "Style")
    path, number = scope.AppendChild(base), 1
    while stage.GetPrimAtPath(path):
        number += 1
        path = scope.AppendChild("%s%d" % (base, number))
    stage.DefinePrim(path, STYLE_TYPE)
    return path


def presets(folder: str) -> list[Preset]:
    """The presets of the style files in `folder`, by file and then as the file has them."""
    found = []
    if not folder or not os.path.isdir(folder):
        return found
    for name in sorted(os.listdir(folder)):
        stem, extension = os.path.splitext(name)
        if extension not in (".usda", ".usd", ".usdc"):
            continue
        layer = Sdf.Layer.FindOrOpen(os.path.join(folder, name))
        if not layer:
            continue
        for prim in layer.rootPrims:
            if SCOPE_NAME in prim.nameChildren and any(rel.name.startswith("line:") for rel in prim.relationships):
                found.append(Preset(prim.name, _GROUPS.get(stem, stem.capitalize()), layer.realPath, prim.documentation))
    return found


def apply_preset(stage, prims, preset: Preset) -> Sdf.Path:
    """Draws `prims` and what is below them as `preset`, in place of what they asked for before.

    The preset's styles are copied into the stage, which then needs no other file. Those that are
    there already from an earlier time are used as they are, with what was changed in them.
    Returns the scope of the preset's styles.
    """
    layer = Sdf.Layer.FindOrOpen(preset.file)
    source = Sdf.Path.absoluteRootPath.AppendChild(preset.name)
    spec = layer.GetPrimAtPath(source) if layer else None
    if not spec:
        raise ValueError("%s has no preset %s" % (preset.file, preset.name))
    source_styles = source.AppendChild(SCOPE_NAME)
    target = _define_scope(stage).AppendChild(preset.name)
    if not stage.GetPrimAtPath(target):
        edit = stage.GetEditTarget()
        into = edit.MapToSpecPath(target)
        Sdf.CreatePrimInLayer(edit.GetLayer(), into.GetParentPath())
        Sdf.CopySpec(layer, source_styles, edit.GetLayer(), into)
    for prim in prims:
        for relationship, _ in SLOTS:
            prim.RemoveProperty(relationship)
        for rel in spec.relationships:
            targets = [path.ReplacePrefix(source_styles, target) for path in rel.targetPathList.GetAddedOrExplicitItems()]
            prim.CreateRelationship(rel.name, custom=False).SetTargets(targets)
    return target


def value(style, name: str, time=Usd.TimeCode.Default()):
    """A value of a prim, or None where nobody gave it one. A style leaves that to the next style."""
    attribute = style.GetAttribute(name)
    return attribute.Get(time) if attribute and attribute.HasAuthoredValue() else None


def is_animated(style, name: str) -> bool:
    """Whether a value has time samples. They win over a value without a time, so setting one would do nothing."""
    attribute = style.GetAttribute(name)
    return bool(attribute) and attribute.GetNumTimeSamples() > 0


def set_value(style, name: str, new) -> None:
    style.CreateAttribute(name, _TYPES[name], custom=False).Set(new)


def clear_value(style, name: str) -> None:
    """Takes a value out of the layer that is edited."""
    style.RemoveProperty(name)


def parse_dashes(text: str) -> list[float] | None:
    """Lengths of dashes and gaps from a text such as "6 4" or "10, 3, 0, 3". None if it is not that."""
    try:
        numbers = [float(part) for part in text.replace(",", " ").split()]
    except ValueError:
        return None
    return numbers if all(number >= 0 for number in numbers) else None


def format_dashes(dashes) -> str:
    return " ".join("%g" % number for number in dashes or ())


def parse_joints(text: str) -> list[str]:
    """Names of joints from a text such as "LeftHand, RightHand". Of a joint's path only the last part is a name."""
    names = [part.strip("/").rsplit("/", 1)[-1] for part in text.replace(",", " ").split()]
    return list(dict.fromkeys(name for name in names if name))


def format_joints(joints) -> str:
    return " ".join(str(joint) for joint in joints or ())


def to_display(linear: float) -> float:
    """A linear value as sRGB, as a screen shows it."""
    linear = min(max(linear, 0.0), 1.0)
    return linear * 12.92 if linear <= 0.0031308 else 1.055 * linear ** (1 / 2.4) - 0.055


def to_linear(display: float) -> float:
    display = min(max(display, 0.0), 1.0)
    return display / 12.92 if display <= 0.04045 else ((display + 0.055) / 1.055) ** 2.4
