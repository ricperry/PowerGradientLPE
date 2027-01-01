# Verifying Power Gradient

Run `python3 tests/verify.py` after `scripts/build.sh`. For the Fedora 45 private library, run `scripts/fedora/package.sh` and `tests/fedora.sh`. The latter installs and removes the package inside a temporary home. Keep a separate copy for any test involving flattening or overwriting an SVG.

## Text length checks

For each letter in the [character table](../README.md#text-length-and-character-limits), create a single line of repeated letters without spaces. Use DejaVu Sans Bold at 100 px with a solid 5 px stroke. Test uppercase I and lowercase i separately. Apply **F01 Silk** independently with the default settings. Run **Find & select fallbacks**, save as Inkscape SVG, reopen and repeat the scan.

Test the v0.4.0 fallback count, one fewer letter and 48 letters. On Fedora v0.4.0 only the shortest case should pass. On v0.4.1 all three should pass for every letter. Render a PNG and inspect the final glyph. The 48 capital Bs should keep all 144 contours on a single linked outline.

For the README comparison, use the text `Power Gradient Studio` in DejaVu Sans Bold at 104 px with 3 px letter spacing and a 9 px stroke. Apply the linked **F01 Silk** material once. Render the same saved SVG in both versions. Check that v0.4.0 reports the 256,000-sample fallback and v0.4.1 reports no fallback.

For a command-line check, give the unpainted text the ID `t` and save it as `input.svg`. Use a separate process to check the saved drawing.

```sh
build/native/bin/inkscape input.svg --actions='select-by-id:t;power-gradient-studio:material-independent f01;power-gradient-studio:find' -o live.svg
build/native/bin/inkscape live.svg --actions='power-gradient-studio:find' -o proof.png
```

In the GUI, change the wording across the old threshold, save and reopen. Confirm there is one text object and one linked stroke. Select the text and choose **Object to Path**. Check that the linked outline disappears, the compound path retains the effect and the rendering stays the same. Undo and edit the text again.

`tests/compound.py` covers long linked text, its converted compound path and 34 coincident translucent loops. `tests/sampling.cpp` compares masked batches with one Cairo mesh at transparent crossings in native and adaptive rendering.

## Development build · strip positions, presets and diagnostics

Open **Path → Path Effects** for presets, materials and checks. Open the unfolded editor from a Parallel effect in Path Effects. Use the Gradient tool for on-canvas edits. Test changes with the development executable and a disposable profile. Never open the reference originals for writing.

```sh
./scripts/build.sh
export INKSCAPE_PROFILE_DIR="$PWD/build/test-profile"
export XDG_CACHE_HOME="$PWD/build/cache"
python3 tests/verify.py
# Focused checks, also included above
python3 tests/taper.py --inkscape "$PWD/build/native/bin/inkscape"
python3 tests/strips.py
python3 tests/positions.py
build/native/bin/inkscape build/strips/broken.svg --actions='power-gradient-studio:find' -o build/strips/diagnostic.png
```

### Smooth positions and unfolded editing

The [native coefficient test](../tests/profile.cpp) and [render test](../tests/positions.py) use the same [strip evaluator](../src/powergradient-profile.h) as the live effect. The focused command compiles the coefficient test with C++20 and generates original SVG cases in `build/strips/`. It needs no external illustration.

#### Why the strips stay apart

Write the ordered positions at a station as `y[0] = 0 < y[1] < y[2] < y[3] < y[4] = 1`. The center stays within 1–99%. A missing interior guide has no paint of its own. Normalized distance is shared by every strip, including on a variable-width path.

1. For each interior strip, start with a weighted harmonic mean of the adjacent secants using the actual interval lengths (PCHIP). A change of sign or a flat interval gives a zero tangent. Boundary endpoints use their one-sided secant. An open hold joins with zero slope. A closed path includes the wrap interval and uses a single tangent at each station, including the seam.
2. For a pair of neighbors let `s = y[k] - y[k-1] - 0.005`. Let `h` be the incoming length and `g` the outgoing length. The incoming controls are `y - h*m/3` and outgoing controls are `y + g*m/3`. Require `-3*s/g ≤ m[k] - m[k-1] ≤ 3*s/h`, omitting the bound for a missing interval. Both edge slopes are zero. Each other slope may shrink toward zero. A backward pass propagates the feasible intervals, then a forward pass selects the closest feasible slope at each row. Zero is always feasible. Shrinking preserves the PCHIP sign and monotonicity bounds.
3. Each span uses common horizontal controls at thirds. All four controls of every gap are at least 0.005. The Bernstein weights are nonnegative and sum to one, so the clearance holds everywhere. Each station uses the same limited derivative on both sides, including when adjacent lengths differ. Reversal evaluates the same function at `1-u`. This proves normalized clearance. A collapsed physical tip can still have coincident points.

An inserted row stores the evaluated positions of all three interior strips. While every marked row agrees with its parent curve within **1e-12 of normalized width**, the evaluator retains the parent spans and automatic derivatives. This avoids re-fitting the highlight on insertion. Editing a position makes the rows ordinary tangent anchors. Stale subdivision hints cannot override authored positions. The limits remain 32 rows and 0.001 between neighboring distances.

Live paint, guides and exports sample curvature independently of color smoothing. The mesh fitter preserves mandatory boundaries and evaluates the actual position at its fitting coordinates. Portable SVG uses sampled transverse gradients at the local positions. The normalized proof applies to the continuous profile. Physical mesh fitting, finite SVG precision and portable slices still have approximation error. Existing sample limits, geometry warnings and fallback paths remain active.

#### Regression and UI checks

- The five-strip trap uses inner-left values 10%, 49%, 49%, 10% at 0%, 30%, 60%, 90%. At 45% the unsafe uniform Catmull–Rom value would be 53.875%. The tested value is 49% with the center at 50%. Check the control gaps and derivative joins throughout, including moving neighbors at minimum clearance, open holds, uneven intervals, reversals, closure, subdivisions and 3,000 seeded profiles in both open and closed configurations.
- Render two through five strips on strokes and PowerStroke with both shading settings. Compare the missing property with explicit Linear. Check independent, linked and detached treatments and restoration of hidden strips. Inspect the bright ridge on the straight stroke with color smoothing off. Each of the three exported meshes must track the live ridge to within five pixels across a 300-pixel width. The normal grouped-output checks also run on a pointed fin and a closed crossing with a coincident stop.
- In an isolated Wayland profile open `build/strips/fin-smooth.svg`. Compare Linear and Smooth at the same zoom. Add a station with **Add** and another by double-clicking the field. Reopen the saved file and compare pixels at width 1,100. The local run produced zero changed pixels. Remove the rows and check the original list. Drag the center at 62% toward the inner left. Verify 53.5% with that neighbor still at 53%. Drag horizontally and confirm all strips share the new distance. Check a collapsed endpoint.
- Drag a stop with **G** active. Inspect the circle, canvas handle, docked strip and numeric offset before release. Check Escape, undo, redo, closing and reopening the window, and selecting another object. Double-click a line and delete the new stop. Save and reopen. Duplicate the path and paste into a second document with colliding IDs. Check both new attributes and follow the remapped gradient references.
- The local interactive checks used headless Sway with a virtual pointer and keyboard. They exercise the running GTK application. Physical GNOME input, tablet behavior and frame-rate guarantees remain unverified.

### Collapsed cap regression

The synthetic pair in `tests/fixtures/taper` shares a PowerStroke outline. In `taper.svg` the saved spine ends 0.001 drawing unit beyond its zero-width tip. In `control.svg` it ends exactly on the tip. A failed end intersection used to discard the entire parallel paint. Run `tests/taper.py` with `--baseline` only against an affected build. The test changes all five center stops to green, then independently hides Power Gradient. It counts changed pixels on white at 1200 px wide and requires identical alpha for the color edit.

| Case | Green center | Ordinary paint |
| --- | ---: | ---: |
| Taper before repair | 0 | 0 |
| Taper after repair | 136,572 | 138,396 |
| Control after repair | 136,580 | 138,396 |

The original recovery accepts zero radius for a failed open-end match with a declared zero-width cap and an outline vertex within 0.00001 times the spine length. The extra check below covers a slightly larger serialization error. The excessive-intersection guard still rejects the match. Only affected parallel ribbons get additional clipped overscan outside the edge rows to stabilize antialias coverage. The stored outline, spine, widths and color stops stay unchanged. The suite also checks nearby spine and width edits, a single center stop, regenerated outlines, reopen, mesh and portable output.

### Saved thin tapers

Run `python3 tests/glint.py` headlessly for Quality and `python3 tests/glint.py --gui` on a private graphical display for Fast. Each run uses temporary preferences. The precision-8 and precision-13 fixtures differ only in the generated outline. Both must pass the fallback check, including three default-precision saves from the seed. The test checks reflection, rotation, nonuniform scaling, reversal, nearby widths and rejection of invalid caps, missing tips, competing crossings and excess intersections.

In the failing precision-8 outline, relative coordinate serialization discarded a vertical displacement of about 0.00424 early in the curve. At the last station the probe near (734.999971, 1220.000001) found both edges on the same side of the spine at signed distances −0.004186 and −0.004204. The nearest tip was 0.0042 away, outside the original 0.002902 tolerance. The headless render had no editor cache. At precision 13 the hits straddled the spine.

Only after that recovery fails, a declared zero-width end can qualify within 0.00002 times the spine length. Require one apex with both adjoining edges heading inward on opposite sides of the tangent. Probe again just inside that tip and require one unambiguous finite positive width per side. Keep the original complexity limits. At 800 pixels the shift is about 0.01 pixel. The test allows mean absolute channel error below one level out of 255 over a 300 × 16 interior region and separately requires a pale vein between two orange shoulders. The precision-8 result measured 0.1018 in Fast and 0.1122 in Quality.

### Materials and editor continuity

1. Run [the regeneration check](../README.md#regenerate-the-materials-sheet-and-previews) and `python3 tests/materials.py`. Open [Materials.svg](../examples/Materials.svg) in the development build. Expect 56 live samples linked in pairs and ten independent header paths. Compare each pair with the [proof](images/Materials.png), including the sharp bevel, glass edges and luminous tips.
2. In a blank document browse **Materials** by keyboard, code, name and category. Try a missing code and clear it. Check the title and undo history for changes. Repeat with a narrow dock in both themes. Apply a material to two strokes independently, then linked. Check undo and redo after each operation. A second linked application must create another preset. Use **Document** to extend the first group.
3. On a disposable sheet edit one Satin stop, reshape the taper, detach the bar and edit it. Check both samples after undo, redo and reopen. Paste a linked sample into a second document. Check the two documents independently and reapply the built-in to verify the original colors.
4. Open the unfolded editor, move it clear of the drawing and switch directly between paths with different strip counts. Request the editor again from the rebuilt Path Effects panel. Check the same window, bounds, title and canvas focus. Try Escape and change selection during a drag. Check that neither commits. Try multiple selection, no selection, an incompatible effect, deletion and undo. Check that explicitly closing the editor prevents it reappearing on selection. Close one of two document windows while both editors are open.
5. For native action tests use `power-gradient-studio:material-linked m03` or `power-gradient-studio:material-independent f01` after selecting the targets. These commands take stable catalog IDs. Use `power-gradient-studio:linked #id` with the document preset ID to reuse an edited group.

### Canvas guides

1. Open [Ribbons.svg](../examples/Ribbons.svg), select the gold ribbon and press **G**. Count five curved guides. Click **Inner right** on the canvas and confirm that Path Effects selects the corresponding strip. Click a stop on **Inner left** in the panel to switch back.
2. Drag the second inner-right stop. Check the saved SVG after the drag, undo and redo. In an isolated Wayland run the offset went from 0.68 to 0.48403198, back to 0.68 and then to 0.48403198. Double-clicking the left guide added a fourth stop to that gradient alone.
3. Apply one linked treatment to multiple paths and use left colors for both edges. Click the right edge and check that the shared edge strip is selected. Drag an interior stop. Verify that only its shared gradient changes across the linked paths. Disable Centerline and check for just two edge guides.
4. Check that Fill and Stroke retains its standard Inkscape controls. Hide the effect and check the ordinary SVG gradient.

### Station and treatment checks

- Open [Ribbons.svg](../examples/Ribbons.svg). Drag an interior diamond with the Node tool, then type an **Across** value. Verify that the diamond follows the number. Add and remove a station and inner strip. Undo and redo. Save and reopen. Inspect the spine, width controls and stop counts. Try the center reset on a tapered tip.
- Save the gold treatment and apply it linked to several paths, then independently to another path. Hover over the linked count. Use **Select linked objects** and compare the count with the selection. Drag a stop and move a station. Confirm that every linked path changes and independent paths stay fixed. Detach one, undo and redo, then repeat the edits. Duplicate a linked path and an independent path. Save, reopen and clean up definitions.
- Open another copy with the same IDs. Copy a linked object into it and save. Check that the pasted preset and all five ramp IDs are distinct from their namesakes and that the new instance resolves to the pasted resources. The preset list shows IDs. Reopen its expander after paste.
- Open `build/strips/broken.svg`. Find fallbacks and expect only `steel`. Create a linear gradient and confirm the warning clears. Check `hidden.svg` and `fixed.svg` for silence. The headless action reports the selected count. Regular export emits one stderr message per object and reason until recovery. On `crossing.svg`, toggle the advisory overlay in the Node tool. Inspect the crossing and tight bends. Repeat the export with indicators enabled and check that no marks are embedded.
- The same native command implementation supports `power-gradient-studio:save NAME`, `linked NAME`, `independent NAME`, `detach`, `members`, `positions U L C R ...` and `find`. Use `select-by-id` first except for `find`. Use the preset's `#id` if names collide. For example, run the following from the project root.

```sh
build/native/bin/inkscape examples/Ribbons.svg \
  --actions='select-by-id:gold;power-gradient-studio:save Amber;select-clear;select-by-id:steel,taper;power-gradient-studio:linked Amber' \
  -o build/strips/amber.svg
```

In the 900 px stock Inkscape comparisons, mean maximum channel error across the full page was 0.566 for the four ribbons as Balanced mesh and 1.778 for portable SVG, on a 0–255 scale. The synthetic taper measured 0.477 and 0.295 respectively. Inspect individual edges as well as averages. Translucent overlapping portable slices can show fine streaks. An extra strip retains its own longitudinal stop list, but smooth four- and five-strip cross sections approximate smoothstep with 1/8-unit steps on each logical half. The geometry overlay is a heuristic on sampled curves. Multiple possible intersections can be intentional. A collapsed or excessively complex outline can leave too little geometry to mark.

### Development measurements

Local Fedora 45 tests used the unoptimized `scripts/build.sh` build, matching 1.4.4 executables, isolated profiles and headless Sway on Wayland. They did not exercise GNOME/Mutter or a tablet. The running editor showed a 25-path linked update from 48% to 38.515% (rounded), undo and redo, 24 members after detach and 25 after undo. A separate two-document paste remapped the preset and all five ramp IDs. The desktop tests used disposable drawing copies.

Use the 1,000-tuft command below with each development executable instead of the packaged launcher. Three whole-process exports per scene with diagnostics off gave the following medians. Both PNGs matched the previous build byte for byte. Timing variation is too small to claim a speedup.

| 1,600 × 1,000 PNG | Original | Updated |
| --- | ---: | ---: |
| Standard | 6.99 s | 6.92 s |
| Smooth | 9.45 s | 9.40 s |

For the linked sample, arrange 25 synthetic `parallel.tuft` paths with the `FUR` spine on a 5 × 5 grid, save a preset and link them all. Render before and after moving the shared fourth center stop from 48% to 39%. Four-run median whole-process times were 339/343 ms with the old renderer and 329/334 ms with the new one. The old renderer can display these shared three-strip vectors but has no preset editor. In an already running development `--shell`, select one path, then alternate `power-gradient-studio:positions 0.5 0.25 0.4 0.75;query-width` and the same action at 0.5 center. Discard two warm-ups. Median command round trips over 20 changes were 1.54 ms for an independent path and 33.7 ms for 25 linked paths. These measure mutation and bounds queries, excluding GUI repaint. Canvas responsiveness was checked separately by dragging in Sway.


## Editor checks

These steps use the [synthetic test sheet](../examples/Parallel.svg) and a fresh drawing. The [panel screenshot](images/studio/editor.png) shows the three-gradient ribbon from [Studio.svg](../examples/Studio.svg) with the third centerline stop selected at 32%.

1. Draw a two-node cubic and add Power stroke with zero-width caps. Start with a solid color. Apply Power Gradient. Expect two matching stops. Repeat with an existing linear gradient and check that its stops and spacing survive.
2. Choose Parallel gradients. Initially both edges should match. Enable Centerline and double-click the center strip. Set the new stop to 36% offset and 48% opacity, save and inspect the SVG. Try the color swatch, the eyedropper, a stop drag and Delete. Undo and redo edits.
3. Change to Along the path and back. Disable and re-enable Centerline. Check both choices for shared edges and return to Independent. Expect the dormant colors to return. Verify Copy and Paste by editing the destination after pasting. Click the horizontal mirror above each strip and check that the other strips retain their order. Repeat in a single-gradient mode.
4. In the copper example, toggle Smooth shading around the bright center stop. Save and reopen. Select a primary stop with the Gradient tool and check its offset in the panel. Drag it in the panel and verify the canvas handle moves. Change a node and a PowerStroke width handle.
5. Duplicate a painted path. Edit the primary gradient and a secondary gradient on the duplicate and inspect the original. Open a second document containing the same gradient IDs with different colors. Copy the whole object between documents. Check that the copied effect resolves its own gradients after saving. Run Clean Up Document with the center hidden.
6. Flatten a copy to mesh using the dropdown in the Power Gradient row. Expect a group containing a path and an editable mesh. Undo and redo the conversion. Also check the portable option in stock Inkscape. The automated checks use Plain SVG to exclude unused live definitions.
7. Check the icon next to Power stroke in both color and symbolic themes. Check that the editor fits in a narrow sidebar and remains usable with three strips.

## PowerStroke opacity

1. Start with a path styled `fill:none;fill-opacity:0.35;stroke:#db3030;stroke-width:62;stroke-opacity:1`. Verify the inactive fill still has that opacity in the XML Editor.
2. Apply Power stroke, then Power Gradient. Sample two different colors with the panel eyedropper, including one from a translucent object. Save and reopen. Both stops and the painted outline should remain fully opaque. The outline uses the original stroke opacity as its new fill opacity.
3. Repeat with a gradient stroke at 60%, a visible fill at 17% and object opacity at 50%. Check the linked fill for 17% and the outline for 60%. Away from the linked fill, an opaque stop should render at 30% alpha. Remove the effects and check the original stroke, fill and object opacity independently.
4. Open a previously saved PowerStroke with 35% fill opacity. It should still render at 35%. With the Selector, right-click the **Fill** swatch in the bottom status bar and choose **Make Fill Opaque**. Save and check that only the paint opacity changed, with the same gradient reference and stop values.

The automated test in `tests/verify.py` starts from an existing live stack. It checks rendered alpha in the live and mesh versions, then checks the stroke and object opacity after effect removal. Use the steps above to exercise creation and the eyedropper in the editor.

## Mesh quality

The [README comparison](images/studio/mesh-quality.png) uses the Studio ribbon. The measurements below use sample 7 from the synthetic test sheet. Run `python3 scripts/render-mesh-quality.py` to reproduce those measurements. It writes the live SVG, all three grouped meshes, stock resaves and individual renders under `build/mesh-quality/`. Use stock Inkscape 1.4.4 to inspect the mesh files.

In the isolated Wayland session, each choice in **Flatten to Mesh** produced the same patch count as its command-line action. Undo restored both live effects. Stock Inkscape’s Mesh tool reported the handle totals below. For an m × n patch array, count (m + 1)(n + 1) color corners and (3m + 1)(3n + 1) total handles. Some coincide at tapered ends.

| Preset | Patches | Corners | Handles | Mean absolute channel difference |
| --- | ---: | ---: | ---: | ---: |
| Compact | 52 | 70 | 520 | 2.063 |
| Balanced | 120 | 147 | 1,159 | 0.990 |
| Maximum fidelity | 640 | 715 | 5,983 | 0.265 |

For each exported mesh, compare the stock render at 2,000 × 960 with the patched live render. Composite both on white and average absolute RGB differences over the live stroke’s nontransparent pixels on a 0–255 scale. These are averages, and individual pixels can differ more near the tips. The test checks alpha coverage separately and repeats the comparison after a stock resave. Maximum fidelity also matched the previous export byte for byte on the isolated original tuft.

For smooth longitudinal color, the fitter checks each intervening sample of every active lane against the straight interpolation between proposed boundaries. The local channel thresholds are 5/255 for Balanced and 12/255 for Compact, including opacity. These thresholds apply before transverse approximation, geometry fitting and rasterization. Balanced keeps separate bands outside the nominal edges. Compact stretches the last band into the clipping margin on smoothed three-gradient strokes. Maximum fidelity preserves the live sampling grid for parallel shading. All three use editable Coons meshes.

## Large document

```sh
python3 tests/parallel.py --stress
./scripts/inkscape.sh build/stress-smooth.svg
```

Fit the page, select a tuft, pan and zoom to the selection. Drag the fourth center stop and save a copy. The three thousand independent gradients should remain present. Only the selected center gradient should have a fourth offset different from 48%. Repeat the save after undo and redo.

For comparable export timings, run these commands on the optimized build. The numbers include opening the SVG, computing the effects and writing the PNG.

```sh
app=build/PowerGradient-1.4.4-5.fc45.x86_64/power-gradient
for name in stress stress-smooth; do
    INKSCAPE_PROFILE_DIR="$PWD/build/test-profile" /usr/bin/time -f '%e seconds, %M KiB peak' \
        "$app" run "build/$name.svg" -o "build/$name.png"
done
```

## Local verification results

- Fedora 45 x86_64, Inkscape 1.4.4, Cairo 1.18.6. Both builds passed the four main sheets and the additional sampling, transparency, closed PowerStroke, crossing and resource checks. For the nine-sample sheet, the mean maximum absolute channel difference from live output was 0.177 for Balanced on a 0–255 scale after stock Inkscape reopened the mesh. Portable output measured 0.450 in stock Inkscape and 0.587 in librsvg.
- In Inkscape’s multicolor theme, each strip showed the same horizontal mirror icon used by Fill and Stroke. Saving after each click confirmed that only the chosen strip reversed. The left interior stop moved from 34% to 66%, and undo restored 34%. A single-mode reversal preserved the hidden center and right gradients.
- The running editor was exercised in an isolated headless Sway session. The 1,000-tuft trial changed the fourth center stop of tuft 510 from 48% to 38.625%. Checking the saved XML after undo and redo confirmed that only this tuft's fourth center offset changed. All 1,000 PowerStroke profiles, 1,000 Power Gradient effects and 3,000 gradients remained present.
- A smooth two-node tuft saved after reversing all three strips produced one grouped path with a 600-patch mesh at Maximum fidelity. The same reversed example uses 56 patches at Compact and 132 at Balanced. Moving and recoloring a mesh handle in stock Inkscape, saving and reopening preserved the change. The portable copy had 369 visible clipped paths, plus the clipping boundary. It rendered in both stock Inkscape and librsvg. These counts depend on the geometry and gradients.
- An optimized local run of the 1,600 × 1,000 export took 1.54 seconds with linear interpolation and 2.06 seconds with smooth shading. Peak process memory was about 286 MiB and 507 MiB respectively. These single runs do not measure interaction latency or establish a performance guarantee.
- First saving an SVG without an Inkscape version attribute and then undoing can log an incomplete transaction warning. A diagnostic build traced the pending change to the version attribute on the root element. Stock Inkscape reproduced the warning on a PowerStroke without Power Gradient. Saved stop values and geometry were restored in the tested sequences.
- Repeat the interface checks on the target GNOME desktop for physical input and platform-specific behavior. The headless session does not cover those conditions.

## Document export

Use an isolated profile and a fresh directory. Copy `examples/Materials.svg` to `Master.svg` there. From **File → Export → Page**, export Plain SVG, Inkscape SVG, PDF and PNG at the default 96 dpi. Keep the suggested filenames. Check that the open document stays clean and the master still matches the original bytes. Try exporting to the original filename and to a symlink to it. Both should stop before the overwrite prompt. Move one live path on this disposable master, press Ctrl+S, reopen and check its editable stack.

Render `Master-mesh.svg` with stock Inkscape at 1680 × 2670. Capture `Master-plain.svg` at that size in an isolated browser with a fresh profile. Run the following from the project root with the paths to your outputs. The script requires Pillow, lxml and Poppler tools.

```sh
python3 tests/document_export.py /path/to/Master.svg --browser /path/to/browser.png --stock /path/to/mesh.png
```

The check matches all 66 live IDs to groups, checks local paint references, rejects leftover Power Gradient data and measures page and Ember RGB error against the downsampled Quality proof. It checks for 66 PDF images with alpha masks and extractable title text. Optional browser and stock images must be full-page renders without UI. A one-pixel difference in PDF page rounding can occur in Poppler.

For v0.3.1, the Firefox Ember crop at x=854, y=2390, width=370 and height=202 had mean absolute RGB error 0.41 against a native 96 dpi live render, down from 5.75 with v0.3.0 per-object flattening. Units are channel levels from 0 to 255. This crop tests translucent shading over a ruled background. The surrounding outline remains antialiased. Full-page error was 0.74 in Firefox and 0.56 in stock Inkscape with the mesh SVG. These measurements use the 96 dpi reference directly, so the script’s downsampled reference gives slightly different values.

Also check the following cases in the Export dialog.

- Select two paths in Studio.svg and use Batch Export with **Export Selected Only**. Each Plain SVG should contain just the chosen object. Hide one Power Gradient and export the page as Inkscape SVG. Check for eight meshes and ordinary paint on the hidden effect.
- Open the mesh copy and export Plain SVG. Check embedded PNGs and the absence of mesh definitions in a browser. Open PS and EPS with Ghostscript and reopen EMF, WMF and compressed SVG in stock Inkscape. Compare the curved highlights, hard stops and crossings with the live page.
- Run `tests/strips.py` and open `build/strips/broken.svg`. PDF export should name the failing object and leave the destination unwritten.
