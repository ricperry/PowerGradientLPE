"""Compare compound paint with independent strokes and reopen real glyph outlines."""
from pathlib import Path
from tempfile import TemporaryDirectory

from lxml import etree as ET
import numpy as np
from PIL import Image

from parallel import tuft, CENTER, RIGHT
from verify import NATIVE, STOCK, SVG, INK, run


LINES = ["M20 40H260", "M190 115H20"]
BOXES = ["M290 20H430V160H290Z", "M330 60H390V120H330Z"]
RING = "M360 30 C393 30 420 57 420 90 S393 150 360 150 300 123 300 90 327 30 360 30 Z"


def page():
    root = ET.Element(SVG+"svg", nsmap={None: SVG[1:-1], "inkscape": INK[1:-1]},
                      width="460", height="180")
    return root, ET.SubElement(root, SVG+"defs")


def pixels(file, binary=NATIVE):
    png = file.with_suffix(".png")
    if binary == NATIVE:
        result = run(binary, file, "--actions=power-gradient-studio:find", "-o", png)
        assert "No Power Gradient fallbacks." in result, result
    else:
        run(binary, file, "-o", png)
    return np.asarray(Image.open(png).convert("RGBA"), dtype=int)


def mappings(tmp):
    # Different lengths and directions, plus a smooth closed seam. Reusing
    # the first subpath's profile for the loop would change its top edge.
    for mode in ("along", "across", "center", "parallel"):
        images = []
        for combined in (False, True):
            root, defs = page()
            parts = LINES + [RING]
            for i, d in enumerate([" ".join(parts)] if combined else parts):
                key = "p"+str(i)
                path = tuft(defs, root, key, mode, d=d, width=None, right=RIGHT, center=CENTER)
                path.set("style", path.get("style").replace("56", "20"))
                effect = defs.find(f"*[@id='{key}Paint']")
                effect.set("reverse", "true")
                effect.set("position_interpolation", "smooth")
                effect.set("strip_positions", ".2 .1 .25 .7 .8 .3 .75 .9")
            src = tmp/f"{mode}-{combined}.svg"
            ET.ElementTree(root).write(src)
            images.append(pixels(src))
        assert abs(images[0]-images[1]).mean() < .1, mode
        assert not images[1][65:88, :270, 3].any(), "bridge across move-to"


def roundtrip(tmp, variable):
    root, defs = page()
    parts = LINES + ([RING] if variable else BOXES)
    widths = ".1,10 | .9,10 | 1.2,20 | 1.8,20 | 2.2,12 | 3,12 | 4,12 | 5.7,12"
    path = tuft(defs, root, "p", "along", d=" ".join(parts), width=widths if variable else None,
                left=[(0, "#ff0000"), (1, "#0000ff")])
    if variable:
        ps = defs.find("*[@id='pProfile']")
        ps.set("lpeversion", "1.3")
        for cap in ("start", "end"):
            ps.set(cap+"_linecap_type", "butt")
    else:
        path.set("style", "stroke:url(#pLeft);stroke-width:20;stroke-linecap:round;"
                 "fill:#00ff00;fill-rule:evenodd;paint-order:stroke fill markers")
    src = tmp/f"input-{variable}.svg"
    ET.ElementTree(root).write(src)
    saved = tmp/f"saved-{variable}.svg"
    run(NATIVE, src, "-o", saved)
    assert len(ET.parse(saved).findall(f".//{SVG}path")) == 1
    renders = [pixels(src), pixels(saved)]
    for suffix in ("", "-mesh"):
        flat = tmp/f"flat-{variable}{suffix}.svg"
        run(NATIVE, saved, "--actions=select-by-id:p;power-gradient-flatten"+suffix,
            "--export-plain-svg", "-o", flat)
        doc = ET.parse(flat)
        ids = [node.get("id") for node in doc.findall(".//*[@id]")]
        assert len(ids) == len(set(ids))
        assert not doc.findall(f".//{INK}path-effect")
        assert len(doc.findall(f".//{SVG}meshgradient")) == (len(parts) if suffix else 0)
        renders.append(pixels(flat, STOCK))
    for image in renders:
        for x, y in [(25, 40), (185, 115)]:
            assert image[y, x, 0] > 225 and image[y, x, 2] < 30
        for x, y in [(254, 40), (25, 115)]:
            assert image[y, x, 2] > 225 and image[y, x, 0] < 30
        assert image[90, 360, 3] == 0  # counter or closed PowerStroke
        if variable:
            assert image[100, 80, 3] == 255 and image[25, 80, 3] == 0
            assert image[90, 420, 0] > 160
        else:
            assert image[40, 14, 3] == 255 and image[40, 8, 3] == 0  # round cap
            assert tuple(image[24, 350]) == (0, 255, 0, 255)  # fill above stroke
            assert image[65, 357, 3] == 255  # inner boundary


