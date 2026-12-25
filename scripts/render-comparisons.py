"""Render the README from the same saved geometry in two builds of Inkscape."""
import argparse
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from lxml import etree as ET

ROOT = Path(__file__).resolve().parents[1]
STOCK = Path("/usr/bin/inkscape")
LIVE = ROOT / "build/native/bin/inkscape"
OUTPUT = ROOT / "docs/images"
SVG = "{http://www.w3.org/2000/svg}"
INK = "{http://www.inkscape.org/namespaces/inkscape}"

# Document, source path, page bounds in document units, output name.
CASES = [
    ("PowerGradient", "alongVariable", (29, 529, 606, 248), "turns"),
    ("PowerGradient", "acrossOrdinary", (662, 256, 568, 224), "width"),
    ("PowerGradient", "edgeOrdinary", (1277, 256, 568, 224), "edge"),
    ("Closed", "alongOrdinary", (65, 155, 410, 354), "loop"),
    ("FigureEight", "centerVariable", (515, 542, 410, 354), "crossing"),
]


def isolate(document, path_id, bounds, stock):
    root = ET.parse(ROOT / "examples" / f"{document}.svg").getroot()
    path = root.find(f"{SVG}path[@id='{path_id}']")
    defs = root.find(SVG + "defs")
    for node in list(root):
        if node not in (defs, path):
            root.remove(node)
    refs = path.get(INK + "path-effect").split(";")
    for effect in defs.findall(INK + "path-effect"):
        key = "#" + effect.get("id")
        if key not in refs:
            defs.remove(effect)
        elif stock and effect.get("effect") == "powergradient":
            refs.remove(key)
            defs.remove(effect)
    if refs:
        path.set(INK + "path-effect", ";".join(refs))
    else:
        # A plain path already carries its full geometry in d.
        del path.attrib[INK + "path-effect"]
        del path.attrib[INK + "original-d"]
    root.set("viewBox", " ".join(map(str, bounds)))
    root.set("width", str(bounds[2]))
    root.set("height", str(bounds[3]))
    return ET.ElementTree(root)


def studio(env):
    """Isolate the original study paths and keep their gradients and widths intact."""
    folder = ROOT / "build/studio"
    gallery = OUTPUT / "studio"
    folder.mkdir(exist_ok=True)
    gallery.mkdir(exist_ok=True)

    def render(binary, src, name, width=1000):
        dst = gallery / (name + ".png")
        result = subprocess.run([binary, src, "-w", str(width), "--export-background=#101326",
                                 "--export-background-opacity=1", "-o", dst],
                                env=env, capture_output=True, text=True, check=True)
        if "Unknown LPE" in result.stderr or "CRITICAL" in result.stderr:
            raise RuntimeError(result.stderr)
        print(dst.relative_to(ROOT))

    render(LIVE, ROOT / "examples/Studio.svg", "gallery", 1560)
    for key in ("coil", "tube", "bevel", "prism", "signal", "petal", "knot"):
        for stock in (False, True):
            if stock and key == "bevel":  # identical fallback to tube
                continue
            tree = isolate("Studio", key, (0, 0, 500, 240), stock)
            root = tree.getroot()
            root.find(SVG + "path").attrib.pop("transform")
            defs = root.find(SVG + "defs")
            for node in list(defs):
                if not node.get("id", "").startswith(key) or (stock and node.get("id") in
                                                             (key+"Center", key+"Right")):
                    defs.remove(node)
            name = key + ("-stock" if stock else "")
            src = folder / (name + ".svg")
            tree.write(src, encoding="utf-8")
            render(STOCK if stock else LIVE, src, name)
            if key == "prism" and not stock:
                tree.find(".//*[@id='prismPaint']").set("smooth_shading", "false")
                plain = folder / "prism-linear.svg"
                tree.write(plain, encoding="utf-8")
                render(LIVE, plain, "prism-linear")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--studio", action="store_true", help="Render the Studio.svg README examples")
    args = parser.parse_args()
    OUTPUT.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=ROOT / "build") as temp:
        env = dict(os.environ, XDG_CACHE_HOME=str(ROOT / "build/cache"),
                   INKSCAPE_PROFILE_DIR=f"{temp}/profile")
        for key in ("DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS"):
            env.pop(key, None)
        if args.studio:
            return studio(env)
        for binary in (STOCK, LIVE):
            version = subprocess.check_output([binary, "--version"], env=env, text=True)
            if not version.startswith("Inkscape 1.4.4 "):
                raise RuntimeError(f"Expected 1.4.4 at {binary}, found {version}")
            for document, path_id, bounds, name in CASES:
                # The two width modes share the same geometry and stops.
                if name == "edge" and binary == STOCK:
                    continue
                tree = isolate(document, path_id, bounds, binary == STOCK)
                src = Path(temp) / "input.svg"
                tree.write(src, encoding="utf-8")
                suffix = "stock" if binary == STOCK else "live"
                dst = OUTPUT / f"{name}-{suffix}.png"
                result = subprocess.run(
                    [binary, src, "--export-area-page", "--export-background=#f8fafb",
                     "--export-background-opacity=1", f"--export-width={2*bounds[2]}",
                     "-o", dst], env=env, capture_output=True, text=True)
                if result.returncode or "Unknown LPE" in result.stderr:
                    raise RuntimeError(result.stderr)
                print(dst.relative_to(ROOT))
        for smooth in (False, True):
            tree = isolate("Parallel", "sample7", (50, 847, 450, 200), False)
            tree.find(".//*[@id='sample7Paint']").set("smooth_shading", str(smooth).lower())
            src = Path(temp) / "highlight.svg"
            tree.write(src, encoding="utf-8")
            dst = OUTPUT / ("tuft-smooth.png" if smooth else "tuft-linear.png")
            subprocess.run([LIVE, src, "-w", "900", "-o", dst], env=env, check=True)
        subprocess.run([LIVE, ROOT / "examples/Parallel.svg", "-o", OUTPUT / "parallel.png"],
                       env=env, check=True)


if __name__ == "__main__":
    main()
