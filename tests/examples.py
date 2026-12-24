"""Make a native test document from the supplied prototype without its baked meshes."""
from copy import deepcopy
from pathlib import Path
from lxml import etree as ET

ROOT = Path(__file__).resolve().parents[1]
SVG = "{http://www.w3.org/2000/svg}"
INK = "{http://www.inkscape.org/namespaces/inkscape}"


def examples():
    root = ET.parse(ROOT / "Prototype/Examples.svg").getroot()
    defs = root.find(SVG + "defs")
    for mesh in defs.findall(SVG + "meshgradient"):
        defs.remove(mesh)
    root.set("width", "1895")
    root.set("viewBox", "0 0 1895 800")
    root.find("*[@id='paper']").set("width", "1895")
    root.find("*[@id='rule']").set("width", "1785")
    root.find(SVG + "text").text = "INKSCAPE    /    POWER GRADIENT"
    # Copy the last column with independent width handles and gradient stops.
    for key in ("acrossRamp", "acrossLPE"):
        copy = deepcopy(defs.find(f"*[@id='{key}']"))
        copy.set("id", key.replace("across", "edge"))
        defs.append(copy)
    for elem in [root.find("*[@id='divider']"), *root[-6:]]:
        copy = deepcopy(elem)
        for key, value in copy.items():
            copy.set(key, value.replace("across", "edge").replace("divider", "divider2"))
        if copy.text == "Center to both edges":
            copy.text = "Edge to edge"
        if "x" in copy.attrib:
            copy.set("x", str(int(copy.get("x")) + 615))
        else:
            copy.set("transform", "translate(615,0) " + copy.get("transform"))
        root.append(copy)
    view = ET.SubElement(root, "{http://sodipodi.sourceforge.net/DTD/sodipodi-0.dtd}namedview",
                         nsmap={"sodipodi": "http://sodipodi.sourceforge.net/DTD/sodipodi-0.dtd"})
    for attr, value in (("zoom", "0.5"), ("cx", "947.5"), ("cy", "400")):
        view.set(INK + attr, value)
    for prefix, mode in (("along", "along"), ("across", "center"), ("edge", "across")):
        for kind in ("Ordinary", "Variable"):
            key = prefix + kind
            path = root.find(f".//{SVG}path[@id='{key}']")
            effect = "pg" + key
            ET.SubElement(defs, INK + "path-effect", id=effect, effect="powergradient",
                          mapping=mode, is_visible="true", lpeversion="1", reverse="false")
            if kind == "Ordinary":
                path.set(INK + "original-d", path.get("d"))
            paint = "fill" if kind == "Variable" else "stroke"
            path.set("style", path.get("style").rsplit(";", 1)[0] + f";{paint}:url(#{prefix}Ramp)")
            refs = path.get(INK + "path-effect")
            path.set(INK + "path-effect", (refs + ";" if refs else "") + "#" + effect)
    return root


if __name__ == "__main__":
    ET.ElementTree(examples()).write(ROOT / "build/PowerGradient.svg", encoding="utf-8", pretty_print=True)
