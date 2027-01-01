# Power Gradient for Inkscape

[![Sunfire, a turquoise betta with flowing fins that shift from deep blue to copper and gold.](docs/images/Sunfire.png)](examples/Sunfire.svg)

**[Sunfire · Editable SVG](examples/Sunfire.svg)** uses 120 live Power Gradient effects. Open it in [Inkscape with Power Gradient](#install-on-fedora-45) and select **Caudal · 20** in **Layers and Objects**. Drag a gradient stop to move the highlight along the tail or a PowerStroke handle to change the width.

> **[Download Power Gradient v0.4.1 for Fedora 45 x86_64](https://github.com/ricperry/PowerGradientLPE/releases/download/v0.4.1/PowerGradient-1.4.4-5.fc45.x86_64.tar.xz)**<br>
> **No compilation or administrator access required.** Requires Fedora’s `inkscape` and `inkscape-libs` RPMs at `1.4.4-5.fc45`.<br>
> [Installation instructions](#install-on-fedora-45) · [Release notes](https://github.com/ricperry/PowerGradientLPE/releases/tag/v0.4.1) · [SHA256SUMS](https://github.com/ricperry/PowerGradientLPE/releases/download/v0.4.1/SHA256SUMS)

**New in v0.4.1** · Keep long [editable text](#editable-text) and [compound paths](#editable-shapes-and-compound-paths) together. Power Gradient now renders them in [batches of up to 256,000 samples](#text-length-and-character-limits). Open an existing drawing to use the new renderer. No need to reapply the effect.

[Open the editable Orbit example](examples/Orbit.svg) · [Export a copy for sharing](#share-as-standard-svg) · [Use the unfolded editor](#smooth-positions-and-the-unfolded-editor)

[Preview all 28 materials on GitHub](examples/Materials-compat.svg) · [Editable Inkscape SVG](examples/Materials.svg) · [View the full-size Quality PNG](docs/images/Materials.png) · [Download the matching source bundle](https://github.com/ricperry/PowerGradientLPE/releases/download/v0.4.1/PowerGradient-0.4.1-source.tar.xz)

Power Gradient is a Live Path Effect that lets a gradient follow a stroke around bends, through crossings and across changes in width. Edit the stops in **Path Effects** or with the **Gradient tool** (G), then reshape the path or drag a PowerStroke width handle. The shading follows the edit.

| Stock Inkscape 1.4.4 · Linear gradient | Power Gradient · Along the path |
| --- | --- |
| ![The two passes through the loop share the same pink at the crossing.](docs/images/studio/coil-stock.png) | ![The blue-violet part of the loop crosses over the coral part.](docs/images/studio/coil.png) |
| ![A vertical gold band cuts through a variable-width ribbon.](docs/images/studio/signal-stock.png) | ![The gold band turns with the ribbon, with both boundaries perpendicular to the path.](docs/images/studio/signal.png) |

Follow the **loop** from yellow to turquoise. A horizontal gradient assigns the same color to both passes at the crossing. **Along the path** measures distance from the first node, so the later pass can be blue while the earlier one is still coral.

The **gold band** uses a PowerStroke with two stops at 41% and another pair at 59%. The coincident stops give the band sharp borders. Move either pair and the border stays perpendicular to the curve.

[Open the nine editable studies](examples/Studio.svg) after [installing Power Gradient](#install-on-fedora-45). To share your work with someone using stock Inkscape or a browser, [flatten a copy](#share-as-standard-svg).

> **To the Inkscape maintainers**
>
> I invite you to incorporate Power Gradient into Inkscape’s main codebase if you think it would be a good fit. Please feel free to adapt the implementation to Inkscape’s needs.

## Stroke studies

![Nine editable studies. The top row shows three mapping modes on ordinary strokes. The middle row compares three ways to shade a PowerStroke. The bottom row shows a closed rosette, a gold band and a figure eight.](docs/images/studio/gallery.png)

### Across the stroke

| Stock linear gradient | Center to both edges | Edge to edge |
| --- | --- | --- |
| ![The raised bend changes from mint to blue from left to right.](docs/images/studio/tube-stock.png) | ![A mint line follows the center of the entire bend.](docs/images/studio/tube.png) | ![The light runs along one edge of the bend while the opposite edge stays dark.](docs/images/studio/bevel.png) |

The same four stops give two different lighting effects. **Center to both edges** mirrors the gradient on either side of the spine. **Edge to edge** runs it once across the local width. Click the mirror icon above the strip to swap the light and dark sides without reversing the path.

### Parallel gradients

Compare the three ribbons in the middle row of [Studio.svg](examples/Studio.svg). They share one curve design and the same seven width settings. Each ribbon is a separate editable PowerStroke.

- **Two gradients** blends between four stops on the left edge and three on the right. Left and right follow the direction of travel along the path.
- **Three gradients** adds seven centerline stops. The white stop at 32% lights the first crest. Try dragging it toward the second bend while watching the two edges.
- **Shared edges** uses the left gradient on both sides. Under **Edge colors**, choose **Use left for both** or **Use right for both**. Return to **Independent** to recover the hidden gradient. Disabling Centerline preserves its stops and the edge choice for later.

| Stock PowerStroke fill | Parallel gradients | With Smooth shading |
| --- | --- | --- |
| ![The ordinary fill follows a straight turquoise-to-gold gradient.](docs/images/studio/prism-stock.png) | ![A white point and a narrow ridge appear on the ribbon’s blue crest.](docs/images/studio/prism-linear.png) | ![The same white stop produces a rounded highlight across the crest.](docs/images/studio/prism.png) |

Each gradient has its own stop positions, colors and opacity. At each distance along the path, Power Gradient samples the active gradients and blends their colors across the width. **Smooth shading** rounds the highlight without moving the stops. It is off by default. Coincident stops still give a hard transition.

### Closed paths and crossings

| Stock linear gradient | Power Gradient · Along the path |
| --- | --- |
| ![The left and right lobes of a closed rosette are gold.](docs/images/studio/petal-stock.png) | ![Gold flows through coral, pink and violet around the rosette before returning to gold.](docs/images/studio/petal.png) |
| ![The two diagonals of a figure eight merge into a single turquoise crossing.](docs/images/studio/knot-stock.png) | ![The blue diagonal crosses over the gold diagonal.](docs/images/studio/knot.png) |

The **rosette** includes the closing segment in the gradient. Matching the first and last colors hides the seam at the top. The **figure eight** starts at the far right, away from the crossing. The later pass paints over the earlier one.

The [render script](scripts/render-comparisons.py) uses the same path, width and primary gradient for each stock and live pair. It keeps PowerStroke where present. Stock Inkscape renders the ordinary linear gradient. The patched build adds Power Gradient and, in the ribbon example, the extra gradients.

## Install on Fedora 45

The prebuilt package adds a private library and a GNOME launcher for your account. It keeps your preferences, extensions and recent files. You can skip the source build entirely.

**1. Check your Inkscape installation.** Run `rpm -q inkscape inkscape-libs`. Both lines must match exactly.

```text
inkscape-1.4.4-5.fc45.x86_64
inkscape-libs-1.4.4-5.fc45.x86_64
```

This package only works with those Fedora RPMs. Flatpak, Snap and AppImage installations are unsupported.

**2. Download and verify.** The archive name is the same as in earlier releases. Save the [Fedora archive](https://github.com/ricperry/PowerGradientLPE/releases/download/v0.4.1/PowerGradient-1.4.4-5.fc45.x86_64.tar.xz) and [SHA256SUMS](https://github.com/ricperry/PowerGradientLPE/releases/download/v0.4.1/SHA256SUMS) from **v0.4.1** in a new, empty folder. Open a terminal there and run the following command.

```sh
sha256sum --check --ignore-missing SHA256SUMS
```

**3. Install for your account.** Continue only if the archive shows `PowerGradient-1.4.4-5.fc45.x86_64.tar.xz: OK`. Save your work, quit all Inkscape windows and run these commands without `sudo`.

```sh
tar -xf PowerGradient-1.4.4-5.fc45.x86_64.tar.xz &&
cd PowerGradient-1.4.4-5.fc45.x86_64 &&
./power-gradient status
```

**Upgrading from an earlier release?** Once the new package passes the check, remove the old installation with the command below. This keeps your preferences and recent files. Skip this command for a first install.

```sh
~/.local/lib/inkscape-power-gradient/power-gradient remove
```

Install from the new package directory. If the installer reports an existing launcher, keep that file and check which application created it before proceeding.

```sh
./power-gradient install
```

**4. Try it.** Launch Inkscape from GNOME and open a copy of **Materials.svg** from the extracted folder. Select a sample and open **Path → Path Effects**. Expand **Power Gradient presets & checks** and choose **Materials**. Search for `M03` and click **Apply independently** to shade just that path in polished gold. Try [Orbit.svg](examples/Orbit.svg) for lettering, shapes and compound strokes. The archive also includes [Ribbons.svg](examples/Ribbons.svg) for [on-canvas editing](#edit-stops-on-the-canvas) and [Studio.svg](examples/Studio.svg) with nine more examples.

Keep an editable master in Inkscape SVG. Older builds do not understand the extra strips, positions or preset links. [Flatten a copy](#share-as-standard-svg) before sharing with someone using another version.

SVG files already associated with Inkscape use the updated launcher. Running `/usr/bin/inkscape` directly opens stock Inkscape. The launcher also falls back to stock Inkscape if a Fedora update breaks compatibility. Check that Power Gradient is active before saving a live master. See [updates and removal](scripts/fedora/README.md#updates-and-removal).

## Build from source (optional)

### Build the Fedora package

With the Fedora build dependencies installed, build the local package and test it in a disposable profile.

```sh
./scripts/fedora/package.sh
./tests/fedora.sh
```

Follow the [installation and removal instructions](scripts/fedora/README.md) to enable it.

### Use a separate development profile

Tested on Fedora 45 x86_64 with Inkscape 1.4.4 installed. The build uses the matching resources in `/usr/share/inkscape`. Install the Inkscape 1.4.4 development dependencies, a C++20 GCC toolchain, CMake, Ninja, Python 3, glib-compile-resources, Git, curl, tar and xz before building. Required development libraries include GTKmm 3, GLibmm, 2Geom, Boost, GSL, Boehm GC, double-conversion, Potrace, Little CMS, libepoxy, libpng and libxslt.

```sh
git clone https://github.com/ricperry/PowerGradientLPE.git
cd PowerGradientLPE
./scripts/build.sh
./scripts/inkscape.sh
```

The build script verifies the [official source archive](https://inkscape.org/release/inkscape-1.4.4/source/archive/xz/dl/) against its published SHA-256, applies the [integration](inkscape-1.4.4.patch), [mesh export](inkscape-1.4.4-mesh.patch), [parallel editor and resource](inkscape-1.4.4-parallel.patch), [mesh quality](inkscape-1.4.4-quality.patch), [PowerStroke opacity](inkscape-1.4.4-opacity.patch), [strip positions and presets](inkscape-1.4.4-studio.patch), [canvas guides](inkscape-1.4.4-guides.patch), [unfolded editor](inkscape-1.4.4-unfolded.patch), [desktop integration](inkscape-1.4.4-desktop.patch), [document export](inkscape-1.4.4-export.patch), [text selection](inkscape-1.4.4-text.patch), [text conversion](inkscape-1.4.4-convert.patch) and [native shapes](inkscape-1.4.4-shapes.patch) patches, and copies the [effect sources](src/) into the extracted tree. It builds under `build/` and leaves the system installation untouched. The development configuration disables optimization, translations, Poppler and ImageMagick integration. Set `JOBS` to change the default of six parallel build jobs.

The launcher uses a separate application ID and preferences directory. To open the editable studies shown above, run the following command.

```sh
./scripts/inkscape.sh examples/Studio.svg
```

## Apply the effect

![Inkscape’s multicolor effect menu with the pink figure-eight Power Gradient icon next to Power stroke.](docs/images/lpe-picker.png)

1. Draw a shape or select an open, closed or compound path. For lettering, follow the [editable text instructions](#editable-text). For the ribbon, draw a wave with four nodes, apply **Power stroke**, choose **Butt** caps and widen the two bends.
2. Open **Path → Path Effects** and choose **Power Gradient**. Look for the [figure-eight icon](src/icons/powergradient.svg). Keep this effect last, immediately after Power stroke when using both.
3. Choose **Mapping**. A linear gradient already on the stroke, or the fill after Power stroke, becomes the first strip. A solid color starts with two matching stops. For other paint types, **Create linear gradient** replaces the paint. Save a copy first if you want to keep a different paint server.
4. For **Parallel gradients**, enable **Centerline** if desired. On first entry the new strips start with copies of the primary gradient. Changing modes hides the extra strips and preserves their values.
5. Select a handle, then click the swatch to open Inkscape’s color selector or click the eyedropper and sample the drawing. **Offset %** and **Opacity %** act on the labeled stop. Use the arrows to reach overlapping handles.
6. Double-click the strip or press **Add** to insert a stop. Drag a handle or enter an offset to move it between its neighbors. **Delete** removes a stop while retaining at least two.
7. Click the **horizontal mirror** icon above a strip to reverse just that gradient. The button works without selecting a stop first. When the two edges share one strip, reversing it affects both edges. **Copy** then **Paste** duplicates the complete strip, including opacity, into the selected strip on this or another object in the same Inkscape process. The two copies are independent.
8. Use the Node tool to reshape the path. Expand Power stroke to edit width handles. Use normal Inkscape undo and redo for edits.

Before exporting a PNG from the GUI, enable **High-quality rendering** in the Power Gradient panel. It applies [adaptive supersampling](docs/adaptive-sampling.md) to the canvas and PNG exports for all open documents in this Inkscape instance. Clear it for faster editing. Inkscape starts with it off each time. Headless command-line exports use high quality automatically. The switch leaves the SVG, undo history and vector conversion settings unchanged.

![Inkscape 1.4.4 with the ribbon selected. The Path Effects dock shows Power stroke and Power Gradient with the third centerline stop selected at 32%.](docs/images/studio/editor.png)

**If a PowerStroke looks faded with every stop at 100%**, check its fill opacity. Earlier builds could carry over a hidden fill opacity when converting a stroke to an outline. To restore full fill opacity, select the affected path with the Selector, right-click the **Fill** swatch at the bottom left and choose **Make Fill Opaque**. This preserves the gradient stops and object opacity. The v0.1.1 fix applies to new PowerStrokes and leaves existing artwork unchanged.

### Editable shapes and compound paths

[![Orbit in silk lettering beside three iridescent waves, above a circle, star, rounded rectangle and spiral.](docs/images/Orbit.png)](examples/Orbit.svg)

Open a copy of [Orbit.svg](examples/Orbit.svg) in the patched Inkscape. It uses **DejaVu Sans Bold**. The preview above shows the intended result if your viewer uses the ordinary SVG gradients.

- **Shapes.** Select a circle, ellipse, arc, rectangle, star, regular polygon or spiral. Apply Power Gradient directly from **Path → Path Effects** or use a preset. The shape keeps its native controls. Try changing the number of points on the star in Orbit or drag the rectangle’s corner handle. The four shapes share the **Orbit foil** preset, so a stop edit affects all four while a geometry edit affects only the selected shape.
- **Compound paths.** Select the three waves. They form one path with three open subpaths. Each subpath starts the gradient at 0% and runs to 100% in its own direction. The middle wave goes right to left. Open ends keep their caps and closed loops include their closing segment. A compound fill keeps its holes. Canvas guides and the unfolded preview use the first drawable subpath. A stop edit affects every subpath.
- **Conversion.** Choose **Path → Object to Path** (Shift+Ctrl+C) on a native shape to trade its shape controls for editable nodes. Power Gradient, the preset link and the effects that feed it stay live. Undo once to get the shape controls back. Running the command a second time on an ordinary path removes its live effects.

### Editable text

Select **one text object**. In **Path → Path Effects**, expand **Power Gradient presets & checks**, choose a material or document preset and click **Apply independently** or **Apply linked**. Both keep the lettering editable. The linked option also shares the gradient settings through a preset.

Inkscape creates a separate **Power Gradient text stroke** path above the text. Its **Clone Original** effect follows the glyph outlines. Power Gradient replaces the previous stroke, including strokes on individual spans. The text keeps its fills. The new outline uses the text object’s stroke width, or 5% of its font size if it had no stroke. Undo once to restore the old stroke and remove the outline.

| To change | Select |
| --- | --- |
| Wording, typeface or spacing | The original text with the Text tool |
| Stroke width, stops or material | **Power Gradient text stroke** in Layers and Objects. Applying another preset to the original text adds another outline. |
| Letter shapes with the Node tool | The **text**, then choose **Path → Object to Path**. You can include the outline in the selection. |

Conversion moves Power Gradient onto the resulting path and removes the generated outline. If Inkscape splits differently styled spans into a group, each path keeps its fill and gets its own effect. Linked presets stay linked. Undo once to return to editable text. When outlines are stacked, only the lowest eligible outline transfers. Keep the original and its generated outline in the same group. Additional effects on the outline can prevent automatic transfer.

Keep the font installed to edit the text. Edit and save in Inkscape before rendering headlessly, since changing only the text in an XML editor can leave the stored outline out of date. For legacy flowed text, convert a copy to paths first.

#### Text length and character limits

**There is no fixed character limit.** In v0.4.1 the renderer starts another batch whenever the next complete contour would take it over **256,000 samples**. The text stays in one editable object with one linked stroke and one set of controls. The same batching works on ordinary compound paths and after **Object to Path**. Batch boundaries stay out of the SVG.

Both images below show the same saved text object with **F01 Silk**. In v0.4.0 the whole outline exceeded the sample budget and switched to its ordinary SVG gradient. In v0.4.1 the highlights follow the letters through the final word.

| v0.4.0 · Fallback paint |
| --- |
| ![Power Gradient Studio with a straight gradient across the lettering](docs/images/text-v040.png) |
| **v0.4.1 · Live Power Gradient** |
| ![Power Gradient Studio with silk highlights following every letter](docs/images/text-v041.png) |

**How much fits?** A capital `B` has three contours in DejaVu Sans Bold. Curves also need more samples than straight lines. These [Fedora rendering checks](docs/verification.md#text-length-checks) used one repeated letter at 100 px, a 5 px stroke and the default **F01 Silk** material. We stopped testing at 48 letters in v0.4.1. Other fonts, words and materials have different costs.

| Letter | Contours per letter | v0.4.0 first fallback | v0.4.1 verified without fallback |
| --- | ---: | ---: | ---: |
| `I` | 1 | 41 | 48 |
| `i` | 2 | 21 | 48 |
| `O` | 2 | 12 | 48 |
| `B` | 3 | 10 | 48 |

**If the stroke looks flat**, run **Find & select fallbacks** in **Power Gradient presets & checks**. A single contour can still exceed the [geometry limits](#implementation-and-limits) and trigger fallback for the entire outline. The lettering stays complete and editable. Try reducing stops or strips, or switch off **Smooth shading**. For very large objects, split the lettering and link the strokes to the same **Document** preset.

**Sharing long text.** Recipients using v0.4.0 may still see fallback paint. Use **File → Export** to create a separate SVG and keep the live master. Manual **Flatten to Mesh** can consume several gigabytes on detailed lettering. The exported mesh can also be expensive to open.

### Edit stops on the canvas

Open [Ribbons.svg](examples/Ribbons.svg), included in the Fedora download. Select the gold ribbon, press **G** for the Gradient tool and open **Path → Path Effects**. The solid blue guide shows the active strip. Dashed guides show the other strips.

![The Gradient tool follows the gold ribbon. The second stop on Inner right is selected on the canvas and in Path Effects.](docs/images/studio/guides.png)

- Click a guide to select its nearest stop. Click a stop in the panel to switch guides when they overlap at a crossing or a narrow tip.
- Drag a stop along the guide to change its offset. Hold **Ctrl** to snap in 10% steps. Double-click the guide to add a stop. **Ctrl+Alt**-click a handle to delete it. Keep at least two stops per strip.
- In **Parallel gradients**, two to five guides follow the local strip positions. All offsets measure distance along the spine, even around a tight bend. When both edges use one gradient, clicking either edge edits the same colors.
- Along-path mapping follows the spine. Across-stroke mapping shows a ruler near the midpoint. Center-to-edges mapping shows one half of the mirrored gradient.

The Node tool can also show the guides with gradient editing enabled. Hide Power Gradient to work with the ordinary straight gradient axis. The guides are canvas controls and add no geometry to the saved drawing.

### Move a reflection across a stroke

With [Ribbons.svg](examples/Ribbons.svg) open, choose **Path → Path Effects**.

![The blue highlight travels across a curved stroke and a tapered feather. Two gold examples use five longitudinal strips.](docs/images/studio/ribbons.png)

The left column uses ordinary strokes. The right column uses editable PowerStrokes.

1. Expand **Power Gradient**, choose **Parallel gradients**, enable **Centerline**, and expand **Strip positions**. Start with one station for a constant highlight position. Its default is halfway along the path and 50% across.
2. In the Node tool, drag the diamond across the stroke. **Across %** starts at the left edge looking down the path. The spine is 50%, and the right edge is 100%. Each half scales with its own local width. **Along %** moves the station along the path. The stop offset fields below the color strips still control color timing.
3. For the blue feather, start with a station at 50% along and 50% across. Press **Add** to insert the start station and set **Across** to 25%. Press **Add** again and set the end to 75%. Select a station by number to adjust it or press **Remove**. At a zero-width tip the handle collapses, so use the numbers. **Center** returns the center strip to the spine at every station, moving neighboring strips only as needed to keep them in order.
4. For the gold ribbon, check **Inner left** and **Inner right**. Each starts with a copy of the center colors. Use the strip selector and the station number to position the strips. Place a dark inner left at 31% and a bright center at 37% for a narrow glint. A darker inner right at 74% leaves room for a broad midtone. Each strip has independent colors, stops and opacity.
5. Unchecking an inner strip removes it. Undo restores it. To hide interior strips temporarily, turn off **Centerline** or switch mapping modes. This keeps their resources and positions.

Up to 32 stations share the same normalized arc lengths across all active interior strips. The editor keeps stations at least 0.1 percentage point apart and strips at least 0.5 point apart. Center ranges from 1% to 99%, subject to its neighbors. Linear interpolation between ordered stations preserves that order. Open paths hold the nearest position outside the keyed interval. Closed paths interpolate through the seam. If an open profile includes both 0% and 100%, the 0% station controls the closed seam. Match endpoint **colors** as well for a seamless loop. Reversing the path changes the travel direction and swaps the physical sides. Mirroring one gradient reverses only its stops.

### Smooth positions and the unfolded editor

In **Parallel gradients**, enable **Centerline** and expand **Strip positions → Position interpolation**. Choose **Linear** for straight travel between stations or **Smooth** to round a turn in the reflection. Linear remains the default for new paths and existing files. **Smooth shading** independently softens the colors. Switch either setting without changing the spine, widths, stations or stops.

Click **Unfolded editor…** in Path Effects to open a resizable window that follows the selection in this document. The horizontal scale runs from the first node to the last by distance along the spine. The top is the left edge looking along the path, the dashed 50% line is the spine, and the bottom is the right edge. Even a pointed tip has full height here. The checkerboard shows transparency. With only two strips, both edges stay fixed and you can edit their colors.

- Click a line to select its strip. Cyan marks the active guide. Drag a **diamond** vertically to move one strip, or horizontally to move the shared station. The first movement locks the axis. Along and Across show the position. Use the docked controls for exact numbers.
- Double-click empty space to insert a station at that distance. **Add station** uses the dock's **Add** rule, filling missing open endpoints first and then splitting the widest interval. Inserting a Smooth station preserves the curve. Moving it recalculates automatic tangents through the edited rows. **Remove station** deletes one shared row.
- Drag a **circle** horizontally to move a color stop. Double-click a guide to add a stop. Use **Delete stop** or edit the selected color, opacity and offset in Path Effects. Station edits leave stops alone. Shared edges keep using their chosen source.
- Press **Escape** during a drag to cancel. Release to record one step. Use **Ctrl+Z** and **Ctrl+Y** to undo and redo. Select another Parallel path to edit it in the same window. The title shows its label or ID. An empty, multiple or incompatible selection pauses editing. Closing the window keeps it closed until you request it again. The guides and checkerboard never become SVG objects.

For a worked example, run `python3 tests/positions.py` after building. Open `build/strips/fin-smooth.svg`, select the fin, then open the unfolded editor. Compare the fourth station at 62% along and 77% across in both modes. Try moving it toward the dark strip at 53%. The center stops at 53.5%. The [verification notes](docs/verification.md#smooth-positions-and-unfolded-editing) explain the clearance guarantee and export tolerances.

### Browse materials

In **Path → Path Effects**, expand **Power Gradient presets & checks** and choose **Materials**. Search by code or name, filter by category, then click a preview or navigate with the arrow keys. The taper and straight stroke show how the same lighting follows different widths. Browsing leaves the drawing unchanged.

Select one or more paths, native shapes or PowerStroke outlines, or [one text object](#editable-text). **Apply independently** gives each its own editable copy. **Apply linked** creates one new preset shared by this selection, even if a preset with that name already exists. To extend an edited group, choose its preset under **Document** and use **Apply linked** there.

[Preview the materials in Plain SVG](examples/Materials-compat.svg) or [view the full-size PNG](docs/images/Materials.png). To edit the gradients, open a copy of the [live sheet](examples/Materials.svg) included in the Fedora download. Drag a stop on the Satin taper in the stacked or unfolded editor. Its matching straight stroke changes with it. Select the straight stroke and click **Detach** before editing it alone. The kingfisher above the samples is independent of all 28 pairs.

### Reuse a treatment

Expand **Power Gradient presets & checks** above the effect list and choose **Document**. Select a painted path, enter a unique name and click **Save current treatment**. Saving takes a snapshot. The source remains independent unless you explicitly link it.

- **Apply independently** copies the treatment to each selected path. Use this for variations.
- **Apply linked** connects the selected paths to the preset. Changes in the Power Gradient editor affect the preset and all its linked paths, including linked duplicates. The editor displays the name and count. Hover over the count for IDs or click **Select linked objects**. The original curves, widths, transforms, independent fills and object opacities remain local.
- **Detach** copies the current treatment without changing its appearance. Use this before varying one instance.

The list displays document IDs to distinguish same-name presets pasted from another SVG. Reopen the section to refresh the list after paste or undo. Use the Power Gradient editor for shared edits. Replacing the primary paint server in Fill and Stroke can break its connection to the shared vector. Reapply the linked preset to restore the connection.

### Check a drawing

**Find & select fallbacks** scans the document. Select one affected path to see the object ID, reason and corrective action in its effect row. Repair the problem and run the scan again. Hidden effects are skipped. The Node tool's **Show geometry concerns** marks possible competing edge matches, sharp width changes, folds and crossings. These marks are advisory, including at intentional crossings. They are temporary canvas indicators and never enter exported SVGs. For an invalid PowerStroke outline, inspect the width points, caps and source path first.

## SVG storage and editing

Keep a live master as Inkscape SVG. Power Gradient leaves the original curve, width points and effect stack editable. A regular SVG linear gradient on the stroke or PowerStroke fill is the single-mode gradient, the left strip and the fallback when the effect is hidden. Fill and Stroke edits the primary paint. The canvas guides and the Path Effects editor share the stop list for each strip. Only stop offsets determine longitudinal spacing. The straight gradient axis still controls the fallback.

| Attribute on the Power Gradient path effect | Meaning |
| --- | --- |
| `mapping` | Existing `along`, `center`, `across`, or `parallel` |
| `powergradient-center`, `powergradient-right` | Document-local `#id` references to ordinary SVG linear gradients in `<defs>` |
| `powergradient-inner-left`, `powergradient-inner-right` | Optional interior linear gradient references |
| `strip_positions` | Whitespace-separated groups of four normalized values in the order along, inner left, center, inner right. Omission gives a centered constant profile |
| `position_interpolation` | `linear` (also the default when missing) or `smooth`. Independent of `smooth_shading` |
| `position_splits` | Optional normalized distances of inserted stations that subdivide an existing Smooth curve. Validated against the authored rows on load |
| `powergradient-preset` | Explicit reference to a named treatment in the same document |
| `preset_name`, `powergradient-primary` | Name and primary ramp on a preset definition in `<defs>` |
| `use_center`, `edge_source` | Optional center strip and `independent`, `left` or `right` edge choice |
| `reverse`, `smooth_shading` | Legacy mapping reversal (read for compatibility) and optional smoothing for parallel gradients |

A preset is a named Power Gradient path-effect definition. It owns standard SVG gradient vectors, including hidden ramps. Linked effects share the vectors and retain their own copies of scalar settings, updated together through the panel. Each object retains an ordinary SVG primary gradient wrapper. The local `powergradient-owned` marker prevents merging unrelated vectors with identical colors during import. Named presets survive cleanup even before their first use. Existing files acquire no links by matching colors or names.

The extra references protect hidden resources during document cleanup. The patched clipboard transfers them and updates IDs on collisions. For independent objects, edits in the panel or on the guides detach shared resources on first change, including after duplication. For explicitly linked presets, edits through either interface update the shared strip. Opening the effect or rendering it adds no matching stops. Older builds lack the extra resource handling, so avoid resaving live masters in them.

## Share as standard SVG

Use **File → Export** (Ctrl+Shift+E). Choose **Document** for the whole drawing or **Page** for the page boundary. Select the format in the dropdown, check the filename and click **Export**. The same conversion runs for selection and batch exports. No objects need to be selected for a document export.

**Keep using Ctrl+S to save your live Inkscape SVG.** Conversion runs only in the Export dialog. Save As, Save a Copy and command-line output retain their existing behavior. Saving directly as Plain SVG can discard live effects.

| Destination | Export format | What the recipient gets |
| --- | --- | --- |
| Browser or SVG viewer | **Plain SVG** | Each visible Power Gradient becomes a group of clipped paths and linear gradients. Existing mesh-painted shapes become embedded transparent PNGs. |
| Stock Inkscape | **Inkscape SVG** | A Balanced mesh per Power Gradient with the original object ID on the enclosing group. Existing meshes stay editable. |
| Print or layout | **PDF, PS, EPS** | Only affected objects are rasterized at the format’s rasterization resolution. Other text and vectors continue through the normal exporter. PDF supports transparency. PostScript can flatten it. |
| Pixel output | **PNG, JPEG, TIFF, WebP** | Inkscape renders the artwork at the chosen dimensions. Enable **High-quality rendering** for the final render. Use PNG for transparency. |
| Windows metafiles | **EMF, WMF** | One rasterized page composited over white to avoid opaque rectangles around transparent objects. |

When available, compressed Plain and Inkscape SVG (**SVGZ**) use the corresponding SVG conversion. Third-party extensions must support embedded images to use the bitmap fallback. Geometry-only outputs such as DXF and HPGL cannot preserve gradient shading. Large raster conversions are limited to 64 million pixels and 32,767 pixels per side per surface.

The exporter works on a copy and refuses the master’s filename, including links to the master. When the suggested SVG name would collide, it adds `-plain` or `-mesh`. Hidden Power Gradients keep their ordinary paint. If a live effect cannot be converted, use **Find & select fallbacks** and repair the indicated path before exporting again.

On the [Materials sheet](examples/Materials.svg) with 66 painted paths, compact output reduced [Plain SVG](examples/Materials-compat.svg) from 42.1 MB to 16.2 MB and Balanced mesh SVG from 7.2 MB to 3.0 MB compared with flattening each object individually in v0.3.0. The live master is much smaller. [Verification details](docs/verification.md#document-export).

### Convert individual paths

Keep the editable master in Inkscape SVG. On a copy, open the **▼** menu in the **Power Gradient** row of Path Effects. Both commands replace the live stack with a selectable group, keeping the original object ID. The separate **Path → Flatten** command performs a Boolean operation.

| Command | Result | When to use it |
| --- | --- | --- |
| **Flatten to Mesh** | One editable mesh per subpath. Ordinary strokes keep their centerlines and share one compound fill. A PowerStroke becomes a filled outline. | Continue editing in stock Inkscape. |
| **Flatten to Portable SVG** | Clipped vector paths with standard linear gradients. No mesh, live effect or raster image is required. | Save as **Plain SVG** for browsers and other renderers. |

To edit a mesh, double-click the group, select the path inside and choose the **Mesh** tool. Enable stroke handles for an ordinary stroke or fill handles for a PowerStroke outline. Editing the path after flattening no longer recalculates the gradient. Some SVG viewers omit mesh paint, even in a file saved as Plain SVG.

### Choose a mesh quality

Open **Power Gradient → Flatten to Mesh** and choose a preset. The choice applies to this conversion only. It leaves live rendering and portable SVG export unchanged.

| Preset | When to choose it | Ribbon patches | Color points | All handles |
| --- | --- | ---: | ---: | ---: |
| Compact | Easy manual reshaping. Broad highlights can look more angular. | 14 × 4 | 75 | 559 |
| **Balanced (default)** | Everyday editing with a close match to the live shading. | 21 × 6 | 154 | 1,216 |
| Maximum fidelity | Keep the previous dense mesh for close inspection. | 89 × 10 | 990 | 8,308 |

![Three editable ribbon meshes in stock Inkscape. The middle row traces the patch boundaries. The bottom row amplifies differences from the live render by 20 times.](docs/images/studio/mesh-quality.png)

These counts come from the **Three gradients** ribbon in [Studio.svg](examples/Studio.svg) with Smooth shading enabled. Balanced uses about 85% fewer handles than Maximum fidelity on this path. Color points are the shared corners of the mesh patches. Inkscape’s Mesh tool also counts control handles. The middle row traces the exported patch boundaries. The bottom row amplifies the absolute RGB differences from the live stroke by 20×.

Each preset keeps the distinct stop offsets from all active gradients, hard transitions and cap boundaries. Compact and Balanced fit curves and remove intermediate samples when the geometry and color errors are small enough. On a smoothed three-strip stroke they also use fewer bands across the width. Four- and five-strip meshes retain all transverse bands at every quality. Sharp bends, closely spaced stops and complex width profiles can require more points. Simple gradients can produce the same mesh with all three presets.

The default action `power-gradient-flatten-mesh` uses Balanced. Append `-compact` or `-maximum` to choose another preset. To flatten one path by ID and leave the others live, run the following command from the project root. Use `power-gradient-flatten` in place of `power-gradient-flatten-mesh` for portable SVG.

```sh
build/native/bin/inkscape examples/Studio.svg \
  --actions='select-by-id:prism;power-gradient-flatten-mesh' \
  -o build/one-flattened.svg
```

## Verify and reproduce

The tests use Python 3 with lxml, NumPy, Pillow, PyGObject, Pycairo and librsvg. They expect stock Inkscape 1.4.4 at `/usr/bin/inkscape` and the patched build at `build/native/bin/inkscape`.

```sh
python3 tests/verify.py
python3 scripts/render-comparisons.py --studio
python3 scripts/render-mesh-quality.py --studio
```

Run `python3 tests/compound.py` to check just the compound cases. It compares all four mappings with separate strokes, checks tight joins and both vector conversions, and reopens native shapes, linked text and converted glyphs.

The suite includes a synthetic tapered stroke and its control and the editable ribbon examples in addition to the original 27 examples on four sheets. It saves and reopens the live SVGs, checks the flattened groups and their references, and compares stock Inkscape and librsvg renders against the live output. It also checks moved stops and reversal on an unevenly divided path. For each sheet, the suite writes `build/*-flat.svg` for portable output and `build/*-mesh.svg` for mesh output. Stock Inkscape renders, saves and reopens the mesh versions. Tests also check independent stop counts, reversed paths, coincident stops, opacity, centerline smoothing, edge sharing and cleanup with the effect disabled.

The two render commands read the editable studies from [Studio.svg](examples/Studio.svg) and write the comparisons under `docs/images/studio/`. The second command uses the ribbon isolated by the first. The individual SVGs and meshes are in `build/studio/`. The editor and effect picker images are screenshots from the running application.

### Regenerate the materials sheet and previews

Start with a working development build. Edit the versioned [catalog](src/materials/catalog.json), retaining existing IDs. Run the following commands from the project root.

```bash
python3 scripts/materials.py
./scripts/build.sh
python3 scripts/materials.py --check
python3 tests/materials.py
```

The [generator](scripts/materials.py) uses the native renderer to generate live outlines, export the Quality proof and crop the [palette previews](src/materials/previews.png). Use `--inkscape PATH` for a different patched binary. The build checks the catalog digest on the preview image, compiles the table and embeds the previews for both development and Fedora builds. The check regenerates everything in a temporary directory and compares SVG bytes and PNG pixels. Matching the proof exactly requires the same font and rendering environment, including Inter and Noto Serif. The drawing keeps its labels as text.

See the [manual checks](docs/verification.md) for the panel, clipboard, undo and large-document workflow.

## Implementation and limits

- The LPE keeps the incoming geometry and builds a Cairo mesh from the active gradients at draw time.
- The parallel renderer samples the union of stop offsets along the arc length of an adaptively subdivided spine. It fits cubic patch edges between those mandatory positions. Optional monotone cubic interpolation samples color and opacity more densely near changes of slope. These extra samples stay in memory. Only the open editor keeps a cache of outline intersections.
- For PowerStroke, the effect uses the input centerline and output outline. At crossings it matches opposite edges using width symmetry, tangent alignment and the previous width. Complex crossings, tight bends, cusps and abrupt width changes can still produce artifacts.
- Each gradient supports 2–256 stops. Each contour can have up to 4,096 sampled points, and each spine can use up to 32,000 grid vertices. The [renderer](docs/adaptive-sampling.md#longer-text-and-compound-paths) groups complete contours into batches of up to 256,000 grid vertices before curve fitting. A separate 128 MiB guard applies to the sampled cross sections retained for one object. Total memory use can be higher.
- Compound PowerStroke needs one boundary per open spine and two per closed spine in input order. Markers, non-scaling strokes, arbitrary effect order and direct command-line PDF export are outside the verified cases.
- **Flatten to Mesh** fits curved patch edges to the live samples. Rows advance along the path to preserve crossing order. Very tight curves can still need many mesh handles.
- **Flatten to Portable SVG** approximates the mesh with narrow strips. Files can contain hundreds of paths per stroke. Tight bends, crossing boundaries and transparent stops can differ from the live rendering. Translucent strips reduce overlap as the paint fades to avoid dark seams. Some renderers ignore the SVG crispEdges hint. Prefer mesh for close-up inspection in Inkscape. Check the copy at the intended output size.
- On Fedora with Cairo 1.18.6, switching Inkscape’s **Use dithering** changed pixels in a plain linear gradient export. The same switch produced identical Power Gradient mesh pixels. Smooth shading addresses highlight shape and cannot eliminate all 8-bit color banding.
- UI checks used a private headless Sway session on Wayland. Physical input and GNOME/Mutter remain unverified.

The native C++ effect and the Inkscape source files modified by the patch carry the [GNU GPL version 2](LICENSES/GPL-2.0.txt) or later.
