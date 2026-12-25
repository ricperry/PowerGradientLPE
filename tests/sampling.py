"""Device-space live-paint checks. No external artwork or installed patch required."""
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

import numpy as np
from PIL import Image
from lxml import etree as ET

from verify import ROOT, NATIVE, INK, SVG, run

FIX = Path(__file__).parent / "fixtures" / "sampling"


def rgba(file):
    pixels = np.asarray(Image.open(file).convert("RGBA"), dtype=float)
    pixels[:, :, :3] *= pixels[:, :, 3:] / 255
    return pixels


def render(src, *args):
    png = src.with_suffix(".png")
    result = run(NATIVE, src, *args, "--actions=power-gradient-studio:find", "-o", png)
    assert "No Power Gradient fallbacks" in result, result
    return rgba(png)


def check(tmp, name):
    source = FIX / (name + ".svg")
    src = tmp / source.name
    src.write_bytes(source.read_bytes())
    live = render(src)
    h, w, _ = live.shape
    assert np.array_equal(live, render(src))
    # Shift the first PNG band and crop through the middle of the path.
    crop = render(src, f"--export-area=41:17:{w-33}:{h-13}")
    assert abs(crop-live[17:-13, 41:-33]).mean() < .05
    saved = tmp / (name + "-saved.svg")
    run(NATIVE, src, "-o", saved)
    tree = ET.parse(saved)
    assert not tree.findall(".//" + SVG + "image")
    assert len(tree.findall(".//" + INK + "path-effect")) == len(ET.parse(src).findall(".//" + INK + "path-effect"))
    assert abs(render(saved)-live).mean() < .1

    if name == "broad":
        assert np.all(live[10:150, 10:310, 3] == 255)
        assert abs(live[80, 160, :3] - (128, 162, 197)).max() < 4
        return

    # Error in premultiplied RGBA vs an independent export on an 8x grid.
    high = render(src, f"--export-width={8*w}")
    error = abs(live-high.reshape(h, 8, w, 8, 4).mean(axis=(1, 3)))
    if name == "taper":
        assert error.mean() < .3 and np.percentile(error, 99) < 6
    else:
        assert error[:70].mean() < .35                 # minimum gap
        assert error[70:120].mean() < .55              # transparent stops
        assert error[70:120, :, 3].max() < 5
        assert error[150:].mean() < .55                # transformed crossing
        assert np.all(live[137, 159] == (255, 17, 0, 255))
        assert np.all(live[137, 160] == (0, 51, 255, 255))

    # Original stroke/fill coverage must survive averaging even at thin tips.
    tree = ET.parse(src)
    for effect in tree.iter(INK + "path-effect"):
        if effect.get("effect") == "powergradient":
            effect.set("is_visible", "false")
    tree.write(src)
    plain = render(src)
    rows = np.ones(h, dtype=bool)
    if name == "strips":
        rows[70:120] = False  # intentionally variable alpha
    assert np.array_equal(plain[rows, :, 3], live[rows, :, 3])
    print(name, "mean premultiplied RGBA error", round(error.mean(), 3))


if __name__ == "__main__":
    with TemporaryDirectory() as folder:
        tmp = Path(folder)
        cairo = subprocess.check_output(["pkg-config", "--cflags", "--libs", "cairo"], text=True).split()
        subprocess.run(["g++", "-std=c++20", ROOT / "tests/sampling.cpp", *cairo, "-o", tmp / "sampling"], check=True)
        subprocess.run([tmp / "sampling"], check=True)
        for name in ("taper", "strips", "broad"):
            check(tmp, name)
