"""Render live examples, export grouped SVG and check it with two stock renderers."""
import os
from pathlib import Path
import re
import subprocess

import cairo
import gi
import numpy as np
from lxml import etree as ET
from PIL import Image

from examples import ROOT, SVG, INK, examples
from closed import closed

gi.require_version("Rsvg", "2.0")
from gi.repository import Rsvg

OUT = ROOT / "build"
NATIVE = OUT / "native/bin/inkscape"
STOCK = Path("/usr/bin/inkscape")


def run(binary, *args):
    env = dict(os.environ, INKSCAPE_PROFILE_DIR=str(OUT / "test-profile"),
               XDG_CACHE_HOME=str(OUT / "cache"))
    env.pop("DISPLAY", None)
    env.pop("WAYLAND_DISPLAY", None)
    proc = subprocess.run([binary, *args], env=env, text=True, capture_output=True, timeout=90)
    if proc.returncode or re.search("CRITICAL|Unknown LPE|error:|failed to load", proc.stderr, re.I):
        raise RuntimeError(f"{proc.args}: {proc.returncode}\n{proc.stderr[:1500]}")
    return proc.stdout


def render(binary, src, dst):
    run(binary, src, "-o", dst)
    return np.asarray(Image.open(dst).convert("RGB"), dtype=int)


def grouped(svg, ids, *, mesh=False):
    doc = ET.parse(svg)
    nodes = doc.findall(".//*[@id]")
    by_id = {n.get("id"): n for n in nodes}
    assert len(by_id) == len(nodes), "duplicate IDs"
    for key in ids:
        group = by_id[key]
        assert group.tag == SVG+"g", key
        if mesh:
            shape, = group.iter(SVG+"path")
            gradient, = group.iter(SVG+"meshgradient")
            attr = "fill" if key.endswith("Variable") else "stroke"
            assert shape.get(attr) == f"url(#{gradient.get('id')})", key
            assert gradient.get("gradientUnits") == "userSpaceOnUse"
            assert len(gradient) and len(gradient[0])
            assert all(len(row) == len(gradient[0]) for row in gradient)
            assert group.find(f".//{SVG}clipPath") is None
        else:
            assert group.find(f"./{SVG}g/{SVG}path") is not None, key
            assert group.find(f".//{SVG}linearGradient") is not None
            assert group.find(f".//{SVG}clipPath") is not None
    for node in doc.iter():
        if not isinstance(node.tag, str):
            continue
        assert node.tag not in (SVG+"image", INK+"path-effect")
        assert mesh or node.tag != SVG+"meshgradient"
        assert INK+"path-effect" not in node.attrib and INK+"original-d" not in node.attrib
        for attr, value in node.items():
            for ref in re.findall(r"url\(#([^)]+)\)", value):
                assert ref in by_id, ref
            if ET.QName(attr).localname == "href":
                assert value.startswith("#") and value[1:] in by_id


def check_pixels(name, image):
    def near(x, y, rgb, tolerance=25):
        actual = image[y, x]
        assert abs(actual - rgb).max() <= tolerance, (name, x, y, actual, rgb)

    if name == "FigureEight":
        for y in (332, 719):
            # The later diagonal carries the 75% stop neighborhood over the 25% pass.
            near(270, y, (65, 62, 211))
            near(720, y, (217, 254, 243))
            near(1170, y, (33, 176, 201))
            for x in (270, 720, 1170):
                center = image[y-36:y+36, x-36:x+36]
                assert not (center.min(axis=2) > 235).any(), "gap in crossing"
    elif name == "Closed":
        near(270, 332, (228, 235, 241), 2)  # ordinary fill
        near(720, 719, (248, 250, 251), 2)  # hollow PowerStroke
        near(260, 206, (2, 182, 185))
        near(280, 206, (255, 166, 25))
        near(396, 332, (251, 78, 92))
        near(846, 332, (221, 255, 243))
        assert abs(image[332, 868] - image[332, 824]).max() < 25
        assert image[332, 1318, 1] - image[332, 1272, 1] > 150
    else:
        near(90, 410, (255, 171, 22))
        near(570, 397, (0, 188, 183))
        # Three passes at the same x have different colors, even at a U-turn.
        near(265, 577, (253, 126, 55))
        near(265, 652, (159, 50, 198))
        near(265, 726, (47, 72, 210))
        assert image[577, 970, 0] - image[566, 970, 0] > 135
        assert image[571, 1450, 1] - image[584, 1450, 1] > 140


def flatten_mesh(svg, ids):
    actions = ";".join(f"select-clear;select-by-id:{key};power-gradient-flatten-mesh" for key in ids)
    mesh = svg.with_name(svg.stem + "-mesh.svg")
    run(NATIVE, svg, "--actions=" + actions, "--export-plain-svg", "-o", mesh)
    grouped(mesh, ids, mesh=True)
    return mesh


