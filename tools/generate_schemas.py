"""Generates schemas/generatedSchema.usda and schemas/plugInfo.json from schemas/usdccLine/schema.usda.

    python tools/generate_schemas.py [--check]

Both files are in the repository, so that a build needs none of this. With --check nothing is written, and the
exit code is 1 if they are not what schema.usda gives. Run with OpenUSD's Python bindings importable (PYTHONPATH),
its libraries found (PATH on Windows) and the package jinja2, which usdGenSchema needs.
"""

import argparse
import importlib.util
import os
import subprocess
import sys
import tempfile
from pathlib import Path

SCHEMAS = Path(__file__).resolve().parent.parent / "schemas"
SOURCE = SCHEMAS / "usdccLine" / "schema.usda"
GENERATED = "generatedSchema.usda", "plugInfo.json"
# OpenUSD's own build fills these in.
PLACES = {"@PLUG_INFO_LIBRARY_PATH@": "", "@PLUG_INFO_RESOURCE_PATH@": ".", "@PLUG_INFO_ROOT@": "."}


def add_documentation(layer_path):
    """usdGenSchema keeps the first sentence of a text only, where few hosts look. This puts the whole text back."""
    from pxr import Sdf

    source = Sdf.Layer.FindOrOpen(str(SOURCE))
    layer = Sdf.Layer.FindOrOpen(str(layer_path))
    for prim in layer.rootPrims:
        original = source.GetPrimAtPath(prim.path)
        prim.documentation = original.documentation
        for prop in prim.properties:
            # A multiple-apply schema's are renamed: line:__INSTANCE_NAME__:color is color.
            name = prop.name.rpartition("__INSTANCE_NAME__:")[2]
            owner = original.properties.get(name)
            if owner:
                prop.documentation = owner.documentation
    layer.Save()


def generate(folder):
    script = Path(importlib.util.find_spec("pxr").origin).parent / "Usd" / "usdGenSchema.py"
    # As a script: imported as a module it reads its environment too late.
    run = subprocess.run([sys.executable, str(script), str(SOURCE), str(folder)], capture_output=True, text=True,
                         env={**os.environ, "USD_DISABLE_PRIM_DEFINITIONS_FOR_USDGENSCHEMA": "1"})
    if run.returncode:
        sys.exit(run.stdout + run.stderr)
    info = folder / "plugInfo.json"
    text = info.read_text(encoding="utf-8")
    for place, value in PLACES.items():
        text = text.replace(place, value)
    text = "\n".join(line.rstrip() for line in text.splitlines()) + "\n"
    info.write_text(text, encoding="utf-8", newline="\n")
    add_documentation(folder / "generatedSchema.usda")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="write nothing, and fail if the files are out of date")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        generate(Path(work))
        stale = []
        for name in GENERATED:
            new = (Path(work) / name).read_text(encoding="utf-8")
            path = SCHEMAS / name
            if path.exists() and path.read_text(encoding="utf-8") == new:
                continue
            stale.append(name)
            if not args.check:
                path.write_text(new, encoding="utf-8", newline="\n")
    if args.check and stale:
        sys.exit(f"Out of date, run tools/generate_schemas.py: {', '.join(stale)}")
    print(f"{'Written: ' + ', '.join(stale) if stale else 'Up to date'}")


if __name__ == "__main__":
    main()
