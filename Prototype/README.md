# Path Gradients for Inkscape

Version 0.1 · Prototype for Inkscape 1.4 · Python 3 with lxml

This extension paints a single ordinary stroke or the filled outline of a live PowerStroke. The path, nodes, and width handles remain editable. A generated Inkscape mesh holds the paint. Reapply the extension after changing the shape or the colors.

## Install

1. Open **Edit → Preferences → System** in the copy of Inkscape you use. Find **User extensions** and open that folder. This locates the correct folder for a Flatpak installation too.
2. Copy **along_path_gradient.inx** and **along_path_gradient.py** into that folder together. Leave the filenames unchanged.
3. Quit all Inkscape windows and restart. Look for **Extensions → Styles → Path Gradients**. You can also press **?** and search for **Path Gradients**.

## Try the examples

Open **Examples.svg** directly in Inkscape. Each narrow rectangle under a heading supplies the colors for that column. The waves are ordinary paths. The tapered shapes have live PowerStroke effects.

1. Select the left tapered shape. Use the Node tool to move a width handle or bend the centerline.
2. Run **Path Gradients** with **Along the path** selected. The existing colors will be reused. Click **Apply**.
3. Use the Gradient tool on the narrow rectangle to move a stop or change its color. Use the Selector to select both that rectangle and the tapered shape, then apply again.
4. Try **Center to both edges** on the right-hand examples. The left end of the rectangle supplies the center color. The right end supplies both edges.

Use **Alt+Q** to repeat your last extension with its previous settings in the default Inkscape shortcuts. **Alt+Shift+Q** opens its settings again. Check the mode if switching between the two columns.

## Use your own artwork

Select one continuous path. For PowerStroke, select the path with the effect still active. Keep PowerStroke as its only active path effect. A group, a flattened silhouette, or an object converted with Stroke to Path does not supply the original PowerStroke centerline.

- **Along the path** maps each stop to the corresponding fraction of the centerline's length, measured in the path's own coordinate system. The color at each point spans the full width perpendicular to the tangent. The first node defines the beginning. On closed paths use matching end colors for a seamless loop.
- **Center to both edges** mirrors the stops across the centerline. A stop at 50% falls halfway from the center to each edge. The width follows the drawn PowerStroke outline.
- **Use gradient stops if available** first checks for a selected gradient-filled rectangle. Otherwise it reads the regular stroke gradient or the PowerStroke fill gradient, including a saved copy of the stops from a previous run. If there is no ramp it uses the two dialog colors.
- **Use the two colors below** replaces those stops with the two swatches. **Reverse colors** reverses the chosen ramp for this application. It leaves the path direction alone.
- **Fine** adds mesh patches where the curve or width changes quickly. It increases file size and processing time.

The optional rectangle is an ordinary editable color reference. Its dimensions, position and gradient handle angle do not affect the path. Select it again along with the path whenever you want to copy revised stops. Move it off the page before exporting your artwork.

## Limits

- This is a one-shot extension. The PowerStroke remains live. The generated paint updates each time you apply the extension. Reapplying replaces manual edits to the generated mesh. Save a working copy before experimenting.
- Use smooth paths with a single subpath. Self-crossings can give one point multiple colors. Tight bends, abrupt changes of width, sharp joins, custom caps or very narrow tips may produce visible artifacts. Try Fine or split the path where needed.
- A stacked effect can change the centerline before PowerStroke sees it. This version declines that case. A flattened PowerStroke is indistinguishable from a regular outline.
- Use RGB stops at distinct offsets. This prototype reads inline styles and SVG presentation attributes. CSS classes, repeating ramps, non-scaling strokes and coincident hard stops are unsupported. The object's opacity remains in effect.
- Keep your master in Inkscape SVG. Some other SVG renderers omit mesh gradients. Export a PNG in Inkscape when the target viewer lacks mesh support.

## Verification

The Python script and its resulting SVGs were tested using Inkscape 1.4 on Linux through the command line. Tests covered ordinary curves, rounded caps, closed circles, a returning path with uneven node spacing, multistop gradients, and changing PowerStroke control widths followed by regeneration. The interactive extension dialog and Fedora Flatpak installation remain unverified.
