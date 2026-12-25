"""Regression checks for longitudinal strip layout and renderer parity."""
import subprocess
from lxml import etree as ET

from verify import ROOT, INK, SVG, NATIVE, STOCK, run, flatten_mesh
from strips import OUT, get, operate, draw, compare, ribbon

FIN = """0 .11 .28 .80  .26 .17 .35 .88  .47 .41 .64 .84  .62 .53 .77 .91
         .76 .32 .62 .80  .92 .15 .29 .56  1 .07 .21 .47"""
TRAP = "0 .10 .50 .80  .3 .49 .50 .80  .6 .49 .50 .80  .9 .10 .50 .80"


def isolate(file, key):
    t = ET.parse(file)
    for path in list(t.iter(SVG+"path")):
        if path.get("id") != key:
            path.getparent().remove(path)
    return t, get(t, key), get(t, key+"Paint")


def fin(file):
    t, path, pg = isolate(file, "taper")
    t.getroot().attrib.update(dict(width="550", height="700", viewBox="0 300 550 700"))
    t.find(SVG+"rect").attrib.update(dict(y="300", height="700"))
    path.attrib.pop("transform", None)
    del path.attrib["d"]
    path.set(INK+"original-d", "M462 416 C120 410 292 817 64 938")
    get(t, "taperProfile").set("offset_points", "0.18,32 | 0.53,67 | 0.8,43")
    pg.set("strip_positions", " ".join(FIN.split()))
    for name, color in [("Left", "#0b2038"), ("left", "#1a778e"), ("right", "#24777e"), ("Right", "#06192c")]:
        for stop in get(t, "taper"+name):
            stop.set("style", "stop-color:"+color)
    assert get(t, "taperProfile").get("scale_width") == "1"
    assert all(get(t, "taperProfile").get(end+"_linecap_type") == "zerowidth" for end in ("start", "end"))
    for mode in ("linear", "smooth"):
        pg.set("position_interpolation", mode)
        src = OUT/f"fin-{mode}-source.svg"
        t.write(src)
        dst = OUT/f"fin-{mode}.svg"
        run(NATIVE, src, "-o", dst)
        assert get(ET.parse(dst), "taperPaint").get("position_interpolation") == mode
        pixels = draw(dst)
        assert abs(pixels-draw(src)).mean() < .5
        if mode == "linear":
            before = pixels
    assert (abs(before-pixels) > 12).sum() > 1000
    compare(dst, ["taper"], ["taper"])
    for quality in ("compact", "maximum"):
        mesh = flatten_mesh(dst, ["taper"], ["taper"], quality)
        assert abs(draw(mesh, STOCK)-pixels).mean() < 1


def straight(file):
    t, path, pg = isolate(file, "gold")
    path.attrib.pop("transform", None)
    for attr in ("d", INK+"original-d"):
        path.set(attr, "M50 190 H850")
    path.set("style", "fill:none;stroke:url(#goldLeft);stroke-width:300")
    for key in ("Left", "left", "Center", "right", "Right"):
        for stop in get(t, "gold"+key):
            stop.set("style", "stop-color:" + ("white" if key == "Center" else "black"))
    pg.set("position_interpolation", "smooth")
    pg.set("smooth_shading", "false")
    src = OUT/"straight.svg"
    pg.set("strip_positions", TRAP)
    t.write(src)
    trap = draw(src)
    assert abs(trap[40:340, 400, 0].argmax()-150) <= 2
    pg.set("strip_positions", " ".join(FIN.split()))
    t.write(src)
    def ridge(pixels):
        return pixels[40:340, 52:848, 0].argmax(axis=0)
    original = ridge(draw(src))
    assert abs(original[494]-231) < 3 and original[445] > 219
    for q in ("compact", "balanced", "maximum"):
        mesh = flatten_mesh(src, ["gold"], quality=q)
        assert abs(ridge(draw(mesh, STOCK))-original).max() < 5
    compare(src, ["gold"], [])
    pg.set("reverse", "true")
    t.write(src)
    assert abs(ridge(draw(src))[::-1]-original).max() <= 3
    pg.set("position_interpolation", "linear")
    t.write(src)
    linear = draw(src)
    assert abs(ridge(linear)[::-1]-original).max() > 5
    del pg.attrib["position_interpolation"]
    t.write(src)
    assert (linear == draw(src)).all()
    from closed import EIGHT
    for attr in ("d", INK+"original-d"):
        path.set(attr, EIGHT)
    path.set("transform", "translate(450,198)")
    path.set("style", "fill:none;stroke:url(#goldLeft);stroke-width:56")
    pg.set("position_interpolation", "smooth")
    pg.set("strip_positions", ".1 .17 .34 .64  .4 .32 .6 .78  .88 .39 .68 .8")
    for stop in list(get(t, "goldCenter"))[1:3]:
        stop.set("offset", ".42")
    get(t, "goldCenter")[1].set("style", "stop-color:red;stop-opacity:0.2")
    src = OUT/"smooth-loop.svg"
    t.write(src)
    compare(src, ["gold"], [])


def modes(file):
    t = ET.parse(file)
    for shading in ("true", "false"):
        for n in (2, 3, 4, 5):
            for key in ("steel", "feather", "gold", "taper"):
                pg = get(t, key+"Paint")
                pg.set("position_interpolation", "smooth")
                pg.set("smooth_shading", shading)
                pg.set("use_center", "true" if n >= 3 else "false")
                for i, side in enumerate(("left", "right"), 4):
                    attr = "powergradient-inner-"+side
                    if n >= i or n == 2:
                        pg.set(attr, "#gold"+side)
                    else:
                        pg.attrib.pop(attr, None)
            src = OUT/f"positions-{n}-{shading}.svg"
            t.write(src)
            dst = src.with_name(src.stem+"-saved.svg")
            run(NATIVE, src, "-o", dst)
            assert abs(draw(src)-draw(dst)).max() <= 1
    assigned = operate(src, "smooth-preset", "@gold", "save Light", "@steel,feather", "linked Light",
                       "@taper", "independent Light", "@steel", "detach")
    hidden = ET.parse(assigned)
    for key in ("steel", "feather", "taper"):
        pg = get(hidden, get(hidden, key).get(INK+"path-effect").split("#")[-1])
        assert pg.get("position_interpolation") == "smooth"
        assert bool(pg.get("powergradient-preset")) == (key == "feather")
        if key == "steel":
            pg.set("use_center", "false")
    hidden.write(src)
    restored = ET.parse(operate(src, "dormant", "@steel", "positions "+TRAP))
    pg = get(restored, get(restored, "steel").get(INK+"path-effect").split("#")[-1])
    pg.set("use_center", "true")
    for side in ("left", "right"):
        assert len(get(restored, pg.get("powergradient-inner-"+side)[1:])) >= 2
    assert pg.get("strip_positions") == TRAP
    restored.write(OUT/"restored.svg")
    assert abs(draw(OUT/"restored.svg")-draw(src)).max() > 50


if __name__ == "__main__":
    binary = OUT/"profile-test"
    subprocess.run(["g++", "-std=c++20", ROOT/"tests/profile.cpp", "-o", binary], check=True)
    subprocess.run([binary], check=True)
    source = ribbon()
    fin(source)
    straight(source)
    modes(source)
    print("Position rendering, conversion, reversal and presets passed")