def bevels(tmp):
    # Flat longitudinal colors isolate the transverse bevel. Extra stops
    # near the join previously made the second arm overwrite the first.
    offsets = [0, .02, .44, .45, .47, .48, .53, .54, .55, .98, 1]
    white = [(u, "#ffffff") for u in offsets]
    black = [(u, "#000000") for u in offsets]
    for case in ("round", "bevel", "miter", "power", "split", "reverse", "loop"):
        root, defs = page()
        root.set("height", "360")
        d = {"split": "M100 340V105V100H107H380", "reverse": "M380 100H100V340",
             "loop": "M100 100H380V340H100Z"}.get(case, "M100 340V100H380")
        left, right = (black, white) if case == "reverse" else (white, black)
        widths = ".1,80 | .8,80 | 1.2,80 | 1.8,80" if case == "power" else None
        path = tuft(defs, root, "p", "parallel", d=d, left=left, right=right, width=widths)
        if widths:
            ps = defs.find("*[@id='pProfile']")
            ps.set("lpeversion", "1.3")
            for cap in ("start", "end"):
                ps.set(cap+"_linecap_type", "butt")
        else:
            join = case if case in ("miter", "bevel") else "round"
            path.set("style", f"fill:none;stroke:url(#pLeft);stroke-width:160;stroke-linejoin:{join}")
        src = tmp/f"corner-{case}.svg"
        ET.ElementTree(root).write(src)
        images = [pixels(src)]
        if case in ("round", "power"):
            for suffix in ("", "-mesh"):
                flat = tmp/f"corner-{case}-flat{suffix}.svg"
                run(NATIVE, src, "--actions=select-by-id:p;power-gradient-flatten"+suffix,
                    "--export-plain-svg", "-o", flat)
                images.append(pixels(flat, STOCK))
        # Both faces must meet on the bisector. PowerStroke's rounded
        # outside edge shortens the outer half of its width at the join.
        y, x = np.mgrid[100:180, 100:180]
        expected = 255 * (180 - np.minimum(x, y) - .5) / 160
        for image in images:
            inner = image[100:180, 100:180]
            assert inner[:, :, 3].min() >= 250, case
            error = abs(inner[:, :, 0] - expected)
            assert error.max() < (25 if widths else 4), (case, error.max())
            assert (image[55, 55, 3] > 128) == (case != "bevel"), case
            assert (image[26, 26, 3] > 128) == (case == "miter"), case


def curved_joins(tmp):
    # Use Orbit's recorded outline so the local font cannot change the test.
    # The r has a very short connector at the notch and a line meeting
    # a quadratic at the other end of the shoulder.
    root, _ = page()
    root.set("viewBox", "291 138 82 76")
    root.set("width", "820")
    root.set("height", "760")
    d = ("M267.99805 285 V150.70898 h46.8457 v25.70508 h1.44141 "
         "q3.60351 -14.29394 11.53125 -20.78027 8.04785 -6.60645 18.73828 -6.60645 "
         "6.12597 0 12.25195 1.92188 v41.08008 q-3.60352 -1.32129 -8.88867 -1.80176 "
         "-5.16504 -0.60059 -8.88867 -0.60059 -10.69043 0 -17.77735 6.9668 "
         "-6.96679 6.9668 -6.96679 18.49805 V285 Z")
    ET.SubElement(root, SVG+"path", id="path2", d=d,
                  style="fill:none;stroke:black;stroke-width:12.3;stroke-linejoin:round")
    raw = tmp/"shoulder-raw.svg"
    ET.ElementTree(root).write(raw)
    src = tmp/"shoulder.svg"
    run(NATIVE, raw, "--actions=select-by-id:path2;power-gradient-studio:material-linked f01",
        "-o", src)
    images = [pixels(src)]
    for suffix in ("", "-mesh"):
        flat = tmp/f"shoulder-flat{suffix}.svg"
        run(NATIVE, src, "--actions=select-by-id:path2;power-gradient-flatten"+suffix,
            "--export-plain-svg", "-o", flat)
        images.append(pixels(flat, STOCK))
    # Both windows are strictly inside the stroke. A folded edge left
    # a step of more than 100 levels between neighboring pixels.
    for image in images:
        for patch in (image[285:409, 190:274], image[424:555, 624:718]):
            assert patch[:, :, 3].min() >= 245, patch[:, :, 3].min()
            rgb = patch[:, :, :3]
            assert np.ptp(rgb[:, :, 1]) > 80
            jump = max(abs(np.diff(rgb, axis=i)).max() for i in (0, 1))
            assert jump < 70, jump


