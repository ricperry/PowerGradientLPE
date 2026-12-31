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
from parallel import add_ramp, parallel, tuft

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


def grouped(svg, ids, *, mesh=False, variable=()):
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
            attr = "fill" if key.endswith("Variable") or key in variable else "stroke"
            assert shape.get(attr) == f"url(#{gradient.get('id')})", key
            assert gradient.get("gradientUnits") == "userSpaceOnUse"
            assert len(gradient) and len(gradient[0])
            assert all(len(row) == len(gradient[0]) for row in gradient)
            assert group.find(f".//{SVG}clipPath") is None
        else:
            layer = group.find(f"./{SVG}g[@clip-path]")
            assert layer is not None and layer.get("shape-rendering") != "crispEdges", key
            # Translucent tiles use crisp internal edges inside an antialiased clip.
            tiles = layer.find(f"./{SVG}g")
            if tiles is None:
                tiles = layer
            else:
                assert tiles.get("shape-rendering") == "crispEdges", key
            assert tiles.find(SVG+"path") is not None, key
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
    elif name == "Parallel":
        # Same geometry, different center and right edge shading.
        near(250, 645, (173, 100, 67))
        near(730, 645, (252, 187, 100))
        near(730, 675, (149, 73, 63))
        near(1210, 675, (254, 188, 95))
        near(1224, 934, (224, 103, 32))
    else:
        near(90, 410, (255, 171, 22))
        near(570, 397, (0, 188, 183))
        # Three passes at the same x have different colors, even at a U-turn.
        near(265, 577, (253, 126, 55))
        near(265, 652, (159, 50, 198))
        near(265, 726, (47, 72, 210))
        assert image[577, 970, 0] - image[566, 970, 0] > 135
        assert image[571, 1450, 1] - image[584, 1450, 1] > 140


PRESETS = {"compact": "-compact", "balanced": "", "maximum": "-maximum"}


def flatten_mesh(svg, ids, variable=(), quality="balanced"):
    suffix = PRESETS[quality]
    actions = ";".join(f"select-clear;select-by-id:{key};power-gradient-flatten-mesh{suffix}" for key in ids)
    mesh = svg.with_name(svg.stem + "-mesh" + suffix + ".svg")
    run(NATIVE, svg, "--actions=" + actions, "--export-plain-svg", "-o", mesh)
    grouped(mesh, ids, mesh=True, variable=variable)
    return mesh


def powerstroke_opacity():
    """A PowerStroke's painted outline and its inactive stroke can have different alpha."""
    root = ET.Element(SVG+"svg", nsmap={None: SVG[1:-1], "inkscape": INK[1:-1]},
                      width="400", height="160")
    path = tuft(ET.SubElement(root, SVG+"defs"), root, "probe", "along",
                d="M40,80 H360", width=".2,24 | .5,24 | .8,24")
    path.set("style", path.get("style") + ";fill-opacity:0.6;stroke-opacity:0.13;opacity:0.5")
    source = OUT / "powerstroke-opacity.svg"
    ET.ElementTree(root).write(source)
    mesh = flatten_mesh(source, ["probe"], {"probe"})
    for binary, svg in ((NATIVE, source), (STOCK, mesh)):
        png = svg.with_suffix(".png")
        run(binary, svg, "-o", png)
        with Image.open(png) as image:
            alpha = image.convert("RGBA").getpixel((200, 80))[3]
            assert abs(alpha - 255 * .6 * .5) <= 1, (svg, alpha)

    restored = OUT / "powerstroke-restored.svg"
    run(NATIVE, source, "--actions=select-by-id:probe;remove-path-effect", "-o", restored)
    line = ET.parse(restored).find(".//*[@id='probe']")
    assert INK+"path-effect" not in line.attrib
    style = dict(pair.split(":", 1) for pair in line.get("style").split(";") if pair)
    assert style["stroke"] == "url(#probeLeft)", style
    assert abs(float(style["stroke-opacity"]) - .6) < 1e-6, style
    assert abs(float(style["opacity"]) - .5) < 1e-6, style
    print("PowerStroke paint and object opacity preserved through mesh export and effect removal")