def verify(name, root):
    svg = OUT / f"{name}.svg"
    ET.ElementTree(root).write(svg, encoding="utf-8", pretty_print=True)
    live = render(NATIVE, svg, svg.with_suffix(".png"))
    check_pixels(name, live)
    saved = OUT / f"{name}-saved.svg"
    run(NATIVE, svg, "-o", saved)
    reopened = render(NATIVE, saved, saved.with_suffix(".png"))
    check_pixels(name, reopened)
    assert abs(reopened-live).mean() < 0.1
    ids = [n.get("id") for n in root.iter(SVG+"path") if INK+"path-effect" in n.attrib]
    mesh = flatten_mesh(svg, ids)
    resaved = OUT / f"{name}-mesh-resaved.svg"
    run(STOCK, mesh, "-o", resaved)
    assert len(ET.parse(resaved).findall(f".//{SVG}meshgradient")) == len(ids)
    for file in (mesh, resaved):
        image = render(STOCK, file, file.with_suffix(".png"))
        check_pixels(name, image)
        diff = abs(image-live).max(axis=2)
        print(file.name, "mean peak channel error", round(diff.mean(), 3), "pixels > 40", (diff>40).sum())
        assert diff.mean() < 0.8 and (diff > 40).mean() < 0.001
    actions = ";".join(f"select-clear;select-by-id:{key};power-gradient-flatten" for key in ids)
    flat = OUT / f"{name}-flat.svg"
    run(NATIVE, svg, "--actions=" + actions, "--export-plain-svg", "-o", flat)
    grouped(flat, ids)
    stock = render(STOCK, flat, flat.with_suffix(".png"))
    h, w = live.shape[:2]
    surface = cairo.ImageSurface(cairo.FORMAT_ARGB32, w, h)
    viewport = Rsvg.Rectangle()
    viewport.width, viewport.height = w, h
    Rsvg.Handle.new_from_file(str(flat)).render_document(cairo.Context(surface), viewport)
    independent = OUT / f"{name}-rsvg.png"
    surface.write_to_png(str(independent))
    other = np.asarray(Image.open(independent).convert("RGB"), dtype=int)
    print(name, len(ids), 'groups', flat.stat().st_size, 'bytes')
    for title, image in (("Inkscape", stock), ("librsvg", other)):
        check_pixels(name, image)
        diff = abs(image-live).max(axis=2)
        print(title, "mean peak channel error", round(diff.mean(), 3), "pixels > 40", (diff>40).sum())
        assert diff.mean() < 1.5 and (diff > 40).mean() < 0.007
    return live, stock, other


def uneven_stops():
    # A 400-unit stroke with its only interior node at 2.5% of total length.
    # A 13% stop must stay 52 units from the start, independent of the node.
    root = ET.Element(SVG+"svg", nsmap={None: SVG[1:-1], "inkscape": INK[1:-1]},
                      width="440", height="160")
    defs = ET.SubElement(root, SVG+"defs")
    ramp = ET.SubElement(defs, SVG+"linearGradient", id="ramp", gradientUnits="userSpaceOnUse",
                         x1="20", x2="420", y1="0", y2="0")
    for offset, color in [(0, "#ff0000"), (0.13, "#00ff00"), (1, "#0000ff")]:
        ET.SubElement(ramp, SVG+"stop", offset=str(offset), **{"stop-color": color})
    for y, reverse in [(40, "false"), (120, "true")]:
        ET.SubElement(defs, INK+"path-effect", effect="powergradient", id=f"pg{y}",
                      mapping="along", reverse=reverse, is_visible="true", lpeversion="1")
        d = f"M20,{y} H30 H420"
        path = ET.SubElement(root, SVG+"path", id=f"line{y}", d=d,
                             style="stroke:url(#ramp);stroke-width:42;fill:none")
        path.set(INK+"original-d", d)
        path.set(INK+"path-effect", f"#pg{y}")
    svg = OUT / "Uneven.svg"
    for x in (72, 184):
        ramp[1].set("offset", str((x-20)/400))
        ET.ElementTree(root).write(svg)
        image = render(NATIVE, svg, svg.with_suffix(".png"))
        for px, py in ((x, 40), (440-x, 120)):
            assert image[py, px, 1] > 246, (px, py, image[py, px])
        assert image[40, 21, 0] > 240 and image[120, 21, 2] > 240
        mesh = flatten_mesh(svg, ["line40", "line120"])
        exported = render(STOCK, mesh, mesh.with_suffix(".png"))
        assert abs(image - exported).mean() < 0.5
    print("Uneven node spacing, moved stop and reverse passed")

    # Exercise both sides of a coincident stop, reversal and alpha after export.
    ramp[1].set("offset", "0.5")
    jump = ET.Element(SVG+"stop", offset="0.5", **{"stop-color": "#ff00ff", "stop-opacity": "0.45"})
    ramp.insert(2, jump)
    for direction in ("along", "center", "across"):
        for effect in defs.iter(INK+"path-effect"):
            effect.set("mapping", direction)
        svg = OUT / f"Hard-{direction}.svg"
        ET.ElementTree(root).write(svg)
        mesh = flatten_mesh(svg, ["line40", "line120"])
        for binary, file in ((NATIVE, svg), (STOCK, mesh)):
            run(binary, file, "-o", file.with_suffix(".png"))
        def rgba(file):
            return np.asarray(Image.open(file.with_suffix(".png")).convert("RGBA"), dtype=int)
        delta = abs(rgba(svg) - rgba(mesh))
        assert delta.mean() < 1, (direction, delta.mean())
    print("Mesh hard stops and alpha passed")


if __name__ == "__main__":
    for binary in (STOCK, NATIVE):
        version = run(binary, "--version").strip()
        print(binary, version)
        assert "1.4.4" in version
    uneven_stops()
    verify("FigureEight", closed(True))
    verify("Closed", closed())
    verify("PowerGradient", examples())
