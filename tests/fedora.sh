#!/usr/bin/env bash
# Exercise the extracted package, never the current desktop profile.
set -euo pipefail
cd "$(dirname "$0")/.."
name=PowerGradient-1.4.4-5.fc45.x86_64
testdir=$(mktemp -d "$PWD/build/fedora-test.XXXXXX")
echo "Testing in $testdir"
export HOME="$testdir/home"
export XDG_DATA_HOME="$HOME/.local/share" XDG_CONFIG_HOME="$HOME/.config" XDG_CACHE_HOME="$HOME/.cache"
export XDG_RUNTIME_DIR="$testdir/runtime" GIO_USE_VFS=local
unset INKSCAPE_PROFILE_DIR DISPLAY WAYLAND_DISPLAY WAYLAND_SOCKET DBUS_SESSION_BUS_ADDRESS
mkdir -m700 -p "$XDG_RUNTIME_DIR" "$XDG_DATA_HOME" "$XDG_CONFIG_HOME/inkscape"
sha256sum -c "build/$name.tar.xz.sha256"
tar -xf "build/$name.tar.xz" -C "$testdir"
manager=$testdir/$name/power-gradient
app=$HOME/.local/lib/inkscape-power-gradient/power-gradient
entry=$XDG_DATA_HOME/applications/org.inkscape.Inkscape.desktop
prefs=$XDG_CONFIG_HOME/inkscape/preferences.xml
recent=$XDG_DATA_HOME/recently-used.xbel
/usr/bin/inkscape --action-list | sort >"$testdir/stock"
printf '<xbel version="1.0"/>\n' >"$recent"
sha256sum "$prefs" "$recent" >"$testdir/profile"
"$manager" install
desktop-file-validate "$entry"
sha256sum -c "$testdir/profile"
if "$manager" install; then exit 1; fi
"$app" status
"$app" run --action-list | sort >"$testdir/new"
diff -u "$testdir/stock" <(grep -Ev '^power-gradient-(studio|flatten(-mesh(-compact|-maximum)?)?):' "$testdir/new")
grep '^power-gradient-studio:' "$testdir/new"
grep '^power-gradient-flatten:' "$testdir/new"
for suffix in '' -compact -maximum; do
    grep "^power-gradient-flatten-mesh$suffix:" "$testdir/new"
done
for arg in --user-data-directory --system-data-directory; do
    test "$(/usr/bin/inkscape "$arg")" = "$("$app" run "$arg")"
done
cat >"$testdir/input.svg" <<'SVG'
<svg xmlns="http://www.w3.org/2000/svg" width="80" height="80"><circle cx="40" cy="40" r="32" fill="blue"/></svg>
SVG
"$app" run "$testdir/input.svg" -o "$testdir/test.pdf"
"$app" run "$testdir/test.pdf" -o "$testdir/import.png"
python3 -c 'from PIL import Image; import sys; assert Image.open(sys.argv[1]).convert("RGB").getpixel((40,40)) == (0,0,255)' "$testdir/import.png"
cat >"$testdir/inkscape" <<'SH'
#!/usr/bin/env bash
exec "$HOME/.local/lib/inkscape-power-gradient/power-gradient" run "$@"
SH
chmod +x "$testdir/inkscape"
python3 tests/glint.py --inkscape "$testdir/inkscape"
cmp examples/Orbit.svg "$testdir/$name/Orbit.svg"
"$app" run "$testdir/$name/Orbit.svg" \
    --actions='select-by-id:word,circle,star,rectangle,spiral;object-to-path;power-gradient-studio:find' \
    -o "$testdir/orbit.svg" >"$testdir/orbit.log"
grep 'No Power Gradient fallbacks' "$testdir/orbit.log"
python3 - "$testdir/orbit.svg" <<'PY'
import sys
from xml.etree import ElementTree as ET

doc = ET.parse(sys.argv[1])
ink = "{http://www.inkscape.org/namespaces/inkscape}"
objects = {node.get("id"): node for node in doc.iter() if node.get("id")}
assert doc.find(".//*[@effect='clone_original']") is None
for name in ("word", "circle", "star", "rectangle", "spiral", "waves"):
    path = objects[name]
    assert path.tag == "{http://www.w3.org/2000/svg}path" and path.get(ink + "original-d"), name
    assert path.get("{http://sodipodi.sourceforge.net/DTD/sodipodi-0.dtd}type") is None, name
    effect = objects[path.get(ink + "path-effect").removeprefix("#")]
    assert effect.get("effect") == "powergradient", name
    if name != "waves":
        assert effect.get("powergradient-preset").removeprefix("#") in objects, name
PY
cmp examples/Materials.svg "$testdir/$name/Materials.svg"
"$app" run "$testdir/$name/Materials.svg" \
    --actions='select-by-id:f01-taper,f01-bar;power-gradient-studio:material-linked m03;power-gradient-studio:find' \
    -o "$testdir/materials.svg" >"$testdir/materials.log"
grep 'Applied linked preset · 2' "$testdir/materials.log"
grep 'No Power Gradient fallbacks' "$testdir/materials.log"
test "$(grep -c 'preset_name="M03 Polished gold"' "$testdir/materials.svg")" = 2
PYTHONPATH=tests python3 - "$testdir" <<'PY'
import sys
from pathlib import Path
import verify as v
v.OUT = Path(sys.argv[1])
v.NATIVE = v.OUT / "inkscape"
# Import after selecting the isolated installation so the batch tests use it too.
import compound
compound.batched_text(v.OUT)
compound.batched_overlap(v.OUT)
print("Batched text, conversion and translucent overlaps passed")
v.uneven_stops()
v.powerstroke_opacity()
v.mesh_quality()
v.parallel_gradients()
v.verify("FigureEight", v.closed(True))
v.verify("Closed", v.closed())
v.verify("PowerGradient", v.examples())
PY
sha256sum "$prefs" "$recent" >"$testdir/profile"
mv "${app%/*}/SHA256SUMS" "$testdir/sums"
"$app" run --action-list 2>"$testdir/warning" | sort >"$testdir/fallback"
grep 'Opening stock' "$testdir/warning"
cmp "$testdir/stock" "$testdir/fallback"
mv "$testdir/sums" "${app%/*}/SHA256SUMS"
cp "$entry" "$testdir/original"
echo '# Local edit' >>"$entry"
if "$app" remove; then exit 1; fi
grep 'Local edit' "$entry"
cp "$testdir/original" "$entry"
sha256sum "$prefs" "$recent" >"$testdir/profile"
"$app" remove
test ! -e "$entry"
test ! -e "${app%/*}"
sha256sum -c "$testdir/profile"
echo "Fedora package checks passed"