def mesh_quality():
    """Compare the very same copper PowerStroke, including the transparent tips."""
    folder = OUT / "mesh-quality"
    folder.mkdir(exist_ok=True)
    root = ET.parse(ROOT / "examples/Parallel.svg").getroot()
    root.attrib.clear()
    root.attrib.update(dict(width="500", height="240", viewBox="0 0 500 240"))
    for node in list(root):
        if node.tag == SVG+"defs":
            for resource in list(node):
                if not resource.get("id", "").startswith("sample7"):
                    node.remove(resource)
        elif node.get("id") == "sample7":
            node.set("transform", "translate(25,20)")
        else:
            root.remove(node)
    source = folder / "copper.svg"
    ET.ElementTree(root).write(source, encoding="utf-8")

    def pixels(binary, svg):
        png = svg.with_suffix(".png")
        run(binary, svg, "--export-width=2000", "-o", png)
        with Image.open(png) as image:
            rgba = np.array(image.convert("RGBA"), dtype=np.float32)
        alpha = rgba[:, :, 3]
        return (rgba[:, :, :3]-255) * (alpha[:, :, None]/255) + 255, alpha

    live, alpha = pixels(NATIVE, source)
    results = {}
    for quality, limit in zip(PRESETS, (3., 1.5, .6)):
        svg = flatten_mesh(source, ["sample7"], {"sample7"}, quality)
        rows = ET.parse(svg).findall(f".//{SVG}meshrow")
        m, n = len(rows), len(rows[0])
        assert all(len(row) == n for row in rows)
        saved = folder / f"{quality}-resaved.svg"
        run(STOCK, svg, "-o", saved)
        for file in (svg, saved):
            assert len(ET.parse(file).findall(f".//{SVG}meshpatch")) == m*n
            image, coverage = pixels(STOCK, file)
            assert coverage[alpha == 255].min() >= 250, file
            delta = np.abs(image-live)
            error = float(delta[alpha > 0].mean())
            assert error < limit, (file, error)
            if file == svg:
                results[quality] = (svg, m, n, error)
                print(quality, f"{m} × {n} patches,", (m+1)*(n+1), "corners,",
                      (3*m+1)*(3*n+1), "handles, mean RGB difference", round(error, 3))
    compact, balanced, maximum = [m*n for _, m, n, _ in results.values()]
    assert compact < balanced < maximum/2 and maximum == 640
    return results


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
    variable = {n.get("id") for n in root.iter(SVG+"path") if ";" in n.get(INK+"path-effect", "")}
    mesh = flatten_mesh(svg, ids, variable)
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


