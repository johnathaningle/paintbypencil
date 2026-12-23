# Paint by Pencil

A small Qt desktop app that turns an image into a printable **paint-by-numbers worksheet for pencil shading**. Drop in an image, tune how tones are split into regions, and watch the worksheet and greyscale reference update live. When you are ready, generate a self-contained HTML file with:

- a numbered worksheet on page 1, ready to shade;
- an optional greyscale tone reference on page 2;
- a legend mapping shade numbers to suggested pencil grades.

The output uses no external images, fonts, scripts, or network resources. Open the HTML in a browser and print it to paper or PDF.

## Requirements

- **C++23** compiler (developed with GCC 13.3 and Clang 18.1)
- **CMake 3.28+**
- **Qt 6.4+** with `Core`, `Gui`, `Widgets`, `Concurrent`, and `Test` (developed with Qt 6.4.2)
- Ninja is recommended for the included presets

The code uses only Qt APIs available in 6.4 and builds unchanged with newer Qt 6 releases and newer CMake versions.

## Build and run

```sh
cmake --preset release
cmake --build --preset release
./build/release/paintbypencil
```

Optionally pass an image path to load it at startup:

```sh
./build/release/paintbypencil path/to/photo.jpg
```

For a debug build, use `--preset debug`.

## Using the app

1. Drop an image onto the window, use **File → Open image…** (`Ctrl+O`), or run **Open image…** in the side panel.
2. Adjust the settings on the left. The live preview updates automatically and offers three views: **Source**, **Worksheet**, and **Reference**.
3. While settings are changing, a fast reduced-detail preview appears first with the status **Draft preview · refining…**. Once settings settle, a full-resolution **Refined preview** replaces it and matches what export will produce. The previous preview stays visible while a new one is being prepared.
4. Choose **Generate HTML…** (`Ctrl+G`), pick a destination, and open the result in a browser. Export always uses the current full settings and never depends on whether the refined preview has finished.
5. Print from the browser. Page 1 is the worksheet and page 2 is the shaded reference. Disable **Include shaded reference page** for a one-page print.

The Reference view is always available for inspection, even if the reference page is disabled for export. Paper, orientation, and outline-width changes relayout the preview immediately; only algorithm changes need another segmentation pass. The preview shows the printable figure and legend, not browser page chrome such as the title block and page breaks.

If **Open in browser after generating** is enabled, the saved file opens automatically. The original image is never modified.

### Settings

All controls map directly to keys in the INI file.

| Control | INI key | Default | Range / notes |
|---|---|---|---|
| Working size | `working_size` | 1600 px | 400–3000 px; longest side used for segmentation |
| Pre-blur | `blur_sigma` | 1.0 px | 0–4 px Gaussian blur |
| Auto levels | `auto_levels` | on | stretches tones before splitting |
| Contrast clip | `contrast_clip_percent` | 0.5% | 0–5% clipped at each end when auto levels is on |
| Gamma | `gamma` | 1.00 | 0.4–2.5; above 1 lightens midtones |
| Shade levels | `shade_levels` | 6 | 3–12; code 1 is bare paper |
| Min region area | `min_region_percent` | 0.16% | 0–5% of page area; small regions merge into the closest-tone neighbour |
| Boundary smoothing | `boundary_tolerance_px` | 0.7 px | 0–3 px; automatically reduced if topology validation fails |
| Paper | `paper` | `a4` | `a4` or `letter` |
| Orientation | `orientation` | `auto` | `auto`, `portrait`, or `landscape` |
| Outline width | `line_width_mm` | 0.25 mm | 0.1–1.0 mm printed line width |
| Include reference page | `include_reference` | on | adds the shaded greyscale page |
| Open after generating | `open_after_generate` | on | opens the saved HTML in the default browser |

**Restore defaults** resets only segmentation and output settings; saved folders and window geometry are kept.

## Settings file

Settings are stored with `QSettings::IniFormat` at:

```
<QStandardPaths::AppConfigLocation>/settings.ini
```

On Linux this is normally `~/.config/PaintByPencil/settings.ini` (or under `$XDG_CONFIG_HOME`). The exact path is shown at the bottom of the settings panel. Changes are saved shortly after they are made, and on exit.

Example:

```ini
[meta]
schema=1

[algorithm]
working_size=1600
blur_sigma=1
auto_levels=true
contrast_clip_percent=0.5
gamma=1
shade_levels=6
min_region_percent=0.16
boundary_tolerance_px=0.7

[output]
paper=a4
orientation=auto
line_width_mm=0.25
include_reference=true
open_after_generate=true

[ui]
last_input_dir=/home/me/Pictures
last_output_dir=/home/me/Documents
preview_mode=worksheet
window_geometry=@ByteArray(...)
```

Missing or malformed values fall back to defaults, out-of-range values are clamped, and unknown keys (including keys from future versions) are preserved. The selected live-preview view is stored as `ui.preview_mode` (`source`, `worksheet`, or `reference`).

## How it works

