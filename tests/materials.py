"""Catalog fidelity, native application and edit isolation. No external artwork."""
import json
import os
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory

from lxml import etree as ET
import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
DEMO = ROOT/"examples/Materials.svg"
LIBRARY = ROOT/"src/materials/catalog.json"
ITEMS = json.loads(LIBRARY.read_bytes())["materials"]
INK = "{http://www.inkscape.org/namespaces/inkscape}"
SVG = "{http://www.w3.org/2000/svg}"
HREF = "{http://www.w3.org/1999/xlink}href"
LINK = "powergradient-preset"


def ids(doc):
    nodes = doc.findall(".//*[@id]")
    result = {n.get("id"): n for n in nodes}
    assert len(result) == len(nodes)
    return result


def effects(index, path):
    return [index[k[1:]] for k in path.get(INK+"path-effect").split(";")]


def stops(gradient):
    for stop in gradient:
        style = dict(pair.split(":") for pair in stop.get("style").split(";") if pair)
        yield stop.get("offset"), style["stop-color"], style["stop-opacity"]


def verify(index, path, item, linked):
    pg = effects(index, path)[-1]
    assert pg.get("effect") == "powergradient"
    assert bool(pg.get(LINK)) == linked
    preset = index[pg.get(LINK)[1:]] if linked else None
    if linked:
        assert preset.get("preset_name") == item["name"]
    for k in ("mapping", "reverse", "use_center", "edge_source", "smooth_shading",
              "position_interpolation", "strip_positions", "position_splits"):
        assert pg.get(k) == item["settings"].get(k), (item["name"], k, pg.get(k))
        if linked:
            assert preset.get(k) == pg.get(k)
    paint = index[re.search(r"url\(#([^)]+)\)", path.get("style"))[1]]
    vectors = set()
    for lane in ("primary", "center", "right", "inner-left", "inner-right"):
        attr = "powergradient-"+lane
        ref = paint.get(HREF) if lane == "primary" else pg.get(attr)
        if linked:
            assert ref == preset.get(attr)
        if lane not in item["ramps"]:
            assert ref is None
            continue
        vector = index[ref[1:]]
        vectors.add(ref)
        assert vector.get("powergradient-owned") == ("linked" if linked else "private")
        assert list(stops(vector)) == list(map(tuple, item["ramps"][lane])), (item["name"], lane)
    return vectors


