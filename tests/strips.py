"""Native Power Gradient station, palette and fallback regressions."""
from pathlib import Path
import os
import subprocess
import numpy as np
from PIL import Image
from lxml import etree as ET

from verify import ROOT, STOCK, NATIVE, SVG, INK, run, flatten_mesh, grouped
from parallel import tuft, add_ramp

OUT = ROOT/"build"/"strips"
OUT.mkdir(exist_ok=True)
FIX = Path(__file__).parent/"fixtures"/"taper"
KEY = "swash"
MOVE = "0 0.15 0.25 0.58 0.5 0.26 0.5 0.64 1 0.49 0.75 0.84"
METAL = "0 0.23 0.29 0.81 0.43 0.31 0.37 0.74 1 0.19 0.25 0.60"
LINK = "powergradient-preset"


def get(root, key):
    node = root.find(f".//*[@id='{key}']")
    assert node is not None, key
    return node


def draw(file, binary=NATIVE, width=900):
    png = file.with_suffix(".png")
    run(binary, file, f"--export-width={width}", "-o", png)
    im = Image.open(png).convert("RGBA")
    return np.array(Image.alpha_composite(Image.new("RGBA", im.size, "white"), im), dtype=int)


def compare(file, ids, variable):
    live = draw(file)
    mesh = flatten_mesh(file, ids, variable)
    plain = file.with_name(file.stem+"-flat.svg")
    actions = ";".join(f"select-clear;select-by-id:{key};power-gradient-flatten" for key in ids)
    run(NATIVE, file, "--actions="+actions, "--export-plain-svg", "-o", plain)
    grouped(plain, ids)
    for conversion in (mesh, plain):
        error = abs(live - draw(conversion, STOCK)).max(axis=2)
        print(conversion.name, "mean max RGB error", round(error.mean(), 3), "over 40", (error > 40).sum())
        assert error.mean() < 4 and (error > 40).mean() < .025


def tapers():
    file = OUT/"taper.svg"
    run(NATIVE, FIX/"taper.svg", "-o", file)
    assert abs(draw(copy_fixture())-draw(file)).mean() < 1
    compare(file, [KEY], [KEY])
    variants = [(None, ".2,21 | .52,33 | .8,20"),
                ("M30 138 C142 -25 270 165 450 65", None),
                ("M30 138 C141 -26 270 165 450 65", None),
                (None, ".18,26 | .44,35.75 | .81,24")]
    for i, (curve, width) in enumerate(variants):
        tree = ET.parse(FIX/"taper.svg")
        path = get(tree, KEY)
        original = path.attrib.pop("d")
        if curve:
            path.set(INK+"original-d", curve)
        if width:
            get(tree, KEY+"Profile").set("offset_points", width)
        src, dst = OUT/f"edit{i}.svg", OUT/f"reopen{i}.svg"
        tree.write(src)
        run(NATIVE, src, "-o", dst)
        saved = ET.parse(dst)
        assert get(saved, KEY).get("d") and get(saved, KEY).get("d") != original
        before = draw(dst)
        get(saved, KEY+"Center")[2].set("style", "stop-color:#00ff00;stop-opacity:1")
        saved.write(src)
        assert (abs(before-draw(src)).max(axis=2) > 20).sum() > 2000
    print("Spine, width, single-stop and taper round trip passed")


def copy_fixture():
    path = OUT/"input.svg"
    path.write_bytes((FIX/"taper.svg").read_bytes())
    return path