def acute_joins(tmp):
    # A stem turning back into a quadratic, and a narrow V just below a
    # horizontal bar. The V's extended miter would reach into that bar.
    stem = "M25 10 H80 V106 Q86 91 98 81 Q110 71 129 71"
    bar = "M200 30 H370"
    apex = "M277 160 L285 68 L295 160"
    white = [(0, "#ffffff"), (1, "#ffffff")]
    black = [(0, "#000000"), (1, "#000000")]
    for mode in ("parallel", "along", "across", "center"):
        root, defs = page()
        d = " ".join((stem, bar, apex))
        path = tuft(defs, root, "p", mode, d=d, left=white, right=white, center=black, width=None)
        path.set("style", "fill:none;stroke:url(#pLeft);stroke-width:14.5;stroke-linejoin:round")
        root.set("viewBox", "0 0 460 180")
        root.set("width", "1380")
        root.set("height", "540")
        src = tmp/f"acute-{mode}.svg"
        ET.ElementTree(root).write(src)
        images = [pixels(src)]
        for suffix in ("", "-mesh"):
            flat = tmp/f"acute-{mode}{suffix}-flat.svg"
            run(NATIVE, src, "--actions=select-by-id:p;power-gradient-flatten"+suffix,
                "--export-plain-svg", "-o", flat)
            images.append(pixels(flat, STOCK))
        path.attrib.pop(INK+"path-effect")
        path.attrib.pop(INK+"original-d")
        raw = tmp/"ordinary.svg"
        ET.ElementTree(root).write(raw)
        stock = pixels(raw, STOCK)
        for i, image in enumerate(images):
            # Live coverage follows the unpainted path exactly, allowing
            # antialias rounding. Portable slices and mesh paths round
            # their coordinates independently in stock Inkscape.
            error = abs(image[:, :, 3] - stock[:, :, 3]).max()
            assert error <= (32 if i else 3), (mode, i, error)
            if mode == "parallel":
                # No spike across the bar, no abrupt cutoff at the stem.
                assert np.ptp(image[78:104, 780:930, 0], axis=1).max() < 5
                assert abs(np.diff(image[271:329, 227:252, 0], axis=0)).max() < 32


