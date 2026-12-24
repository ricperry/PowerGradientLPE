# Power Gradient for Inkscape

Power Gradient is a C++ Live Path Effect that bends a linear gradient along a stroke or across its width. Edit stops with Inkscape’s Gradient tool, reshape the path with the Node tool, or drag a PowerStroke width handle. The paint follows each edit.

> **To the Inkscape maintainers**
>
> I invite you to incorporate Power Gradient into Inkscape’s main codebase if you think it would be a good fit. Please feel free to adapt the implementation to Inkscape’s needs.

| Stock Inkscape 1.4.4 · Linear gradient | Power Gradient · Along the path |
| --- | --- |
| ![All three passes of a tapered stroke repeat the same orange-to-teal gradient from left to right.](docs/images/turns-stock.png) | ![Orange starts at the upper tip, becomes pink around the first turn, then purple and blue before reaching teal at the lower tip.](docs/images/turns-live.png) |

Look down the middle of the [three-pass PowerStroke](examples/PowerGradient.svg). A horizontal linear gradient gives all three passes the same color at the same horizontal position. **Along the path** measures distance from the first node to the last, so the colors travel around both turns. A stop at 28% stays 28% of the way along the curve, even when the nodes are unevenly spaced.

**Development build** · This repository patches [Inkscape 1.4.4](https://inkscape.org/release/inkscape-1.4.4/). The live effect requires a [local build](#build-and-run). [Flatten](#share-as-standard-svg) produces standard SVG groups that open in stock Inkscape.

## Across the stroke

| Stock linear gradient | Center to both edges | Edge to edge |
| --- | --- | --- |
| ![A wavy stroke changes from mint at the left to navy at the right.](docs/images/width-stock.png) | ![A narrow mint highlight follows the center of the wave, with navy along both edges.](docs/images/width-live.png) | ![The upper edge stays mint and the lower edge stays navy around each bend.](docs/images/edge-live.png) |

**Center to both edges** mirrors the stops on either side of the centerline. **Edge to edge** runs the full gradient across the stroke once. Both modes follow the local width, including PowerStroke tapers. Use **Reverse colors** to swap the ends of the gradient while keeping the path direction.

## Closed paths and crossings

| Stock linear gradient | Power Gradient |
| --- | --- |
| ![A ring shaded from orange at the left to teal at the right.](docs/images/loop-stock.png) | ![Colors travel clockwise around the ring, meeting at the top. The pale interior stays unchanged.](docs/images/loop-live.png) |
| ![A variable-width figure eight with a horizontal mint-to-navy gradient.](docs/images/crossing-stock.png) | ![A mint highlight tracks the width of the figure eight. The rising diagonal passes above the falling diagonal.](docs/images/crossing-live.png) |

- **[Closed stroke](examples/Closed.svg)** · The gradient includes the closing segment. The ring shows the seam at the first node, at twelve o’clock. Match the endpoint colors for a continuous loop. The interior fill stays independent.
- **[Figure eight](examples/FigureEight.svg)** · The later pass draws over the earlier one. Each pass carries its own colors through the crossing, with no need to split this path by hand.

The comparisons use the same paths, widths, colors and stop offsets in each pair. The [render script](scripts/render-comparisons.py) removes only Power Gradient for the stock rendering, keeping PowerStroke where present. These examples compare the standard linear gradient with the live effect. Inkscape also supports manually constructed mesh gradients.

## Build and run

### Use your existing Fedora profile

On Fedora 45 x86_64 with Inkscape and inkscape-libs 1.4.4-5.fc45, the [private library package](scripts/fedora/README.md) keeps the installed executable, preferences, extensions and recent files. The installer adds a per-user GNOME launcher with the same desktop ID. SVG files already associated with Inkscape use that launcher. Direct calls to `/usr/bin/inkscape` keep using Fedora’s library.

With the Fedora build dependencies installed, build the local package and test it in a disposable profile.

```sh
./scripts/fedora/package.sh
./tests/fedora.sh
```

Follow the [installation and removal instructions](scripts/fedora/README.md) to enable it. If an update breaks compatibility, the launcher falls back to stock Inkscape. Check the Power Gradient row before saving a live master.

### Use a separate development profile

Tested on Fedora 45 x86_64 with Inkscape 1.4.4 installed. The build uses the matching resources in `/usr/share/inkscape`. Install the Inkscape 1.4.4 development dependencies, a C++20 GCC toolchain, CMake, Ninja, Git, curl, tar and xz before building. Required development libraries include GTKmm 3, GLibmm, 2Geom, Boost, GSL, Boehm GC, double-conversion, Potrace, Little CMS, libepoxy, libpng and libxslt.

```sh
git clone https://github.com/ricperry/PowerGradientLPE.git
cd PowerGradientLPE
./scripts/build.sh
./scripts/inkscape.sh
```

The build script verifies the [official source archive](https://inkscape.org/release/inkscape-1.4.4/source/archive/xz/dl/) against its published SHA-256, applies the [integration](inkscape-1.4.4.patch) and [mesh export](inkscape-1.4.4-mesh.patch) patches, and copies the [effect sources](src/) into the extracted tree. It builds under `build/` and leaves the system installation untouched. The development configuration disables optimization, translations, Poppler and ImageMagick integration. Set `JOBS` to change the default of six parallel build jobs.

The launcher uses a separate application ID and preferences directory. With no arguments it opens the first comparison sheet. To open either of the others, run one of the following commands.

```sh
./scripts/inkscape.sh examples/Closed.svg
./scripts/inkscape.sh examples/FigureEight.svg
```

## Apply the effect

1. Select a single open or closed path. In **Fill and Stroke → Stroke paint**, choose a linear gradient. For a variable-width stroke, apply **Power stroke** first and set the linear gradient on its resulting fill.
2. In **Path → Path Effects**, search for **Power Gradient**. Place it last, immediately after Power stroke when using both.
3. Choose a direction. Press **G** to add, recolor or reposition stops. The straight gradient handles control stop spacing. The curve determines where those colors appear.
4. Edit the path with the Node tool. Expand Power stroke to adjust its width handles.

## Share as standard SVG

Keep the editable master in Inkscape SVG. On a copy, open the **▼** menu in the **Power Gradient** row of Path Effects. Both commands replace the live stack with a selectable group, keeping the original object ID. The separate **Path → Flatten** command performs a Boolean operation.

| Command | Result | When to use it |
| --- | --- | --- |
| **Flatten to Mesh** | One path with an editable mesh gradient. An ordinary stroke keeps its centerline and independent fill. A PowerStroke becomes a filled outline. | Continue editing in stock Inkscape. |
| **Flatten to Portable SVG** | Clipped vector paths with standard linear gradients. No mesh, live effect or raster image is required. | Save as **Plain SVG** for browsers and other renderers. |

To edit a mesh, double-click the group, select the path inside and choose the **Mesh** tool. Enable stroke handles for an ordinary stroke or fill handles for a PowerStroke outline. Editing the path after flattening no longer recalculates the gradient. Some SVG viewers omit mesh paint, even in a file saved as Plain SVG.

To flatten one path by ID and leave the others live, run the following command from the project root. Use `power-gradient-flatten` in place of `power-gradient-flatten-mesh` for portable SVG.

```sh
build/native/bin/inkscape examples/FigureEight.svg \
  --actions='select-by-id:alongVariable;power-gradient-flatten-mesh' \
  -o build/one-flattened.svg
```

## Verify and reproduce

The tests use Python 3 with lxml, NumPy, Pillow, PyGObject, Pycairo and librsvg. They expect stock Inkscape 1.4.4 at `/usr/bin/inkscape` and the patched build at `build/native/bin/inkscape`.

```sh
python3 tests/verify.py
python3 scripts/render-comparisons.py
```

The suite renders 18 cases, saves and reopens the live SVGs, checks the flattened groups and their references, and compares stock Inkscape and librsvg renders against the live output. It also checks moved stops and reversal on an unevenly divided path. For each sheet, the suite writes `build/*-flat.svg` for portable output and `build/*-mesh.svg` for mesh output. Stock Inkscape renders, saves and reopens the mesh versions. Tests also cover transparency and coincident stops.

## Implementation and limits

- The LPE keeps the incoming geometry and builds a Cairo mesh from the linear gradient at draw time. The original [Python prototype](Prototype/) generates a saved mesh and requires reapplication after edits.
- For PowerStroke, the effect uses the input centerline and output outline. At crossings it matches opposite edges using width symmetry, tangent alignment and the previous width. Complex crossings, tight bends, cusps and abrupt width changes can still produce artifacts.
- Use one continuous path. Unsupported input or excessive complexity falls back to normal paint. Limits include 256 stops, 4,096 sample points per contour and 32,000 grid vertices. Compound paths, markers, non-scaling strokes, arbitrary effect order and direct PDF export are outside the verified cases.
- **Flatten to Mesh** fits curved patch edges to the live samples. Rows advance along the path to preserve crossing order. Very tight curves can still need many mesh handles.
- **Flatten to Portable SVG** approximates the mesh with overlapping strips. Files can contain hundreds of paths per stroke. Tight bends, crossing boundaries and transparent stops can differ from the live rendering. Check the copy at the intended output size.
- UI checks used a private headless Sway session on Wayland. Physical input and GNOME/Mutter remain unverified.

The native C++ effect and the Inkscape source files modified by the patch carry the [GNU GPL version 2](LICENSES/GPL-2.0.txt) or later.