def ribbon():
    root = ET.Element(SVG+"svg", nsmap={None: SVG[1:-1], "inkscape": INK[1:-1]},
                      width="900", height="396", viewBox="0 0 900 396")
    defs = ET.SubElement(root, SVG+"defs")
    ET.SubElement(root, SVG+"rect", width="900", height="396", fill="#111827")
    for i, key in enumerate(("steel", "feather", "gold", "taper")):
        color = i >= 2
        left = [(0, "#511c14"), (.64, "#ffbc50"), (1, "#9d4616")] if color else [
            (0, "#142342"), (.44, "#70adcb"), (1, "#1b3861")]
        right = [(0, "#cb6539" if color else "#6889a2", .65), (1, "#ffdf91" if color else "#bbe1ff")]
        mid = [(0, "#ffbf66" if color else "#6e9fc1"), (.26, "#fffde9"),
               (.53, "#ffffff"), (.78, "#ffcf73" if color else "#68b6dc"), (1, "#fff9e4", .85)]
        width = ".18,26 | .44,46 | .81,24" if i%2 else None
        tuft(defs, root, key, "parallel", d="M40,128 C166,-88 232,278 412,54",
             width=width, left=left, right=right, center=mid, smooth=True,
             transform=f"translate({450*(i%2)},{198*(i//2)})")
        pg = get(root, key+"Paint")
        pg.set("strip_positions", METAL if color else MOVE)
        if color:
            for side, stops in [("left", [(0, "#511d19"), (.3, "#c86a24"), (1, "#692512")]),
                                ("right", [(0, "#381229"), (.68, "#7e2e16", .93), (1, "#502028")])]:
                add_ramp(defs, key+side, stops)
                pg.set("powergradient-inner-"+side, "#"+key+side)
    src = OUT/"ribbons-source.svg"
    root.getroottree().write(src, pretty_print=True)
    file = OUT/"Ribbons.svg"
    run(NATIVE, src, "-o", file)
    return file


def operate(file, name, *commands):
    dst = OUT/(name+".svg")
    actions = ";".join("select-clear;select-by-id:"+s[1:] if s.startswith("@") else
                       "power-gradient-studio:"+s for s in commands)
    result = run(NATIVE, file, "--actions="+actions, "-o", dst)
    assert "Choose a" not in result and "No eligible" not in result, result
    return dst