def native_shapes(tmp):
    sod = "{http://sodipodi.sourceforge.net/DTD/sodipodi-0.dtd}"
    root, _ = page()
    root.set("width", "900")
    group = ET.SubElement(root, SVG+"g", id="shapes", transform="translate(2,1)")
    style = "fill:#202342;stroke:#876295;stroke-width:12;stroke-linejoin:round"
    ET.SubElement(group, SVG+"circle", id="circle", cx="85", cy="90", r="63", style=style)
    ET.SubElement(group, SVG+"rect", id="rect", x="200", y="25", width="135", height="130",
                  rx="22", style=style)
    # Inkscape stars, regular polygons and spirals use a parameterized path.
    for key, x in (("star", "445"), ("polygon", "625")):
        shape = ET.SubElement(group, SVG+"path", id=key, style=style)
        shape.set(INK+"flatsided", "true" if key == "polygon" else "false")
        for attr, value in dict(type="star", cx=x, cy="90", sides="5", r1="72", r2="38",
                                arg1="-1.5707963", arg2="-0.9424778").items():
            shape.set(sod+attr, value)
    spiral = ET.SubElement(group, SVG+"path", id="spiral", style="fill:none;stroke:#555555;stroke-width:9")
    for attr, value in dict(type="spiral", cx="805", cy="90", expansion="1", revolution="2",
                            radius="72", argument="0", t0=".2").items():
        spiral.set(sod+attr, value)
    src = tmp/"shapes.svg"
    ET.ElementTree(root).write(src)
    kinds = dict(circle="arc", rect="rect", star="star", polygon="star", spiral="spiral")
    for mode in ("linked", "independent"):
        live = tmp/f"shapes-{mode}.svg"
        command = f"select-by-id:{','.join(kinds)};power-gradient-studio:material-{mode} f01"
        result = run(NATIVE, src, "--actions="+command, "-o", live)
        assert f"Applied {mode} preset · 5" in result, result
        doc = ET.parse(live)
        shapes = doc.find(SVG+"g")
        assert len(shapes) == 5 and doc.find(".//*[@effect='clone_original']") is None
        links = set()
        ids = {}
        for shape in shapes:
            key = shape.get("id")
            assert shape.get(sod+"type") == kinds[key] and shape.get("d")
            assert not shape.get(INK+"original-d")
            ref = shape.get(INK+"path-effect")
            ids[key] = ref
            pg = doc.find(f".//*[@id='{ref[1:]}']")
            assert pg.get("effect") == "powergradient"
            links.add(pg.get("powergradient-preset"))
        assert len(set(ids.values())) == 5
        assert len(links) == 1 and (None in links) == (mode == "independent")
        before = pixels(live)
        for x in range(0, 900, 180):
            assert (before[:, x:x+180, 0] > 140).sum() > 100
        nodes = tmp/f"nodes-{mode}.svg"
        run(NATIVE, live, "--actions=select-by-id:shapes;object-to-path", "-o", nodes)
        converted = ET.parse(nodes).find(SVG+"g")
        assert len(converted) == 5 and converted.get("transform") == shapes.get("transform")
        for path in converted:
            assert path.tag == SVG+"path" and not path.get(sod+"type")
            assert path.get(INK+"original-d") and path.get(INK+"path-effect") == ids[path.get("id")]
        assert abs(pixels(nodes)-before).mean() < .1

    # Flattening removes the effect stack, which can replace a native
    # shape mid-operation. The exported group must be the only survivor.
    for suffix in ("", "-mesh"):
        flat = tmp/f"shapes-flat{suffix}.svg"
        run(NATIVE, live, "--actions=select-by-id:rect;power-gradient-flatten"+suffix,
            "--export-plain-svg", "-o", flat)
        rect, = ET.parse(flat).findall(".//*[@id='rect']")
        assert rect.tag == SVG+"g"
        assert rect.find(".//"+SVG+("meshgradient" if suffix else "linearGradient")) is not None
        assert abs(pixels(flat, STOCK)[:, 188:350]-before[:, 188:350]).mean() < 4


