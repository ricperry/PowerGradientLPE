"""Check real Export dialog outputs from the Materials.svg page at 96 dpi."""
import argparse
import re
import subprocess
from pathlib import Path

from lxml import etree as ET
from PIL import Image, ImageChops, ImageStat

SVG = "{http://www.w3.org/2000/svg}"
INK = "{http://www.inkscape.org/namespaces/inkscape}"
ROOT = Path(__file__).resolve().parents[1]


def paths(file):
    tree = ET.parse(file)
    definitions = {n.get("id") for n in tree.iter(INK+"path-effect") if n.get("effect") == "powergradient"}
    return {n.get("id") for n in tree.iter(SVG+"path")
            if any(ref[1:] in definitions for ref in n.get(INK+"path-effect", "").split(";"))}


def verify_svg(file, expected, mesh):
    tree = ET.parse(file)
    nodes = tree.findall(".//*[@id]")
    index = {n.get("id"): n for n in nodes}
    assert len(index) == len(nodes), "duplicate ID"
    assert "powergradient" not in file.read_text().lower()
    assert not list(tree.iter(SVG+"image"))
    assert len(list(tree.iter(SVG+"meshgradient"))) == (len(expected) if mesh else 0)
    if not mesh:
        assert not list(tree.iter(INK+"path-effect"))
        assert tree.find(f".//{SVG}g[@shape-rendering='crispEdges']") is not None
    for key in expected:
        group = index[key]
        assert group.tag == SVG+"g", key
        assert group.find(".//"+SVG+("meshgradient" if mesh else "clipPath")) is not None, key
        assert group.find(".//"+SVG+"path") is not None, key
    for node in tree.iter():
        for attr, value in node.items():
            for ref in re.findall(r"url\(#([^)]+)\)", value):
                assert ref in index, ref
            if ET.QName(attr).localname == "href" and value.startswith("#"):
                assert value[1:] in index, value
    print(file.name, len(expected), "converted paths,", file.stat().st_size, "bytes")


def check_render(file, limit):
    reference = Image.open(ROOT/"docs/images/Materials.png").convert("RGB").reduce(2)
    actual = Image.open(file).convert("RGB")
    assert actual.size == reference.size
    diff = ImageChops.difference(reference, actual)
    # The translucent Ember sample formerly had a comb of dark vertical seams.
    ember = diff.crop((854, 2390, 1224, 2592))
    errors = [sum(ImageStat.Stat(region).mean)/3 for region in (diff, ember)]
    print(file.name, "mean absolute RGB error, page and Ember", errors)
    assert max(errors) < limit, errors


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("master", type=Path)
    parser.add_argument("--browser", type=Path, help="Plain SVG screenshot at 1680 by 2670")
    parser.add_argument("--stock", type=Path, help="stock Inkscape PNG of the mesh SVG")
    args = parser.parse_args()
    master = args.master
    expected = paths(ROOT/"examples/Materials.svg")
    assert len(expected) == 66 and paths(master) == expected
    for suffix in ("plain", "mesh"):
        verify_svg(master.with_name(master.stem+"-"+suffix+".svg"), expected, suffix == "mesh")
    pdf = master.with_suffix(".pdf")
    rows = subprocess.check_output(["pdfimages", "-list", pdf], text=True).splitlines()[2:]
    for kind in ("image", "smask"):
        assert sum(row.split()[2] == kind for row in rows) == len(expected), kind
    assert "Materials" in subprocess.check_output(["pdftotext", pdf, "-"], text=True)
    check_render(master.with_suffix(".png"), 3)
    for proof in (args.browser, args.stock):
        if proof:
            check_render(proof, 2)