def parallel_gradients():
    live, _, _ = verify("Parallel", parallel())
    example = render(NATIVE, ROOT/"examples/Parallel.svg", OUT/"Parallel-example.png")
    assert abs(live-example).mean() < .1
    for closed_name, crossing in (("Loop", False), ("Crossing", True)):
        sheet = closed(crossing)
        for pg in sheet.findall(f".//{INK}path-effect[@effect='powergradient']"):
            pg.set("mapping", "parallel")
            pg.set("powergradient-right", "#acrossRamp")
            pg.set("powergradient-center", "#loopRamp")
            pg.set("use_center", "true")
        file = OUT/f"Parallel-{closed_name}.svg"
        ET.ElementTree(sheet).write(file)
        image = render(NATIVE, file, file.with_suffix(".png"))
        ids = [n.get("id") for n in sheet.iter(SVG+"path") if INK+"path-effect" in n.attrib]
        mesh = flatten_mesh(file, ids)
        exported = render(STOCK, mesh, mesh.with_suffix(".png"))
        assert abs(image-exported).mean() < .8, closed_name

    saved = ET.parse(OUT/"Parallel-saved.svg")
    for suffix, count in (("Left", 3), ("Center", 7), ("Right", 2)):
        gradient = saved.find(f".//*[@id='sample5{suffix}']")
        assert len(gradient.findall(SVG+"stop")) == count
    # A horizontal stroke gives known longitudinal and transverse samples.
    root = ET.Element(SVG+"svg", nsmap={None: SVG[1:-1], "inkscape": INK[1:-1]},
                      width="600", height="300")
    defs = ET.SubElement(root, SVG+"defs")
    add_ramp(defs, "left", [(0, "#ff0000"), (.25, "#ffff00"), (1, "#00ff00")])
    add_ramp(defs, "middle", [(0, "#ffffff"), (.55, "#00ffff"), (.55, "#ff00ff"), (1, "#000000")])
    add_ramp(defs, "right", [(0, "#0000ff"), (1, "#000000")])
    add_ramp(defs, "unused", [(0, "#123456"), (1, "#ffffff")])
    pg = ET.SubElement(defs, INK+"path-effect", id="pg", effect="powergradient", mapping="parallel",
                       is_visible="true", lpeversion="1", use_center="true")
    pg.set("powergradient-center", "#middle")
    pg.set("powergradient-right", "#right")
    path = ET.SubElement(root, SVG+"path", id="line", style="stroke:url(#left);stroke-width:120;fill:none")
    path.set(INK+"path-effect", "#pg")
    path.set(INK+"original-d", "M50,150 H60 H550")
    path.set("d", path.get(INK+"original-d"))
    svg = OUT/"Lanes.svg"

    def draw():
        ET.ElementTree(root).write(svg)
        return render(NATIVE, svg, svg.with_suffix(".png"))

    def near(pixel, expected):
        assert abs(pixel-expected).max() <= 12, (pixel, expected)

    def check(image):
        near(image[91, 175], (255, 255, 0))
        near(image[208, 175], (0, 0, 191))
        near(image[150, 321], (0, 255, 255))
        near(image[150, 329], (255, 0, 255))

    live = draw()
    check(live)
    mesh = flatten_mesh(svg, ["line"])
    check(render(STOCK, mesh, mesh.with_suffix(".png")))
    portable = OUT/"Lanes-flat.svg"
    run(NATIVE, svg, "--actions=select-by-id:line;power-gradient-flatten", "--export-plain-svg", "-o", portable)
    check(render(STOCK, portable, portable.with_suffix(".png")))
    pg.set("smooth_shading", "true")
    softened = draw()
    check(softened)
    smooth_mesh = flatten_mesh(svg, ["line"])
    check(render(STOCK, smooth_mesh, smooth_mesh.with_suffix(".png")))
    # Rounding the center ridge reduces the change immediately next to it.
    def contrast(pixels):
        return abs(pixels[150, 310]-pixels[156, 310]).sum()
    assert contrast(softened) < contrast(live) * .65, (contrast(softened), contrast(live))
    middle = defs.find(f"{SVG}linearGradient[@id='middle']")
    middle[2].set("style", "stop-color:#ff00ff;stop-opacity:.35")
    draw()
    meshes = [flatten_mesh(svg, ["line"], quality=q) for q in PRESETS]
    for mesh in meshes:
        render(STOCK, mesh, mesh.with_suffix(".png"))
    for file in (svg, *meshes):
        with Image.open(file.with_suffix(".png")) as image:
            alpha = image.convert("RGBA").getchannel("A")
            assert alpha.getpixel((321, 150)) >= 250
            assert 86 <= alpha.getpixel((329, 150)) <= 100
    middle[2].set("style", "stop-color:#ff00ff;stop-opacity:1")
    pg.set("smooth_shading", "false")
    for key, color in (("left", (255, 255, 0)), ("right", (0, 0, 191))):
        pg.set("edge_source", key)
        image = draw()
        for y in (91, 208):
            near(image[y, 175], color)
        near(image[150, 321], (0, 255, 255))
    pg.set("use_center", "false")
    two = draw()
    near(two[150, 175], (128, 128, 96))
    pg.set("use_center", "true")
    pg.set("edge_source", "independent")
    pg.set("reverse", "true")
    check(draw()[:, ::-1])
    pg.set("reverse", "false")
    for attr in ("d", INK+"original-d"):
        path.set(attr, "M550,150 H60 H50")
    check(draw()[::-1, ::-1])
    pg.set("mapping", "along")
    pg.set("use_center", "false")
    pg.set("is_visible", "false")
    fallback = draw()
    near(fallback[150, 175], fallback[100, 175])
    clean = OUT/"Lanes-clean.svg"
    run(NATIVE, svg, "--vacuum-defs", "-o", clean)
    ids = {n.get("id") for n in ET.parse(clean).iter(SVG+"linearGradient")}
    assert {"left", "middle", "right"} <= ids and "unused" not in ids, ids
    print("Parallel gradients, hard stops, edge sharing, path reversal and cleanup passed")


if __name__ == "__main__":
    for binary in (STOCK, NATIVE):
        version = run(binary, "--version").strip()
        print(binary, version)
        assert "1.4.4" in version
    print(run("python3", ROOT/"tests/taper.py", "--inkscape", NATIVE))
    print(run("python3", ROOT/"tests/petal.py", "--inkscape", NATIVE))
    print(run("python3", ROOT/"tests/glint.py", "--inkscape", NATIVE))
    print(run("python3", ROOT/"tests/materials.py"))
    print(run("python3", ROOT/"tests/compound.py"))
    print(run("python3", ROOT/"tests/strips.py"))
    print(run("python3", ROOT/"tests/positions.py"))
    print(run("python3", ROOT/"tests/sampling.py"))
    uneven_stops()
    powerstroke_opacity()
    mesh_quality()
    parallel_gradients()
    verify("FigureEight", closed(True))
    verify("Closed", closed())
    verify("PowerGradient", examples())
