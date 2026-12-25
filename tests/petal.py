"""Compare live paint with an edited center strip and a hidden Power Gradient.

Run with --baseline for the affected renderer. Without it, require both cases to work.
Pass --inkscape PATH to test a development executable in a temporary profile.
"""
import argparse
from io import BytesIO
import os
from pathlib import Path
import subprocess
import tempfile
from xml.etree import ElementTree as ET

from PIL import Image, ImageChops

HERE = Path(__file__).resolve().parent / 'fixtures' / 'petal'
ET.register_namespace('', 'http://www.w3.org/2000/svg')
ET.register_namespace('inkscape', 'http://www.inkscape.org/namespaces/inkscape')


def run(exe, env, *args, data=None):
    p = subprocess.run([*exe, *args], env=env, input=data, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, timeout=60)
    if p.returncode or b'Opening stock Inkscape' in p.stderr:
        raise RuntimeError(p.stderr.decode(errors='replace'))
    return p.stdout


def render(exe, env, root):
    png = run(exe, env, '--pipe', '--export-type=png', '--export-filename=-',
              '--export-width=1200', data=ET.tostring(root, encoding='utf-8'))
    return Image.open(BytesIO(png)).convert('RGBA')


def count(a, b):
    assert a.size == b.size
    # Compare visible colors, ignoring RGB in fully transparent pixels.
    def visible(im):
        return Image.alpha_composite(Image.new('RGBA', im.size, 'white'), im).convert('RGB')
    r, g, blue = ImageChops.difference(visible(a), visible(b)).split()
    delta = ImageChops.lighter(ImageChops.lighter(r, g), blue)
    return sum(delta.histogram()[1:])


def test(exe, env, name, baseline):
    file = HERE / (name + '.svg')
    original = ET.parse(file).getroot()
    edited = ET.parse(file).getroot()
    hidden = ET.parse(file).getroot()
    key = 'water-lily-left-petals-porcelain'
    for stop in edited.find(f".//*[@id='{key}C']"):
        stop.set('style', 'stop-color:#00ff00;stop-opacity:1')
    # Keep the PowerStroke, including its outline, in the ordinary-paint control.
    hidden.find(f".//*[@id='{key}-light']").set('is_visible', 'false')
    live, green, plain = [render(exe, env, svg) for svg in (original, edited, hidden)]
    assert live.getchannel('A').getbbox(), 'Empty render'
    assert live.getchannel('A').tobytes() == green.getchannel('A').tobytes(), 'Color edit changed coverage'
    a, b = count(live, green), count(live, plain)
    print(f'{name}.svg  changed pixels vs green center = {a}, vs ordinary paint = {b}')
    return (a == b == 0) if baseline and name == 'petal' else (min(a, b) > 1000)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--inkscape', type=Path)
    parser.add_argument('--baseline', action='store_true')
    args = parser.parse_args()
    exe = [str(args.inkscape.resolve())] if args.inkscape else [
        str(Path.home() / '.local/lib/inkscape-power-gradient/power-gradient'), 'run']
    with tempfile.TemporaryDirectory() as tmp:
        env = os.environ.copy()
        for name in ('DISPLAY', 'WAYLAND_DISPLAY', 'DBUS_SESSION_BUS_ADDRESS'):
            env.pop(name, None)
        for name in ('INKSCAPE_PROFILE_DIR', 'XDG_CONFIG_HOME', 'XDG_CACHE_HOME', 'XDG_DATA_HOME'):
            folder = Path(tmp) / name
            folder.mkdir()
            env[name] = str(folder)
        if b'power-gradient-flatten-mesh' not in run(exe, env, '--action-list'):
            raise SystemExit('A Power Gradient build is required.')
        results = [test(exe, env, name, args.baseline) for name in ('petal', 'control')]
        if not all(results):
            raise SystemExit('Unexpected response. Inspect the counts and renderer.')


if __name__ == '__main__':
    main()
