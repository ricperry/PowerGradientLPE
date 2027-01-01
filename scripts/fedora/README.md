# Power Gradient for Fedora 45

This local patch is tied to Fedora’s x86_64 packages for Inkscape and inkscape-libs 1.4.4-5.fc45. It uses /usr/bin/inkscape, the stock application ID, your usual preferences, extensions and recent files. The library is private to the launcher. There is no system installation or separate profile.

## Install or upgrade

Run `rpm -q inkscape inkscape-libs`. This package requires both `inkscape-1.4.4-5.fc45.x86_64` and `inkscape-libs-1.4.4-5.fc45.x86_64`. Download the binary archive and SHA256SUMS from the same release into an empty folder. Run `sha256sum --check --ignore-missing SHA256SUMS` there and confirm the binary archive reports OK before extracting it.

Save your work and quit all Inkscape windows. From the newly extracted package directory, check compatibility as your regular user.

```sh
./power-gradient status
```

**Upgrades only.** After the new package passes, remove the previous installation. Your settings and recent files stay in place.

```sh
~/.local/lib/inkscape-power-gradient/power-gradient remove
```

For a first install or after removal, run the new installer from the extracted folder without sudo.

```sh
./power-gradient install
```

Open Inkscape from GNOME or open an SVG associated with Inkscape. Select a path or shape, open **Path → Path Effects** and search for **Power Gradient**. For a variable width path, add Power Gradient immediately after Power stroke. A solid color starts with two matching stops. The editor uses the existing stroke gradient or the PowerStroke fill gradient when available.

Choose **Parallel gradients** for separate left and right shading. Turn on **Centerline** for a third strip and an option to use either edge on both sides. **Smooth shading** rounds highlights. Double-click a strip to add a stop, drag a handle to move it, and click the color swatch or eyedropper to recolor it. The previous and next arrows can select coincident stops. Click the horizontal mirror above a strip to reverse that gradient. **Copy** and **Paste** transfer the whole active gradient between strips.

For up to five strips, enable **Centerline** and expand **Strip positions** to add **Inner left** and **Inner right**. Press **G** and click a dashed guide to edit that strip. Drag its stops along the blue curve. Use **Power Gradient presets & checks** in Path Effects to reuse a treatment or find paths using fallback paint. Keep live originals in this version when using the new features.

The installer creates ~/.local/lib/inkscape-power-gradient and a per-user org.inkscape.Inkscape.desktop under the applications directory in XDG_DATA_HOME (normally ~/.local/share). It refuses to overwrite an existing override. The command below launches the patched version from a terminal.

```sh
~/.local/lib/inkscape-power-gradient/power-gradient run
```

Direct calls to /usr/bin/inkscape still use Fedora’s library. Quit all windows before switching between versions, since an existing instance may handle the next file.

## Try editable text and shapes

Open a copy of **Orbit.svg** with DejaVu Sans Bold installed. Use the Text tool on the word, the Star tool on the star or the Rectangle tool on the rounded corners. The three waves form one compound path. Its gradient restarts on each subpath. The middle wave runs in reverse. Guides use the first drawable subpath.

Apply Power Gradient directly to supported native shapes. For editable lettering, select one text object and use **Power Gradient presets & checks** in **Path → Path Effects**. Applying a preset replaces existing text and span strokes with a linked outline. Edit the words on the original and change the material on **Power Gradient text stroke**. Applying to the text again stacks outlines.

**Object to Path** keeps the effect on a converted shape. On text, select the original to transfer the effect and remove its generated outline. Differently styled spans can become separate paths. Only the lowest eligible outline transfers. Keep the text and stroke together. Convert a copy of legacy flowed text first.

**Longer text and compound paths** render in batches of up to 256,000 samples in v0.4.1. Reopen the original drawing to benefit from batching. The text stays editable as one object with one linked outline. There is no fixed character count. Each contour still has a limit of 4,096 sampled points and 32,000 grid vertices per spine. A 128 MiB guard applies to the sampled cross sections retained per object. Longer runs and detailed fonts cost more time and memory. If the stroke switches to an ordinary SVG gradient, use **Find & select fallbacks** to identify the problem. For dense lettering use **File → Export** to make a separate copy. Manual **Flatten to Mesh** can use several gigabytes of memory.

## Explore the materials

Open a copy of **Materials.svg** from the archive. Each of the 28 materials appears on a curved taper and a straight stroke. Select either sample and edit a stop in **Path → Path Effects** to see both change. Use **Detach** to vary one sample.

For your own paths, expand **Power Gradient presets & checks**, choose **Materials** and search by name or code. **Apply independently** gives each path its own copy. **Apply linked** creates a new shared preset for the selection. Choose **Document** to reuse one you already edited.

Open **Unfolded editor…** on a Parallel effect to move stops and strip positions in a separate window. Select another path to keep editing there. Enable **High-quality rendering** before exporting a PNG from the GUI. This setting applies to all documents in that instance. Independent headless exports use high quality automatically.

## Export a copy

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

## Updates and removal

Run the following check after Fedora updates.

```sh
~/.local/lib/inkscape-power-gradient/power-gradient status
```

If the package version, file checksums or library dependencies no longer match, the launcher falls back to stock Inkscape. **Avoid saving live masters in stock Inkscape.** Keep an editable original. On a copy, open the dropdown on the Power Gradient row. Choose **Flatten to Mesh** and select **Balanced** (default), **Compact** or **Maximum fidelity** for an editable Inkscape mesh per subpath, or **Flatten to Portable SVG** for standard grouped paths that work in viewers without mesh support. To edit the mesh, enter the group, select its path and use the Mesh tool.

To restore the system launcher, quit Inkscape and run the following command. This leaves settings, history and artwork in place.

```sh
~/.local/lib/inkscape-power-gradient/power-gradient remove
```

## Build locally

In the PowerGradientLPE checkout, run scripts/fedora/package.sh with Fedora’s Inkscape build dependencies, rpmkeys, rpm2cpio, cpio, Git, Python 3, curl, CMake, GCC, Ninja, glib-compile-resources, binutils, tar and xz available. The script verifies the Fedora source RPM, applies Fedora’s Poppler patch and the project patches, and writes the private archive under build/. The optional JOBS variable sets parallelism.
