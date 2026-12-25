#!/usr/bin/env python3
"""Build the embedded material table or regenerate the live reference and preview atlas."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
from xml.etree import ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "src/materials/catalog.json"
ATLAS = SOURCE.with_name("previews.png")
DEMO = ROOT / "examples/Materials.svg"
PROOF = ROOT / "docs/images/Materials.png"
CATALOG = json.loads(SOURCE.read_text())
ITEMS = CATALOG["materials"]
DIGEST = hashlib.sha256(SOURCE.read_bytes()).hexdigest()
SVG = "{http://www.w3.org/2000/svg}"
INK = "{http://www.inkscape.org/namespaces/inkscape}"
LINK = "{http://www.w3.org/1999/xlink}"
SODI = "{http://sodipodi.sourceforge.net/DTD/sodipodi-0.dtd}"
for prefix, ns in [("", SVG), ("inkscape", INK), ("xlink", LINK), ("sodipodi", SODI)]:
    ET.register_namespace(prefix, ns[1:-1])


def table():
    # No graphics stack or installed editor required for normal builds.
    if b"Catalog\0" + DIGEST.encode() not in ATLAS.read_bytes():
        raise SystemExit("Stale preview atlas. Run scripts/materials.py with a native build.")
    def cpp(data):
        if isinstance(data, str):
            return json.dumps(data, ensure_ascii=False)
        return "{" + ", ".join(map(cpp, data)) + "}"
    print("static Material const materials[] = {")
    for item in ITEMS:
        ramps = [("powergradient-" + key, stops) for key, stops in item["ramps"].items()]
        print(cpp([item[k] for k in ("id", "category", "name", "description")] +
                  [item["settings"].items(), ramps]) + ",")
    print("};")


def group(parent, name, **attrs):
    return ET.SubElement(parent, SVG+"g", {INK+"label": name, **attrs})


def text(parent, x, y, value, size, color, weight=400, **attrs):
    ET.SubElement(parent, SVG+"text", dict(x=str(x), y=str(y), fill=color, **{
        "font-size": str(size), "font-weight": str(weight), "font-family": "Inter, sans-serif",
        **attrs})).text = value


def rect(parent, x, y, width, height, fill):
    ET.SubElement(parent, SVG+"rect", dict(x=str(x), y=str(y), width=str(width), height=str(height), fill=fill))


def treatment(defs, item, key, linked=True):
    attrs = dict(effect="powergradient", **item["settings"])
    for lane, stops in item["ramps"].items():
        identifier = key+"-"+lane
        vector = ET.SubElement(defs, SVG+"linearGradient", {
            "id": identifier, "powergradient-owned": "linked" if linked else "private"})
        for offset, color, opacity in stops:
            ET.SubElement(vector, SVG+"stop", offset=offset, style=f"stop-color:{color};stop-opacity:{opacity}")
        attrs["powergradient-"+lane] = "#"+identifier
    if linked:
        ET.SubElement(defs, INK+"path-effect", attrs, id=key+"-preset", preset_name=item["name"])
        attrs["powergradient-preset"] = "#"+key+"-preset"
    return attrs


def stroke(defs, parent, key, label, attrs, spine, widths=None):
    settings = attrs.copy()
    href = settings.pop("powergradient-primary")
    ET.SubElement(defs, SVG+"linearGradient", {
        "id": key+"-paint", LINK+"href": href, "powergradient-owned": "paint",
        "gradientUnits": "userSpaceOnUse", "x1": "14", "y1": "116", "x2": "357", "y2": "45"})
    effects = []
    if widths:
        ET.SubElement(defs, INK+"path-effect", id=key+"-width", effect="powerstroke", is_visible="true",
                      lpeversion="1.3", offset_points=widths, scale_width="1", sort_points="true",
                      not_jump="false", interpolator_type="CentripetalCatmullRom", interpolator_beta="0.2",
                      start_linecap_type="zerowidth", end_linecap_type="zerowidth", linejoin_type="round",
                      miter_limit="4")
        effects.append("#"+key+"-width")
    ET.SubElement(defs, INK+"path-effect", settings, id=key+"-light", is_visible="true", lpeversion="1")
    effects.append("#"+key+"-light")
    paint = f"url(#{key}-paint)"
    style = f"fill:{paint};stroke:none" if widths else f"fill:none;stroke:{paint};stroke-width:22;stroke-linecap:butt"
    ET.SubElement(parent, SVG+"path", {"id": key, INK+"label": label, INK+"original-d": spine,
                                      INK+"path-effect": ";".join(effects), "style": style})


def header(svg, defs):
    top = group(svg, "Title and kingfisher")
    rect(top, 0, 0, 1680, 318, "#0b2533")
    text(top, 66, 70, "POWER GRADIENT    /    INKSCAPE", 21, "#80e1ce", 650, **{"letter-spacing": "3"})
    text(top, 59, 191, "Materials", 114, "#fff7e8", 500, **{"font-family": "Noto Serif, serif"})
    text(top, 67, 258, "28 finishes on a tapered curve and a straight stroke", 26, "#d4e6e5")
    bird = group(top, "Kingfisher in flight", transform="translate(780 0)")
    ET.SubElement(bird, SVG+"circle", cx="593", cy="151", r="121", fill="#163d4b")
    ET.SubElement(bird, SVG+"circle", cx="593", cy="151", r="109", fill="none", stroke="#527179")
    lookup = {m["id"]: m for m in ITEMS}
    for key, label, material, spine, widths in [
        ("train", "Tail · chrome", "m01", "M 24,244 C 248,261 315,145 520,175", ".32,12 | .72,24"),
        ("plume", "Tail · foil", "s04", "M 113,287 C 264,255 326,160 507,181", ".39,10 | .69,17"),
        ("back", "Far wing · satin", "f02", "M 585,144 C 448,138 438,39 252,12", ".27,38 | .57,30 | .81,15"),
        ("bill", "Beak · gold", "m03", "M 632,112 C 698,106 759,103 848,106", ".19,12 | .49,7 | .8,3"),
        ("body", "Breast · gold", "m03", "M 289,214 C 474,155 540,243 661,112", ".32,26 | .63,51 | .87,29"),
        ("crown", "Crown · fluted metal", "fluted-metal", "M 389,186 C 527,177 597,54 688,109", ".32,30 | .68,41 | .87,30"),
        ("chin", "Throat · pearl", "s03", "M 516,194 C 604,174 600,111 687,115", ".28,12 | .56,22 | .82,12"),
        ("wing", "Wing · shot silk", "f04", "M 580,163 C 380,248 284,45 56,56", ".19,40 | .46,57 | .77,28"),
        ("edge", "Leading edge · plume", "sunlit-plume", "M 79,38 C 326,29 410,207 576,159", ".28,14 | .52,21 | .82,14"),
        ("quill", "Flight feather · bevel", "r04", "M 88,108 C 290,81 291,226 507,205", ".23,11 | .55,26 | .78,13"),
    ]:
        key = "bird-"+key
        stroke(defs, bird, key, label, treatment(defs, lookup[material], key, False), spine, widths)
    for x, y, r, fill in [(636, 103, 13, "#ffd883"), (636, 103, 10, "#061624"), (640, 100, 3, "#ffffff")]:
        ET.SubElement(bird, SVG+"circle", cx=str(x), cy=str(y), r=str(r), fill=fill)


def origin(i):
    return 54+400*(i%4), 374+336*(i//4)


def sheet():
    svg = ET.Element(SVG+"svg", width="1680", height="2670", viewBox="0 0 1680 2670")
    ET.SubElement(svg, SODI+"namedview", {INK+"zoom": "0.32", INK+"cx": "840", INK+"cy": "1335",
                                        "pagecolor": "#ffffff", "id": "overview"})
    defs = ET.SubElement(svg, SVG+"defs")
    header(svg, defs)
    for i, item in enumerate(ITEMS):
        row, col = divmod(i, 4)
        key, title = item["id"], item["name"]
        x, y = origin(i)
        dark = row in (4, 6)
        fg, caption, accent = ("#ffffff", "#b7d6dc", "#81e8db") if dark else ("#102f3a", "#425f69", "#007369")
        if not col:
            section = group(svg, item["category"], id=f"group-{row+1}")
            rect(section, 0, y-56, 1680, 336,
                 {4: "#002331", 5: "#f8f6ef", 6: "#062334"}.get(row, "#f9f7f2"))
            text(section, 68, y-14, f"0{row+1}", 20, accent, 700)
            text(section, 118, y-14, item["category"].upper(), 21, accent, 700, **{"letter-spacing": "2"})
            start = 145 + 17*len(item["category"])
            rect(section, start, y-22, 1611-start, 1.5, "#35606a" if dark else "#c0d4d0")
        cell = group(section, title, id=key, transform=f"translate({x} {y})")
        if row == 4:
            for j in range(11):
                rect(cell, 25+32*j, 17, 1.4, 178, "#225061")
        elif row == 6:
            for j in range(14):
                rect(cell, 15.5+26*j, 22, 1, 175, "#225064")
        attrs = treatment(defs, item, key)
        stroke(defs, cell, key+"-taper", title+" · taper", attrs, "M 14,116 C 134,145 191,10 357,45",
               ".17,35 | .42,55 | .76,33")
        stroke(defs, cell, key+"-bar", title+" · straight", attrs, "M 15,184 H 357")
        if i < 20:
            text(cell, 14, 233, title[:3], 19, accent, 700)
            title = title[4:]
        text(cell, 69 if i < 20 else 14, 233, title, 25, fg, 700)
        text(cell, 14, 262, item["description"], 20, caption)
    return svg


def generate(exe, check):
    from PIL import Image, PngImagePlugin, ImageChops
    with TemporaryDirectory() as tmp:
        folder = Path(tmp)
        env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS")}
        for k in ("INKSCAPE_PROFILE_DIR", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME"):
            env[k] = str(folder/k)
        def render(src, dst, *args):
            run = subprocess.run([exe, src, "--actions=power-gradient-studio:find", *args, "-o", dst],
                                 env=env, capture_output=True, text=True, check=True)
            if "No Power Gradient fallbacks" not in run.stdout or "fallback:" in run.stderr:
                raise RuntimeError(run.stdout+run.stderr)
        seed, saved = folder/"seed.svg", folder/"saved.svg"
        svg = sheet()
        ET.ElementTree(svg).write(seed, encoding="utf-8")
        render(seed, saved)
        outlines = {p.get("id"): p.get("d") for p in ET.parse(saved).iter(SVG+"path")}
        for path in svg.iter(SVG+"path"):
            path.set("d", outlines[path.get("id")])
        ET.indent(svg)
        demo = ET.tostring(svg, encoding="utf-8", xml_declaration=True)+b"\n"
        seed.write_bytes(demo)
        png = folder/"overview.png"
        render(seed, png, "-w", "3360")
        proof = Image.open(png).convert("RGB")
        atlas = Image.new("RGB", (4*370, 7*202))
        for i in range(len(ITEMS)):
            x, y = origin(i)
            crop = proof.crop((2*x, 2*y, 2*x+740, 2*y+404))
            atlas.paste(crop.resize((370, 202), Image.Resampling.LANCZOS), (i%4*370, i//4*202))
        if check:
            assert DEMO.read_bytes() == demo, "Rebuild Materials.svg"
            for expected, file in [(atlas, ATLAS), (proof, PROOF)]:
                assert not ImageChops.difference(expected, Image.open(file).convert("RGB")).getbbox(), file
            table_digest = Image.open(ATLAS).info["Catalog"]
            assert table_digest == DIGEST
        else:
            DEMO.write_bytes(demo)
            PROOF.write_bytes(png.read_bytes())
            info = PngImagePlugin.PngInfo()
            info.add_text("Catalog", DIGEST)
            atlas.save(ATLAS, pnginfo=info)
        print(f"{len(ITEMS)} pairs, {len(outlines)} live paths, no fallbacks")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--inkscape", default=ROOT/"build/native/bin/inkscape")
    parser.add_argument("--header", action="store_true")
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    assert CATALOG["version"] == 1 and len({m["id"] for m in ITEMS}) == len(ITEMS) == 28
    if args.header:
        table()
    else:
        generate(args.inkscape, args.check)
