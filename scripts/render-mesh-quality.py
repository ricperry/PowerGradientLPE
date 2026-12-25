"""Render an editable mesh comparison with actual patch boundaries and magnified RGB errors."""
import argparse
from io import BytesIO
from pathlib import Path
import sys

import cairo
import numpy as np
from lxml import etree as ET
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from verify import flatten_mesh, mesh_quality, run, NATIVE, PRESETS, STOCK, SVG

INK = "#2c2230"
MUTED = "#665766"
PANEL = "#f7f4f0"
WIDTH = 500


def wireframe(svg, translation):
    """Walk the relative Coons patch sides written by writeMesh, once per side."""
    mesh = ET.parse(svg).find(f".//{SVG}meshgradient")
    surface = cairo.ImageSurface(cairo.FORMAT_ARGB32, 2000, 960)
    ctx = cairo.Context(surface)
    ctx.scale(4, 4)
    ctx.translate(*translation)
    ctx.set_source_rgb(.25, .16, .24)
    ctx.set_line_width(.75)
    top = [(float(mesh.get("x")), float(mesh.get("y")))]

    def edge(start, stop):
        cmd, *args = stop.get("path").replace(",", " ").split()
        ctx.move_to(*start)
        {"l": ctx.rel_line_to, "c": ctx.rel_curve_to}[cmd](*map(float, args))
        return ctx.get_current_point()

    for i, row in enumerate(mesh):
        bottom = []
        for j, patch in enumerate(row):
            paths = iter(patch)
            if not i:
                top.append(edge(top[j], next(paths)))
            right = edge(top[j+1], next(paths))
            left = edge(right, next(paths))
            if not j:
                edge(left, next(paths))
                bottom.append(left)
            bottom.append(right)
        top = bottom
    ctx.stroke()
    buf = BytesIO()
    surface.write_to_png(buf)
    return Image.open(buf).convert("RGBA")


def studio_meshes(source):
    """Measure the isolated Studio PowerStroke at the same resolution as the wireframe."""
    def render(binary, svg):
        png = svg.with_suffix(".png")
        run(binary, svg, "--export-width=2000", "-o", png)
        with Image.open(png) as image:
            rgba = np.asarray(image.convert("RGBA"), dtype=np.float32)
        return (rgba[:, :, :3] - 255) * (rgba[:, :, 3:] / 255) + 255, rgba[:, :, 3]

    live, alpha = render(NATIVE, source)
    results = {}
    for name in PRESETS:
        svg = flatten_mesh(source, ["prism"], {"prism"}, name)
        rows = ET.parse(svg).findall(f".//{SVG}meshrow")
        m, n = len(rows), len(rows[0])
        assert all(len(row) == n for row in rows)
        image, _ = render(STOCK, svg)
        error = np.abs(image-live)[alpha > 0].mean()
        print(name, f"{m} × {n} patches,", (m+1)*(n+1), "corners,",
              (3*m+1)*(3*n+1), "handles, mean channel difference", round(float(error), 3))
        results[name] = svg, m, n, error
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--studio", action="store_true", help="Use the ribbon from render-comparisons.py --studio")
    studio = parser.parse_args().studio
    if studio:
        source = ROOT / "build/studio/prism.svg"
        results = studio_meshes(source)
        dst = ROOT / "docs/images/studio/mesh-quality.png"
    else:
        source = ROOT / "build/mesh-quality/copper.svg"
        results = mesh_quality()
        dst = ROOT / "docs/images/mesh-quality.png"
    sheet = Image.new("RGB", (1596, 990), PANEL)
    draw = ImageDraw.Draw(sheet)

    def label(x, y, text, size=20, bold=False, fill=INK):
        face = "DejaVuSans-Bold.ttf" if bold else "DejaVuSans.ttf"
        draw.text((x, y), text, font=ImageFont.truetype(face, size), fill=fill)

    label(36, 22, "Ribbon" if studio else "Copper tuft", 38, True)
    label(304, 34, "Power Gradient   /   Editable mesh presets   /   Inkscape 1.4.4", 23, fill=MUTED)
    label(36, 432, "Mesh boundaries", 23, True)
    label(36, 712, "Difference from the live stroke", 23, True)
    label(494, 715, "Bright areas show larger changes. Absolute RGB differences amplified 20×.", 19, fill=MUTED)

    def on_white(file):
        image = Image.open(file).convert("RGBA")
        white = Image.new("RGB", image.size, "white")
        white.paste(image, mask=image.getchannel("A"))
        return white

    live = np.asarray(on_white(source.with_suffix(".png")), dtype=np.int16)
    for index, (name, (svg, m, n, error)) in enumerate(results.items()):
        x = 36 + 512*index
        title = ("Compact", "Balanced", "Maximum fidelity")[index]
        label(x, 99, title, 27, True)
        if name == "balanced":
            draw.rounded_rectangle((x+158, 99, x+260, 131), radius=7, fill="#713525")
            label(x+169, 104, "DEFAULT", 16, True, "white")
        label(x, 140, f"{(m+1)*(n+1):,} color points    ·    {(3*m+1)*(3*n+1):,} handles", 21, fill=MUTED)
        rendered = on_white(svg.with_suffix(".png"))
        overlay = Image.blend(rendered, Image.new("RGB", rendered.size, "white"), .69)
        lines = wireframe(svg, (0, 0) if studio else (25, 20))
        overlay.paste(lines, mask=lines.getchannel("A"))
        diff = np.minimum(np.abs(np.asarray(rendered)-live)*20, 255)
        for y, image in [(181, rendered), (474, overlay), (757, Image.fromarray(diff.astype("uint8")))]:
            top = 48 if studio else 32
            crop = image.crop((0, top, 2000, top+800))
            sheet.paste(crop.resize((WIDTH, 200), Image.Resampling.LANCZOS), (x, y))
        label(x, 385, f"Mean channel difference   {error:.2f} / 255", 18, fill=MUTED)
        label(x, 676, f"{m} × {n}  =  {m*n} patches", 18, fill=MUTED)
    sheet.save(dst)


if __name__ == "__main__":
    main()
