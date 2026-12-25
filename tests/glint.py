"""Precision, geometry and pixel checks. Use --gui only on an isolated display."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from lxml import etree as ET
import numpy as np
from PIL import Image

FIX = Path(__file__).resolve().parent/"fixtures/glint"
INK = "{http://www.inkscape.org/namespaces/inkscape}"
KEY = "ripples-sun-glitter-glint-3"


def test(binary, tmp, gui):
    env = os.environ.copy()
    for name in ("INKSCAPE_PROFILE_DIR", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME"):
        env[name] = str(tmp/name)
    if not gui:
        for name in ("DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS"):
            env.pop(name, None)
    exe = [binary] + (["--with-gui", "--batch-process", "--app-id-tag=GlintCheck"] if gui else [])

    def run(src, dest, *args, valid=True):
        proc = subprocess.run([*exe, src, "--actions=power-gradient-studio:find", *args, "-o", dest],
                              capture_output=True, text=True, env=env, timeout=60, check=True)
        if valid:
            assert "No Power Gradient fallbacks." in proc.stdout and "fallback:" not in proc.stderr, proc
        else:
            assert "Cannot match PowerStroke edges" in proc.stdout and "fallback:" in proc.stderr, proc
        assert dest.exists(), proc

    def render(src, valid=True):
        png = tmp/(src.stem+".png")
        run(src, png, "-w", "800", "-b", "#151025", "--export-background-opacity=1", valid=valid)
        return np.array(Image.open(png).convert("RGB"), dtype=int)

    good = render(FIX/"Glint-13.svg")

    def check(src):
        actual = render(src)
        # At 800 pixels the tip displacement is 0.0102 px. Allow a level
        # of mean error inside the mark and isolated antialias differences.
        roi = np.s_[70:86, 250:550]
        error = abs(actual[roi]-good[roi]).mean()
        assert error < 1, (src, error)
        # The near-white central vein has blue around 199, flanked by
        # two orange shoulders near 50. Ordinary longitudinal paint is flat.
        blue = actual[:, 399:402, 2].mean(axis=1)
        assert blue[79:82].max() > 170 and max(blue[74], blue[85]) < 90, (src, blue[70:87])
        print(src.name, "central mean RGB error", round(error, 4))

    check(FIX/"Glint-13.svg")
    check(FIX/"Glint-8.svg")
    src = FIX/"Glint.svg"
    for i in range(3):
        dst = tmp/f"cycle-{i}.svg"
        run(src, dst)
        assert ET.parse(dst).find(f".//*[@id='{KEY}']").get("d")
        check(dst)
        src = dst

    def variant(name, mutate, *, regenerate=False, valid=True):
        tree = ET.parse(FIX/("Glint.svg" if regenerate else "Glint-8.svg"))
        path = tree.find(f".//*[@id='{KEY}']")
        mutate(path, tree.find(".//*[@effect='powerstroke']"))
        file = tmp/(name+".svg")
        tree.write(file)
        if regenerate:
            saved = tmp/(name+"-saved.svg")
            run(file, saved)
            file = saved
        actual = render(file, valid)
        if valid:
            # Check for a real, narrow pale vein on the transformed mark.
            assert ((actual[:, :, 2] > 165) & (actual[:, :, 1] > 205)).sum() > 50, name

    for i, transform in enumerate(("translate(1160 0) scale(-1 1)", "rotate(5 580 1218)",
                                   "translate(145 -609) scale(.75 1.5)")):
        variant("transform"+str(i), lambda p, w: p.set("transform", transform))

    def reverse(path, width):
        path.set(INK+"original-d", "M735 1220 C639 1226 541 1208 445 1217")
        width.set("offset_points", ".18,2.16 | .49,4 | .81,2.56")

    variant("reverse", reverse, regenerate=True)
    for i, widths in enumerate((".19,1.9 | .51,3 | .82,1.7", ".2,3 | .55,5 | .8,2.25")):
        variant("thin"+str(i), lambda p, w: w.set("offset_points", widths), regenerate=True)
    variant("butt", lambda p, w: w.set("end_linecap_type", "butt"), valid=False)
    variant("short", lambda p, w: p.set("d", "M445 1217 L580 1225 L730 1220 L580 1210 Z"), valid=False)
    # Extra crossings at a displaced tip cannot qualify for extended recovery.
    prefix = "M445 1217 L580 1226 L735 1219.9958 "
    for n in (1, 35):
        variant(f"crossings-{n}", lambda p, w: p.set("d", prefix +
                "L734.9 1219.99 L735.1 1219.99 "*n + "L580 1210 Z"), valid=False)
    print("Fast GUI" if gui else "Headless Quality", "Glint checks passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--inkscape", type=Path, default=FIX.parents[2]/"build/native/bin/inkscape")
    parser.add_argument("--gui", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as folder:
        test(args.inkscape.resolve(), Path(folder), args.gui)
