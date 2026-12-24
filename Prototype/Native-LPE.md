# A native live version

This is a design note for a future Inkscape source change. The installed extension uses Python. The proposed native effect requires a C++ build.

## Editing model

Keep a single source gradient editable with Inkscape's existing gradient controls. Store its reference, mapping mode, direction, and detail level separately from the generated mesh. Let the user edit ordinary path nodes, PowerStroke handles, and gradient stops. Invalidate the derived paint on each of those edits.

## Geometry

For a centerline C with length L, use the arc length s, its unit tangent T, and the unit normal N. For a point in the strip at signed normal distance d, evaluate the color ramp at one of these coordinates.

- Along the path uses s / L.
- Center to both edges uses |d| / w(s), where w is local half-width. If left and right widths differ, use the corresponding side.
- Reversal replaces the ramp coordinate u with 1 − u.

For ordinary paths, leave geometry unchanged and assign the generated paint to the stroke. For PowerStroke, place the new effect directly after PowerStroke and read the preceding effect's input centerline and output outline. The latter receives the fill. Reading the original SVG centerline alone would miss earlier effects such as Simplify or Spiro. Validate that the cached before-and-after geometry belongs to the same item and update. An explicit interface on PowerStroke for returning its evaluated spine and width profile would avoid reconstructing widths from outline intersections.

## Implementation checks

1. Register the effect in the native Live Path Effect factory and build. Keep the geometry pass unchanged. Regenerate the per-object paint as part of the effect update and guard against recursive style updates.
2. Add cross-sections at stops, joins, and tight bends. For a longitudinal ramp, opposite nodes share a color. For a transverse ramp, build mirrored rows. Specify how crossings are layered before supporting self-intersections.
3. Make toggling, removal and undo restore previous paint. Duplicating a path must give it an independent generated mesh. Source gradients may remain shared by choice.
4. Test the two U-turns in Examples.svg while dragging a node, changing a width, rotating several path nodes together, and editing a gradient stop. Reopen the SVG, undo the change, and compare a PNG export. Check that regenerating the mesh does not grow the definitions list without bound.

## Inkscape source references

- [Native effect factory](https://inkscape.gitlab.io/inkscape/doxygen/live__effects_2effect_8cpp_source.html)
- [Effect lifecycle and geometry](https://inkscape.gitlab.io/inkscape/doxygen/classInkscape_1_1LivePathEffect_1_1Effect.html)
- [PowerStroke input, output, style and update code](https://inkscape.gitlab.io/inkscape/doxygen/lpe-powerstroke_8cpp_source.html)
