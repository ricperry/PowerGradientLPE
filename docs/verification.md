# Verifying Power Gradient

Run `python3 tests/verify.py` after `scripts/build.sh`. For the Fedora 45 private library, run `scripts/fedora/package.sh` and `tests/fedora.sh`. The latter installs and removes the package inside a temporary home. Keep a separate copy for any test involving flattening or overwriting an SVG.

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