def test(tmp):
    env = os.environ.copy()
    for k in ("DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS"):
        env.pop(k, None)
    for k in ("INKSCAPE_PROFILE_DIR", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME"):
        env[k] = str(tmp/k)

    def run(src, name, actions="", extra=()):
        file = tmp/name
        cmd = actions+";power-gradient-studio:find" if actions else "power-gradient-studio:find"
        p = subprocess.run([ROOT/"build/native/bin/inkscape", src, "--actions="+cmd, *extra, "-o", file],
                           capture_output=True, text=True, env=env, check=True, timeout=120)
        assert "No Power Gradient fallbacks." in p.stdout and "fallback:" not in p.stderr, p
        return file, p.stdout

    source = LIBRARY.read_bytes()
    doc = ET.parse(DEMO)
    idx = ids(doc)
    assert len(doc.findall(".//*[@preset_name]")) == 28
    assert not doc.findall(".//"+SVG+"image") and not re.search(rb'file:|/home/', DEMO.read_bytes())
    assert all(n.get(HREF, "#").startswith("#") for n in doc.iter())
    assert sum(len(m["ramps"]) for m in ITEMS) == 116
    all_stops = [s for m in ITEMS for v in m["ramps"].values() for s in v]
    assert len(all_stops) == 831 and sum(float(s[2]) < 1 for s in all_stops) == 121
    actions = []
    for m in ITEMS:
        key = m["id"]
        taper, bar = idx[key+"-taper"], idx[key+"-bar"]
        assert verify(idx, taper, m, True) == verify(idx, bar, m, True)
        width, pg = effects(idx, taper)
        assert width.get("effect") == "powerstroke" and width.get("offset_points") == ".17,35 | .42,55 | .76,33"
        assert len(effects(idx, bar)) == 1 and "stroke-width:22" in bar.get("style")
        assert pg.get(LINK) == "#"+key+"-preset"
        actions.extend(["select-clear", f"select-by-id:{key}-taper,{key}-bar",
                        "power-gradient-studio:material-independent "+key])
    assert len(doc.findall(".//*[@powergradient-preset]")) == 56
    private, msg = run(DEMO, "private.svg", ";".join(actions))
    assert msg.count("Applied independent preset · 2") == 28, msg
    cleaned, _ = run(private, "clean.svg", extra=["--vacuum-defs"])
    result = ids(ET.parse(cleaned))
    for m in ITEMS:
        key = m["id"]
        a = verify(result, result[key+"-taper"], m, False)
        b = verify(result, result[key+"-bar"], m, False)
        assert a.isdisjoint(b)
        for suffix in ("-taper", "-bar"):
            assert result[key+suffix].get(INK+"original-d") == idx[key+suffix].get(INK+"original-d")

    # Start with conflicting document resources and an edited same-name preset.
    idx["f01-primary"][0].set("style", "stop-color:#00ff00;stop-opacity:1")
    defs = doc.find(SVG+"defs")
    for key in ("powerPreset1", "powerRamp1", "powerPaint1", "f01-primary-copy"):
        ET.SubElement(defs, SVG+"linearGradient", id=key)
    ET.SubElement(doc.getroot(), SVG+"path", id="plain", d="M40 30H300 M350 30H420", transform="translate(30,2)",
                  style="fill:#00ff00;stroke:#bb3300;stroke-width:22;opacity:0.7")
    ET.SubElement(doc.getroot(), SVG+"path", id="invalid", d="M10 4H90", style="stroke-width:0")
    doc.write(tmp/"collision.svg")
    linked, msg = run(tmp/"collision.svg", "linked.svg",
                      "select-by-id:plain,f02-taper,invalid,group-7;power-gradient-studio:material-linked f01;"
                      "select-clear;select-by-id:f02-bar;power-gradient-studio:material-linked f01")
    assert "Skipped 2" in msg, msg
    result = ids(ET.parse(linked))
    assert not result["invalid"].get(INK+"path-effect")
    assert "00ff00" in result["f01-primary"][0].get("style")
    assert result["plain"].get("transform") == "translate(30,2)"
    assert "opacity:0.7" in result["plain"].get("style") and "fill:#00ff00" in result["plain"].get("style")
    a, b, c = [verify(result, result[k], ITEMS[0], True) for k in ("plain", "f02-taper", "f02-bar")]
    assert a == b and a.isdisjoint(c)
    copied, msg = run(linked, "duplicate.svg", "select-by-id:plain;duplicate;power-gradient-studio:members")
    assert "3 linked objects selected" in msg, msg
    detached, _ = run(copied, "detach.svg", "select-by-id:f02-taper;power-gradient-studio:detach")
    result = ids(ET.parse(detached))
    assert not effects(result, result["f02-taper"])[-1].get(LINK)
    assert effects(result, result["plain"])[-1].get(LINK)
    assert result["f02-taper-width"].get("offset_points") == idx["f02-taper-width"].get("offset_points")

    def pixels(file):
        png, _ = run(file, file.stem+".png", extra=["-w", "1680"])
        return np.array(Image.open(png).convert("RGB"))
    ref = pixels(DEMO)
    doc = ET.parse(DEMO)
    idx = ids(doc)
    idx["f01-center"][2].set("style", "stop-color:#00ff00;stop-opacity:1")
    doc.write(tmp/"edited.svg")
    edited = pixels(tmp/"edited.svg")
    changed = (edited != ref).any(axis=2)
    assert changed[374:540, 54:424].sum() > 100 and changed[544:575, 54:424].sum() > 100
    changed[374:576, 54:424] = False
    assert not changed.any()
    idx["f01-taper"].set(INK+"original-d", "M14 116 C130 104 205 26 357 45")
    del idx["f01-taper"].attrib["d"]
    doc.write(tmp/"reshaped.svg")
    reshaped, _ = run(tmp/"reshaped.svg", "saved.svg")
    new = pixels(reshaped)
    assert np.array_equal(new[544:575, 54:424], edited[544:575, 54:424])
    assert (new[374:540, 54:424] != edited[374:540, 54:424]).sum() > 1000
    assert ids(ET.parse(reshaped))["f01-bar"].get("d") == idx["f01-bar"].get("d")
    assert LIBRARY.read_bytes() == source
    print("28 catalog treatments, 56 live samples, private and linked copies, collisions, cleanup and edits passed")


if __name__ == "__main__":
    with TemporaryDirectory() as folder:
        test(Path(folder))
