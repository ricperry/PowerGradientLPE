# Adaptive sampling for live Power Gradient paint

The **High-quality rendering** checkbox applies to every Power Gradient in the running Inkscape instance. The GUI starts in Fast mode with the checkbox clear. Enable it to check fine highlights and export a PNG. Clear it to resume editing at native mesh speed. Independent headless CLI exports use high quality even when a display is available. An export action sent to an existing GUI process follows that process’s setting.

The switch lives in memory. Each effect refreshes its canvas paint snapshots when the setting changes. Each snapshot carries its own mode so rendering threads can finish work safely. Neither the SVG nor preferences store the setting, and toggling it creates no undo step. Smooth shading, position interpolation and mesh conversion quality are independent.

The effect fits the same mesh as before. During patch construction it projects the corners and cubic control points through the current Cairo transform and surface scale. It estimates the largest change in premultiplied RGB or alpha per device pixel along and across the strip. The distance estimate projects each edge perpendicular to its neighbor to account for shear. It checks both ends of a taper.

| Estimated change in an 8-bit channel per pixel | Samples per axis |
| --- | ---: |
| Up to 5 | Native |
| Over 5 through 10 | 2 |
| Over 10 through 160 | 4 |
| Over 160 | 8 |

A 32-pixel tile takes the highest rate requested by intersecting patches. Diagonal bounds reduce wasted work for slanted strips. Adjacent tiles at the same rate can share a scratch surface, with at most 12 tiles and a one-pixel guard around each run. The renderer box-averages premultiplied ARGB32 into the native-resolution paint. Where transparent stops can yield zero pixels, an opaque companion mesh distinguishes empty space from covered transparent samples. Inkscape still applies the original fill or stroke once.

## Why the pattern covers the whole ribbon

In Inkscape 1.4.4, `DrawingShape` applies its transform before asking `NRStyle::preparePaint` for paint. The latter caches the result across tiles without consulting `uses_cairo_ctx()`. A PNG export can request the first pattern on a surface only 64 rows tall. The clip and paintbox cannot bound future requests. The pattern therefore covers the mesh control bounds, with an integer origin. Panning and switching PNG bands only change that origin by whole pixels. Canvas affine changes and style edits invalidate the pattern. The LPE also refreshes its own drawing styles on canvas scale changes, which can otherwise leave the old pattern cached.

For a single batch, the native mesh stays in use for low-risk objects, coincident color jumps, non-image backends, unsupported surface transforms and unsafe allocations. The resolved pattern is capped at 8,192 pixels per side and 1,048,576 pixels total. Live resolved surfaces share a 96 MiB pixel budget. A very large, mostly offscreen ribbon can therefore revert to native quality. Scratch space, Cairo meshes and Inkscape's own caches are separate. Neither SVG conversion writer uses these surfaces.

## Longer text and compound paths

Starting with v0.4.1, the renderer groups complete contours in drawing order, using the final row count to keep each batch within 256,000 grid vertices. The text layout, stroke geometry, gradient stops and fitting tolerances stay the same. Batching happens only during painting. The unfolded editor still presents the first contour, and the SVG writers still visit every contour.

All batches share one device grid. The renderer first projects fitted patches to find bounds and sampling rates. If the list of high-risk patches fills, it replays the projection directly into the tile grid. It builds a color mesh for one batch at a time. For translucent paint, an opaque companion mask lets later patches replace earlier samples even at zero alpha. The renderer averages samples only after all overlapping batches have contributed.

A window holds up to 4,194,304 supersampled pixels, using 16 MiB for ARGB32 and up to 16 MiB for coverage. Batched images can use the shared 96 MiB cache up to Cairo’s 32,767-pixel side limit. Fast mode and hard stops use the native sampling grid. When a surface cannot fit or the backend needs scalable output, a Cairo recording surface retains native mesh commands for replay. This can use more memory than streaming to an image.

## Reproduce

Run `scripts/build.sh` and `python3 tests/sampling.py` from the checkout. The focused test also runs inside `python3 tests/verify.py`. It needs the development build, Cairo development headers, pkg-config, a C++20 compiler and the existing Python test dependencies.

The Cairo check creates the pattern on the lower band first and compares two stitched bands with a fresh whole render at both display scales. It checks native fallback for broad strokes, oversized bounds and recording surfaces. The original SVG fixtures cover a tapered five-strip reflection, changing positions, minimum spacing, transparency, a hard jump, a transformed stroke crossed by a subpixel thread and a broad gradient. The render checks compare premultiplied channels against an 8× export, test shifted clips, repeat and reopen renders, and compare opaque coverage with the effect hidden.

For interactive checks, use an isolated drawing profile and disposable copies of `tests/fixtures/sampling/taper.svg`.

1. Open two copies in the same process and select the ribbon in each. Check that both Power Gradient panels start with **High-quality rendering** clear. Export a Fast PNG.
2. Enable the checkbox in one window. Check the other panel and both canvases without zooming. At the same dimensions and background, the GUI PNG should now match a fresh headless export and differ from the Fast PNG.
3. Move a ribbon, clear the checkbox in the other window and undo the move. The switch should stay clear and the original Fast PNG should be reproducible. Check that changing only the checkbox leaves both documents unmodified.
4. Enable quality again. Zoom in and out, pan a tip offscreen and back, then switch output scale while keeping the logical canvas size fixed. Drag a width handle and a station, change interpolation and edit stop color and opacity. Check for lost sections, seams and stale color.
5. Quit with quality enabled. Restart using the same profile and check that the GUI returns to Fast. Run a separate CLI export with the GUI still open and check that it matches the Quality PNG.
