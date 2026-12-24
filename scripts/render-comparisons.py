"""Render the README from the same saved geometry in two builds of Inkscape."""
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


def main():
    OUTPUT.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=ROOT / "build") as temp:
        env = dict(os.environ, XDG_CACHE_HOME=str(ROOT / "build/cache"),
                   INKSCAPE_PROFILE_DIR=f"{temp}/profile")
        for key in ("DISPLAY", "WAYLAND_DISPLAY"):
            env.pop(key, None)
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


if __name__ == "__main__":
    main()
