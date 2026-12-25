"""Independent, editable two-node tufts. No source artwork is used."""
from copy import deepcopy
from lxml import etree as ET

from examples import ROOT, SVG, INK, examples
from closed import EIGHT

PROFILE = examples().find(f".//{INK}path-effect[@id='alongLPE']")
LEFT = [(0, "#872b39"), (.34, "#ffae45"), (1, "#fff5ae")]
CENTER = [(0, "#390e22"), (.14, "#84242d"), (.35, "#d46524"), (.48, "#ffc269"),
          (.64, "#cc4a1a"), (.89, "#f88c28"), (1, "#ffe791")]
RIGHT = [(0, "#260c25"), (1, "#940e35")]
SPINE = "M24,160 C116,-110 240,319 422,32"
FUR = "M24,160 C128,-74 204,176 422,32"
HARD = [(0, "#ffeeaf", .15), (.3, "#ffac29", 1), (.52, "#fff0c1", 1),
        (.52, "#db497d", .85), (.81, "#ca3353", 1), (1, "#ffad4b", .1)]


def add_ramp(defs, name, stops):
    gradient = ET.SubElement(defs, SVG+"linearGradient", id=name,
                             gradientUnits="userSpaceOnUse", x1="24", y1="90", x2="422", y2="90")
    for offset, color, *alpha in stops:
        ET.SubElement(gradient, SVG+"stop", offset=str(offset),
                      style=f"stop-color:{color};stop-opacity:{alpha[0] if alpha else 1}")
    return gradient


def tuft(defs, parent, key, mode, d=SPINE, center=None, right=None, left=LEFT, link="independent",
         width=".21,23 | .48,43 | .76,25", transform=None, smooth=False):
    """Use the existing PowerStroke profile settings with a new synthetic spine."""
    add_ramp(defs, key+"Left", left)
    stack = []
    if width:
        ps = deepcopy(PROFILE)
        ps.set("id", key+"Profile")
        ps.set("offset_points", width)
        defs.append(ps)
        stack.append("#"+key+"Profile")
    effect = ET.SubElement(defs, INK+"path-effect", id=key+"Paint", effect="powergradient",
                           mapping=mode, is_visible="true", reverse="false", lpeversion="1")
    if smooth:
        effect.set("smooth_shading", "true")
    if right:
        add_ramp(defs, key+"Right", right)
        effect.set("powergradient-right", "#"+key+"Right")
    if center:
        add_ramp(defs, key+"Center", center)
        effect.set("powergradient-center", "#"+key+"Center")
        effect.set("use_center", "true")
        effect.set("edge_source", link)
    style = (f"fill:url(#{key}Left);stroke:none" if width else
             f"fill:none;stroke:url(#{key}Left);stroke-width:56;stroke-linecap:round")
    path = ET.SubElement(parent, SVG+"path", id=key, style=style)
    if transform:
        path.set("transform", transform)
    path.set(INK+"original-d", d)
    path.set(INK+"path-effect", ";".join(stack+["#"+key+"Paint"]))
    if not width:
        path.set("d", d)
    return path


def parallel():
    root = ET.Element(SVG+"svg", nsmap={None: SVG[1:-1], "inkscape": INK[1:-1]},
                      width="1500", height="1060", viewBox="0 0 1500 1060")
    defs = ET.SubElement(root, SVG+"defs")
    paper = ET.SubElement(root, SVG+"rect", width="1500", height="1060", fill="#19151e")
    paper.set("{http://sodipodi.sourceforge.net/DTD/sodipodi-0.dtd}insensitive", "true")

    def label(x, y, text, size=19, color="#c2b7bd", bold=False):
        ET.SubElement(root, SVG+"text", x=str(x), y=str(y), fill=color,
                      style=f"font-family:DejaVu Sans;font-size:{size}px;font-weight:{700 if bold else 400}").text = text

    label(50, 57, "Power Gradient", 35, "#fff3de", True)
    label(50, 92, "One editable stroke per sample   /   Follow the gold highlight through each bend")
    label(1205, 54, "INKSCAPE    /    1.4.4", 18, "#f9ae68", True)
    samples = [
        ("Along the path", "One ramp from root to tip", dict(mode="along")),
        ("Center to both edges", "One mirrored ramp", dict(mode="center")),
        ("Edge to edge", "One ramp across the width", dict(mode="across")),
        ("Two parallel gradients", "3 left stops   /   2 right stops", dict(right=RIGHT)),
        ("Three parallel gradients", "3 left   /   7 center   /   2 right", dict(center=CENTER, right=RIGHT)),
        ("Shared edge light", "Use left for both   /   7 center stops", dict(center=CENTER, right=RIGHT, link="left")),
        ("Copper tuft", "Two nodes   /   Smooth shading", dict(center=CENTER, right=RIGHT, d=FUR, smooth=True,
                                                          width=".18,20 | .4,49 | .79,20")),
        ("Hard stop and transparency", "Only the center changes at 52%", dict(center=HARD, right=RIGHT, width=None, smooth=True)),
        ("Closed crossing", "Later pass on top   /   ordinary stroke", dict(center=CENTER, right=RIGHT,
                                                                           d=EIGHT, width=None)),
    ]
    for i, (title, note, kwargs) in enumerate(samples):
        x, y = 50 + i%3*480, 128 + i//3*310
        ET.SubElement(root, SVG+"path", d=f"M{x},{y}h440", stroke="#544552")
        label(x, y+42, title, 25, "#fff3de", True)
        label(x, y+75, note, 18)
        tr = f"translate({x},{y+99})" if i != 8 else f"translate({x+214},{y+186}) scale(.66)"
        tuft(defs, root, f"sample{i+1}", kwargs.pop("mode", "parallel"), transform=tr, **kwargs)
    return root


def stress(smooth):
    root = ET.Element(SVG+"svg", nsmap={None: SVG[1:-1], "inkscape": INK[1:-1]},
                      width="1600", height="1000")
    defs = ET.SubElement(root, SVG+"defs")
    for i in range(1000):
        tuft(defs, root, f"tuft{i}", "parallel", d=FUR, center=CENTER, right=RIGHT, smooth=smooth,
             transform=f"translate({(i%25)*64},{(i//25)*25}) scale(.14)")
    return root


if __name__ == "__main__":
    from argparse import ArgumentParser

    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--stress", action="store_true", help="Also generate 1,000 independent tufts")
    args = parser.parse_args()
    (ROOT/"build").mkdir(exist_ok=True)
    ET.ElementTree(parallel()).write(ROOT/"build/Parallel.svg", encoding="utf-8", pretty_print=True)
    if args.stress:
        for smooth, name in ((False, "stress"), (True, "stress-smooth")):
            ET.ElementTree(stress(smooth)).write(ROOT/f"build/{name}.svg", encoding="utf-8")