def replace_text_stroke(tmp):
    root, _ = page()
    text = ET.SubElement(root, SVG+"text", id="letters", x="15", y="140",
                         style="font-size:140px;fill:#184050;stroke:#010203;stroke-width:9")
    text.text = "A"
    ET.SubElement(text, SVG+"tspan", style="stroke:#bb0000;fill:#2266cc").text = "M"
    src = tmp/"stroked.svg"
    ET.ElementTree(root).write(src)
    for mode in ("linked", "independent"):
        saved = tmp/f"stroked-{mode}.svg"
        result = run(NATIVE, src, f"--actions=select-by-id:letters;power-gradient-studio:material-{mode} f01",
                     "-o", saved)
        assert "Applied " + mode in result
        doc = ET.parse(saved)
        outline, = doc.iter(SVG+"path")
        assert float(outline.get("stroke-width")) == 9
        original, = doc.iter(SVG+"text")
        assert "".join(original.itertext()) == "AM"
        for node, fill in ((original, "#184050"), (original.find(SVG+"tspan"), "#2266cc")):
            style = node.get("style")
            assert "stroke:none" in style and "fill:"+fill in style, style
        # The paint has been edited since application. Inline width wins
        # over the presentation attribute and the label may have changed.
        outline.set(INK+"label", "My stroke")
        outline.set("style", outline.get("style")+";stroke-width:6.25;stroke-opacity:0.8")
        doc.write(saved)
        before = pixels(saved)
        dst = tmp/f"spans-{mode}.svg"
        run(NATIVE, saved, "--actions=select-by-id:letters;object-to-path", "-o", dst)
        converted = ET.parse(dst)
        group = converted.find(SVG+"g")
        assert group.get("id") == "letters" and "fill:#184050" in group.get("style")
        paths = list(converted.iter(SVG+"path"))
        assert len(paths) == 2 and "fill:#2266cc" in paths[1].get("style")
        assert converted.find(".//*[@effect='clone_original']") is None
        refs = {p.get(INK+"path-effect") for p in paths}
        assert len(refs) == 2
        for path in paths:
            assert path.get(INK+"original-d") and "stroke-width:6.25" in path.get("style")
            assert "stroke-opacity:0.8" in path.get("style")
        effects = [converted.find(f".//*[@id='{ref[1:]}']") for ref in refs]
        assert all(e.get("effect") == "powergradient" for e in effects)
        assert len({e.get("powergradient-center") for e in effects}) == (1 if mode == "linked" else 2)
        links = {e.get("powergradient-preset") for e in effects}
        assert len(links) == 1 and (None in links) == (mode == "independent")
        assert abs(pixels(dst)-before).mean() < .1


def convert_text(tmp, saved, outline):
    doc = ET.parse(saved)
    before = pixels(saved)
    oid = outline.get("id")
    for selection in ("letters", oid+",letters", "letters,"+oid, "group"):
        src = saved
        if selection == "group":
            # A file created before generated outlines had a role marker.
            root = doc.getroot()
            group = ET.SubElement(root, SVG+"g", id="group")
            group.append(root.find(SVG+"text"))
            old = root.find(SVG+"path")
            old.attrib.pop("powergradient-text-stroke")
            group.append(old)
            src = tmp/"legacy.svg"
            doc.write(src)
        dst = tmp/f"converted-{selection}.svg"
        run(NATIVE, src, f"--actions=select-by-id:{selection};object-to-path", "-o", dst)
        converted = ET.parse(dst)
        path, = converted.iter(SVG+"path")
        assert path.get("id") == "letters" and path.get("aria-label") == "B8i"
        assert path.get("transform") == "translate(30,5)" and path.get(INK+"original-d")
        assert "fill:#184050" in path.get("style") and "stroke-width:7.5" in path.get("style")
        assert converted.find(".//"+SVG+"text") is None
        assert converted.find(".//*[@effect='clone_original']") is None
        effect = path.get(INK+"path-effect")
        assert effect == outline.get(INK+"path-effect").split(";")[1]
        assert converted.find(f".//*[@id='{effect[1:]}']").get("powergradient-preset")
        assert abs(pixels(dst)-before).mean() < .1

    # A user-made Clone Original with the same stack is not a companion.
    old.set(INK+"label", "Another object")
    doc.write(src)
    run(NATIVE, src, "--actions=select-by-id:letters;object-to-path", "-o", dst)
    user_path = ET.parse(dst).find(f".//*[@id='{oid}']")
    assert user_path.get(INK+"path-effect") == outline.get(INK+"path-effect")


def batched_overlap(tmp):
    # Repeating a translucent stroke across batches must neither darken it
    # nor change the silhouette. The 34-loop version exceeded 256k samples.
    loop = "M22 68 C22 7 125 7 125 68 S22 130 22 68 Z"
    images = []
    for count in (1, 34):
        root, _ = page()
        ET.SubElement(root, SVG+"path", id="loops", d=loop*count,
                      style="fill:none;stroke:#101828;stroke-width:12;stroke-opacity:0.55")
        src, live = tmp/"loops.svg", tmp/f"loops-{count}.svg"
        ET.ElementTree(root).write(src)
        command = "select-by-id:loops;power-gradient-studio:material-independent f01;power-gradient-studio:find"
        assert "No Power Gradient fallbacks" in run(NATIVE, src, "--actions="+command, "-o", live)
        images.append(pixels(live))
    assert images[0][:, :, 3].max() == 140
    assert np.array_equal(*images)