def palette(file):
    linked = operate(file, "linked", "@gold", "save Amber", "@feather,steel,taper", "linked Amber",
                     "@gold", "independent Amber")
    before = draw(linked)
    free = operate(linked, "free", "@steel", "detach")
    assert abs(before-draw(free)).max() <= 1
    changed = operate(free, "moved", "@feather", "positions "+MOVE)
    delta = abs(draw(changed)-before)
    for i in range(4):
        y, x = 198*(i//2), 450*(i%2)
        assert (delta[y:y+198, x:x+450].max() > 50) == (i in (1,3)), i
    clean = OUT/"clean.svg"
    run(NATIVE, changed, "--vacuum-defs", "-o", clean)
    tree = ET.parse(clean)
    old = ET.parse(file)
    for key in ("feather", "steel", "gold", "taper"):
        path = get(tree, key)
        for attr in (INK+"original-d", "transform", "d"):
            assert path.get(attr).replace(" ", "") == get(old, key).get(attr).replace(" ", ""), (key, attr)
        pg = get(tree, path.get(INK+"path-effect").split("#")[-1])
        assert bool(pg.get(LINK)) == (key in ("feather", "taper"))
        for field in ("center", "right", "inner-left", "inner-right"):
            ref = pg.get("powergradient-"+field)
            assert len(get(tree, ref[1:])) >= 2
            if pg.get(LINK):
                assert get(tree, pg.get(LINK)[1:]).get("powergradient-"+field) == ref
        assert pg.get("strip_positions") == (MOVE if pg.get(LINK) else METAL)
    assert abs(draw(clean)-draw(changed)).max() <= 1
    compare(clean, ["steel", "feather", "gold", "taper"], ["feather", "taper"])


def diagnostics(file):
    tree = ET.parse(file)
    pg = get(tree, "steelPaint")
    path = get(tree, "steel")
    original = path.get("style")
    path.set("style", original.replace("url(#steelLeft)", "red"))
    for stage in ("broken", "hidden", "fixed"):
        pg.set("is_visible", "false" if stage == "hidden" else "true")
        if stage == "fixed":
            path.set("style", original)
        src = OUT/(stage+".svg")
        tree.write(src)
        env = dict(os.environ, INKSCAPE_PROFILE_DIR=str(OUT/"profile"), XDG_CACHE_HOME=str(OUT/"cache"))
        for key in ("DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS"):
            env.pop(key, None)
        result = subprocess.run([NATIVE, src, "--actions=power-gradient-studio:find;power-gradient-studio:find",
                                 "-o", src.with_suffix(".png")], check=True, capture_output=True,
                                text=True, env=env, timeout=90)
        assert result.stderr.count("Power Gradient [steel] fallback") == (stage == "broken"), result.stderr
        assert result.stdout.count("1 selected") == 2*(stage == "broken"), result.stdout
    print("Fallback scan, deduplication and hidden effects passed")


def positions():
    # Use a known cross section to locate the highlight, independent of
    # the SVG fallback's gradient axis and the longitudinal color stops.
    tree = ET.parse(OUT/"Ribbons.svg")
    for path in list(tree.iter(SVG+"path")):
        if path.get("id") != "steel":
            path.getparent().remove(path)
    path = get(tree, "steel")
    pg = get(tree, "steelPaint")
    pg.set("smooth_shading", "false")
    for attr in ("d", INK+"original-d"):
        path.set(attr, "M50 150 H850")
    path.set("style", "fill:none;stroke:url(#steelLeft);stroke-width:100")
    for key in ("steelLeft", "steelCenter", "steelRight"):
        for stop in get(tree, key):
            stop.set("style", "stop-color:" + ("white" if key == "steelCenter" else "black"))
    src = OUT/"travel.svg"
    tree.write(src)
    pixels = draw(src)
    ridge = pixels[100:200, 51:849, 0].argmax(axis=0)
    assert abs(ridge - np.linspace(25, 75, len(ridge))).max() < 3
    assert abs(np.diff(ridge)).max() <= 3
    for attr in ("d", INK+"original-d"):
        path.set(attr, "M850 150 H50")
    tree.write(src)
    assert abs(draw(src)[100:200, 51:849, 0].argmax(axis=0) - ridge).max() <= 3
    pg.set("strip_positions", "0.5 0.25 0.7 0.85")
    tree.write(src)
    assert abs(draw(src)[100:200, 450, 0].argmax() - 30) < 3
    from closed import EIGHT
    for attr in ("d", INK+"original-d"):
        path.set(attr, EIGHT)
    path.set("transform", "translate(450,198)")
    path.set("style", "fill:none;stroke:url(#steelLeft);stroke-width:56")
    pg.set("strip_positions", "0.1 0.18 0.24 0.58 0.7 0.49 0.75 0.84")
    pg.set("powergradient-inner-left", "#goldleft")
    pg.set("powergradient-inner-right", "#goldright")
    get(tree, "goldleft")[1].set("offset", "0.5")
    get(tree, "goldleft")[2].set("offset", "0.5")
    src = OUT/"crossing.svg"
    tree.write(src)
    compare(src, ["steel"], [])
    print("Position, direction, closed crossing and hard transition passed")


def hidden(file):
    tree = ET.parse(file)
    pg = get(tree, "goldPaint")
    pg.set("edge_source", "right")
    pg.set("use_center", "false")
    pg.set("mapping", "along")
    get(tree, "steel").set("style", "fill:#439991;stroke:#9c1955;opacity:0.47;stroke-width:56")
    for attr in (INK+"original-d", INK+"path-effect"):
        del get(tree, "steel").attrib[attr]
    src = OUT/"hidden-source.svg"
    tree.write(src)
    library = operate(src, "library", "@gold", "save Dormant")
    dst = OUT/"vacuum.svg"
    run(NATIVE, library, "--vacuum-defs", "-o", dst)
    assigned = operate(dst, "assigned", "@steel", "independent Dormant")
    t = ET.parse(assigned)
    steel = get(t, "steel")
    assert "fill:#439991" in steel.get("style") and "opacity:0.47" in steel.get("style")
    pg = get(t, steel.get(INK+"path-effect")[1:])
    assert pg.get("mapping") == "along" and pg.get("use_center") == "false"
    assert pg.get("edge_source") == "right" and pg.get("strip_positions") == METAL
    for side in ("center", "right", "inner-left", "inner-right"):
        assert len(get(t, pg.get("powergradient-"+side)[1:])) >= 2
    print("Unassigned preset, inactive ramps, fill and object alpha passed")

if __name__ == "__main__":
    tapers()
    file = ribbon()
    compare(file, ["steel", "feather", "gold", "taper"], ["feather", "taper"])
    palette(file)
    diagnostics(file)
    positions()
    hidden(file)
