"""Checks the installed plugin over OpenUSD: that OpenUSD finds and loads hdUsdccNpr and usdccSmear and finds
the schemas, and that hdUsdccNpr draws a scene's lines, and only lines, as usdcc's own check of the pack does.

    python tools/ci/check_plugin.py <scene.usda>

Run with OpenUSD's Python bindings importable (PYTHONPATH) and its libraries found (PATH on
Windows, DYLD_LIBRARY_PATH on macOS), the plugin copied into OpenUSD's plugin/usd.
"""

import os
import struct
import sys
import tempfile
import time
import zlib

from pxr import Plug, Tf, Usd, UsdAppUtils, UsdGeom


def read_png(path):
    """Width, height, channels and rows of an 8-bit PNG."""
    data = open(path, "rb").read()
    offset, chunks, header = 8, b"", None
    while offset < len(data):
        length, kind = struct.unpack(">I4s", data[offset:offset + 8])
        body = data[offset + 8:offset + 8 + length]
        header = body if kind == b"IHDR" else header
        chunks += body if kind == b"IDAT" else b""
        offset += 12 + length
    width, height, _depth, colour = struct.unpack(">IIBB", header[:10])
    channels = {0: 1, 2: 3, 4: 2, 6: 4}[colour]
    raw, stride, rows, prev = zlib.decompress(chunks), width * channels, [], bytearray(width * channels)
    for row in range(height):
        filt = raw[row * (stride + 1)]
        line = bytearray(raw[row * (stride + 1) + 1:(row + 1) * (stride + 1)])
        for i in range(stride):
            left = line[i - channels] if i >= channels else 0
            up = prev[i]
            corner = prev[i - channels] if i >= channels else 0
            p = left + up - corner
            pa, pb, pc = abs(p - left), abs(p - up), abs(p - corner)
            paeth = left if (pa <= pb and pa <= pc) else (up if pb <= pc else corner)
            line[i] = (line[i] + (0, left, up, (left + up) // 2, paeth)[filt]) & 255
        rows.append(line)
        prev = line
    return width, height, channels, rows


def main():
    scene = sys.argv[1]
    for name in "hdUsdccNpr", "usdccSmear":
        plugin = Plug.Registry().GetPluginWithName(name)
        assert plugin is not None, f"OpenUSD did not find {name}"
        assert plugin.Load(), f"{name} failed to load"
    listed = {t.typeName for t in Plug.Registry.GetAllDerivedTypes(Tf.Type.FindByName("HdRendererPlugin"))}
    assert "HdUsdccNprRendererPlugin" in listed, f"HdUsdccNprRendererPlugin missing from {listed}"

    for schema in "LineStyle", "LineStyleBindingAPI", "LineSettingsAPI":
        assert Usd.SchemaRegistry.GetTypeFromSchemaTypeName(schema), f"OpenUSD did not find the schema {schema}"

    picture = os.path.join(tempfile.mkdtemp(), "check.png")
    stage = Usd.Stage.Open(scene)
    camera = next(UsdGeom.Camera(p) for p in stage.Traverse() if p.IsA(UsdGeom.Camera))
    recorder = UsdAppUtils.FrameRecorder("HdUsdccNprRendererPlugin", False)
    recorder.SetImageWidth(320)
    t0 = time.time()
    recorder.Record(stage, camera, Usd.TimeCode.Default(), picture)
    dt = time.time() - t0

    # The lines are black and the rest is transparent, so the alpha is what there is to see. Lines are as wide
    # as npr:referenceHeight makes them, 1.5 pixels of 1080 rows, so they cover the same part of a picture of
    # any size: about a hundredth of this scene.
    width, height, channels, rows = read_png(picture)
    assert channels == 4, f"The picture has {channels} channels, and no alpha"
    alpha = sum(sum(line[3::4]) for line in rows) / (width * height * 255.0)
    print(f"{os.path.basename(scene)} rendered {width}x{height} in {dt:.1f}s: mean alpha={alpha:.4f}")
    assert 0.002 <= alpha <= 0.05, f"Too few lines or too many: mean alpha={alpha:.4f}"


if __name__ == "__main__":
    main()
