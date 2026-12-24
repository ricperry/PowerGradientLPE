"""A circular path with its first node at twelve o'clock, drawn clockwise."""
from copy import deepcopy
from lxml import etree as ET
from examples import ROOT, SVG, INK, examples

CIRCLE = ("M 0,-126 C 69.588,-126 126,-69.588 126,0 "
          "S 69.588,126 0,126 -126,69.588 -126,0 -69.588,-126 0,-126 Z")


EIGHT = ("M -165,0 C -165,-178 -75,-90 0,0 S 165,178 165,0 "
         "75,-90 0,0 -165,178 -165,0 Z")


def closed(crossing=False):
    source = examples()
    root = ET.Element(SVG + "svg", nsmap=source.nsmap, width="1440", height="900",
                      viewBox="0 0 1440 900")
    defs = ET.SubElement(root, SVG + "defs")
    view = deepcopy(source[-1])
    view.set(INK + "cx", "720")
    view.set(INK + "cy", "450")
    view.set(INK + "zoom", "0.67")
    root.append(view)
    for name in ("alongRamp", "acrossRamp"):
        defs.append(deepcopy(source.find(f".//{SVG}linearGradient[@id='{name}']")))
    loop = deepcopy(defs[0])
    loop.set("id", "loopRamp")
    loop[-1].set("style", loop[0].get("style"))
    defs.append(loop)

    def label(x, y, text, size=17, color="#52667b"):
        item = ET.SubElement(root, SVG + "text", x=str(x), y=str(y), fill=color,
                             style=f"font-family:DejaVu Sans;font-weight:bold;font-size:{size}px")
        item.text = text

    ET.SubElement(root, SVG + "rect", id="paper", width="1440", height="900", fill="#f8fafb",
                  **{"{http://sodipodi.sourceforge.net/DTD/sodipodi-0.dtd}insensitive": "true"})
    label(55, 47, "POWER GRADIENT    /    " + ("FIGURE EIGHT" if crossing else "CLOSED STROKES"))
    spine = EIGHT if crossing else CIRCLE
    ET.SubElement(root, SVG + "path", d="M55,69 H1385", stroke="#cad5dd")
    for col, (mode, title) in enumerate((("along", "Along the path"), ("center", "Center to both edges"),
                                         ("across", "Edge to edge"))):
        x = 270 + 450*col
        label(x-172, 119, title, 27, "#182538")
        for variable, y in ((False, 332), (True, 719)):
            key = mode + ("Variable" if variable else "Ordinary")
            ramp = ("loopRamp" if variable else "alongRamp") if not col else "acrossRamp"
            stack = []
            if variable:
                ps = deepcopy(source.find(f".//{INK}path-effect[@id='alongLPE']"))
                ps.set("offset_points", "0,18 | 0.9,45 | 2,20 | 3.1,40")
                ps.set("id", key + "Width")
                defs.append(ps)
                stack.append("#" + key + "Width")
            ET.SubElement(defs, INK + "path-effect", id=key + "Paint", effect="powergradient",
                          mapping=mode, is_visible="true", lpeversion="1", reverse="false")
            stack.append("#" + key + "Paint")
            style = f"stroke:none;fill:url(#{ramp})" if variable else f"fill:#e4ebf1;stroke-width:54;stroke:url(#{ramp})"
            path = ET.SubElement(root, SVG + "path", id=key, style=style, transform=f"translate({x},{y})")
            path.set(INK + "original-d", spine)
            path.set(INK + "path-effect", ";".join(stack))
            if not variable:
                path.set("d", spine)
            label(x-172, y-171, "POWERSTROKE" if variable else "ORDINARY STROKE")
    return root


if __name__ == "__main__":
    for name, crossing in [("Closed", False), ("FigureEight", True)]:
        ET.ElementTree(closed(crossing)).write(ROOT / f"build/{name}.svg", encoding="utf-8", pretty_print=True)