def batched_text(tmp):
    # F01 on this font used to fall back after nine Bs. Every B has three
    # contours. Keep one outline, one linked preset and all the counters.
    root, _ = page()
    root.set("width", "990")
    root.set("height", "82")
    text = ET.SubElement(root, SVG+"text", id="letters", x="10", y="65",
                         style="font-family:DejaVu Sans;font-weight:bold;font-size:60px;"
                               "fill:#202342;stroke:#111111;stroke-width:4")
    text.text = "B"*20
    src, live, nodes = (tmp/name for name in ("long.svg", "live.svg", "nodes.svg"))
    ET.ElementTree(root).write(src)
    command = "select-by-id:letters;power-gradient-studio:material-linked f01;power-gradient-studio:find"
    assert "No Power Gradient fallbacks" in run(NATIVE, src, "--actions="+command, "-o", live)
    doc = ET.parse(live)
    original, = doc.iter(SVG+"text")
    outline, = doc.iter(SVG+"path")
    assert original.text == text.text and outline.get("powergradient-text-stroke") == "true"
    clone, effect = outline.get(INK+"path-effect").split(";")
    assert doc.find(f".//*[@id='{clone[1:]}']").get("linkeditem") == "#letters"
    assert doc.find(f".//*[@id='{effect[1:]}']").get("powergradient-preset")
    image = pixels(live)
    # Check highlight and fill all the way into the last batch.
    for column in np.array_split(image[:, 10:925], 20, axis=1):
        assert (column[:, :, 0] > 160).sum() > 30
        assert (column[:, :, 0] == 32).sum() > 100
    command = "select-by-id:letters;object-to-path;power-gradient-studio:find"
    assert "No Power Gradient fallbacks" in run(NATIVE, live, "--actions="+command, "-o", nodes)
    result = ET.parse(nodes)
    path, = result.iter(SVG+"path")
    assert path.get(INK+"path-effect") == effect and path.get(INK+"original-d")
    assert result.find(".//*[@effect='clone_original']") is None
    assert result.find(".//"+SVG+"text") is None
    assert abs(pixels(nodes)-image).mean() < .1


def text_stroke(tmp):
    root, _ = page()
    text = ET.SubElement(root, SVG+"text", id="letters", x="0", y="132", transform="translate(30,5)",
                         style="font-family:DejaVu Sans;font-size:150px;font-weight:bold;fill:#184050;paint-order:markers stroke fill")
    text.text = "B8i"
    src = tmp/"type.svg"
    ET.ElementTree(root).write(src)
    original = pixels(src)
    for convert in (False, True):
        saved = tmp/f"type-{convert}.svg"
        actions = "select-by-id:letters;"
        if convert:
            actions += "object-to-path;"
        result = run(NATIVE, src, "--actions="+actions+"power-gradient-studio:material-linked f01", "-o", saved)
        assert "Applied linked preset · 1" in result, result
        doc = ET.parse(saved)
        outline, = doc.iter(SVG+"path")
        assert outline.get("transform") == "translate(30,5)"
        stack = [doc.find(f".//*[@id='{ref[1:]}']") for ref in outline.get(INK+"path-effect").split(";")]
        assert stack[-1].get("effect") == "powergradient"
        if not convert:
            assert doc.find(SVG+"text").text == "B8i"
            assert stack[0].get("effect") == "clone_original" and stack[0].get("linkeditem") == "#letters"
            assert "fill:none" in outline.get("style")
            convert_text(tmp, saved, outline)
        image = pixels(saved)
        for x in [30, 145, 250]:
            assert (image[:, x:x+90, 0] > 100).sum() > 50
        assert (image[:, :, 3] >= original[:, :, 3]-2).all()


if __name__ == "__main__":
    with TemporaryDirectory() as folder:
        tmp = Path(folder)
        mappings(tmp)
        bevels(tmp)
        curved_joins(tmp)
        acute_joins(tmp)
        native_shapes(tmp)
        replace_text_stroke(tmp)
        for variable in (False, True):
            roundtrip(tmp, variable)
        text_stroke(tmp)
        batched_text(tmp)
        batched_overlap(tmp)
    print("Compound mappings, corner bevels, PowerStroke, native shapes, text, reopening and both vector exports passed")