1. **Working grayscale.** The image is auto-oriented, composited over white, converted to sRGB, downsampled so its longest side is at most the working size, and reduced to Rec. 709 luma.
2. **Tone preparation.** Optional Gaussian blur, percentile auto-levels, and gamma produce normalized tones.
3. **Segmentation.** Tones are quantized into evenly spaced grey targets. Pixels are grouped into 4-connected regions per shade. Regions below the minimum area are merged into the adjacent region with the closest mean tone (ties broken by longest shared border), the merged shade is recalculated, and adjacent equal-shade regions are combined. This repeats until no region is too small.
4. **Shared boundaries.** Region boundaries are traced as a planar network of half-edges. Chains between junctions are simplified once with Ramer–Douglas–Peucker, so neighboring regions share identical borders and cannot crack or overlap. The simplified network is checked for crossings, overlaps, and non-junction touches; if invalid, the tolerance is halved and retried, down to the exact pixel boundary. Region loops (including holes) are assembled from the shared chains.
5. **Label placement.** A chamfer distance transform finds a large inscribed circle in each region, preferring the one nearest the region centroid. Labels are sized to fit a conservative text box inside that circle, using a 6–12 pt range at print scale. Regions too thin to hold a legible number are intentionally left unnumbered; the reference page shows their tone.
6. **Shared sheet layout.** Page geometry, print-scale label fitting, omission counts, legend entries, and target greys are computed once in `pencil_core` for both the live preview and HTML export. The in-app preview paints the vector figure and legend directly with `QPainter`; it does not embed a browser or require QtSvg.
7. **HTML output.** Inline SVG is laid out for A4/Letter with print CSS. Outlines are drawn once as shared chains; region fills use even-odd paths for holes. Legend swatches show the target grey and a suggested pencil grade (levels from 2H to 8B). The geometry is independent of the display locale.

Shade numbers are **shade codes**, not unique region IDs: every region marked `3` gets the same suggested pencil treatment.

### Live preview scheduling

A single `PreviewController` owns the background worker shared by previews and exports:

- Editing is debounced briefly, then a draft pass runs at a longest side capped at 900 px.
- Once edits settle, a refined pass runs at the selected working size and replaces the draft.
- Only the newest request may update the UI; superseded results are discarded instead of queued.
- Export takes priority, always runs at full resolution, and pauses preview work until it finishes.
- Closing cancels pending preview work and waits for any in-flight worker.

No preview job locks the settings or shows a busy cursor; only HTML export does.

## Tests

```sh
ctest --preset release --output-on-failure
```

The test suite covers:

- image flattening, luma, downsampling, and no-upscale behavior;
- tone stretching, gamma, clipping fallback, quantization, 4-connectivity, region merging, and random-image invariants;
- shared-chain vectorization, loops, holes, checkerboards, tolerance fallback, and a pixel-by-pixel check that assembled loops tile the original segmentation exactly;
- label placement and HTML structure, escaping, print dimensions, inline SVG well-formedness, determinism, locale independence, and shared preview/export layout decisions;
- INI round-trips, invalid-value handling, non-finite inputs, preservation of unknown keys, and preview-mode persistence;
- live-preview scheduling: draft/refined sequencing, small-source shortcuts, rapid-change coalescing, cached layout-only updates for paper/orientation/outline changes, ignored export-only options, export priority and preview resumption, and source switching/cleanup;
- drag-and-drop acceptance/rejection, preview mode switching, status text, and offscreen rendering of all three preview modes.

The HTML pipeline was also checked by printing generated files to PDF with Chromium at A4 and Letter, portrait and landscape. The live preview was checked in the running app under Xvfb, including mode switching, draft/refined updates after changing shade levels, export after live preview, and persistence of the selected preview mode.

## Project layout

```
CMakeLists.txt, CMakePresets.json
src/
  main.cpp
  core/          processing, shared sheet layout, HTML generation (pencil_core)
  app/           settings model, preview controller/pane, main window
tests/
  test_core.cpp
  test_settings.cpp
  test_ui.cpp
  test_preview_controller.cpp
```

`pencil_core` has no widget dependencies. `PreviewController` runs preview and export jobs on a worker thread via `QtConcurrent::run`; preview updates never lock the UI, while an HTML export disables editing until it finishes, and output is committed atomically with `QSaveFile`.

## Known limits

- Segmentation is **greyscale-tone based**. Two differently colored objects with the same luminance can become one region, and outlines follow equal-tone bands rather than color edges.
- Labels are omitted when a region cannot hold a legible number; increasing the minimum region area, reducing shade levels, or reducing detail usually resolves this.
- Processing happens at the working resolution, so fine detail beyond the working size is intentionally smoothed away. The HTML is vector, not a raster trace of every pixel.
- Pencil grades are suggestions only; paper, pressure, and sharpening change the actual tone. Use the reference page for target values.
- The live preview renders the printable figure and legend natively, not the full HTML page. Browser font metrics and page chrome can differ slightly; the exported HTML remains the authority for exact print layout.
- In-flight preview jobs are superseded rather than interrupted. A refined pass at the maximum 3000 px working size can take around a second on the development machine before the next draft appears if settings change immediately afterward.
- The app has no preview zoom/pan, presets, undo, batch mode, or direct PDF export; use the browser's print-to-PDF feature.
- Extremely noisy/dithered images with the minimum region area set to zero can create very large numbers of regions and consume significant memory. Lower the working size or raise the minimum region area for those images.
