# Paint by Pencil

A small Qt desktop app that turns an image into a printable **paint-by-numbers worksheet for pencil shading**. Drop in an image, tune how it is split into drawable regions, and watch the greyscale reference update live. When you are ready, generate a self-contained HTML file with:

- a numbered worksheet on page 1, ready to shade;
- an optional greyscale tone reference on page 2;
- a legend mapping shade numbers to suggested pencil grades.

The default **Color shapes** mode segments by color and lightness together, then assigns pencil shades from region lightness. That produces regions that follow objects and color boundaries instead of only equal-brightness bands. Fine, characterizing detail (eyes, lips, glasses, jewellery, small features) is detected automatically and protected from cleanup, and a detailed skin/face zone gets its own local color palette so faces are not reduced to a few flat blobs. For portraits and other detailed subjects you can still drag a **Focus area** rectangle over the face or important detail to devote even more color groups and much smaller cleanup thresholds to that area. The original **Tone bands** mode remains available as a legacy fallback.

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
2. Pick a segmentation mode on the left:
   - **Color shapes (recommended)** finds shape boundaries by color and lightness, then assigns pencil tones from region lightness.
   - **Tone bands (legacy)** is the original luminance-only pipeline.
3. Adjust the settings. The live preview updates automatically and offers three views: **Source**, **Worksheet** (numbered outlines), and **Reference** (filled greyscale likeness).
4. New settings open on **Reference**, so loading an image immediately shows the greyscale result. Source and Worksheet are one click away, and the chosen view is remembered.
5. Settings are grouped into **Basic** and **Advanced Options** tabs in the side panel. The Basic tab shows **Fidelity** (Draft or Default Fidelity) and **Shade levels** plus the print/output choices; mode, working size, color detail, smoothing, tone controls, cleanup, antialiasing, and outline width live under **Advanced Options**. **Draft** caps preview and export at 900 px for a faster, smoother result (Working size is disabled while Draft is selected); **Default Fidelity** uses the selected Working size. The previous preview stays visible while the next single-pass preview is prepared, so changes do not flash through an extra draft update before settling.
6. Choose **Generate HTML…** (`Ctrl+G`), pick a destination, and open the result in a browser. Export always uses the current full settings and never depends on whether the refined preview has finished.
7. Print from the browser. Page 1 is the worksheet and page 2 is the shaded reference. Disable **Include shaded reference page** for a one-page print.

For portraits and other detailed subjects, use **Focus area** in the preview toolbar: click it, then drag a rectangle over the face or detail that matters. The area gets more color groups and much smaller area/thickness cleanup thresholds, while high-contrast fine features elsewhere are protected automatically by a multi-scale detail-importance map. Even without a focus rectangle, an automatically detected detailed skin/face zone is segmented with its own local palette; focus is the manual override when that heuristic misses a subject. Focus regions may remain unnumbered when they are too small for a legible label; their outlines and tone fill are still kept. Click **Clear** to return to uniform focus handling. The focus rectangle belongs to the current image and is cleared when another image is loaded; it is not written to the settings file.

The Reference view is always available for inspection, even if the reference page is disabled for export. Paper, orientation, and outline-width changes relayout the preview immediately. In Color shapes mode, pencil-tone changes (shade levels, auto levels, contrast clip, gamma) rerun segmentation because adjacent regions that receive the same shade must be merged into one segment; layout-only changes still reuse the cached geometry.

If **Open in browser after generating** is enabled, the saved file opens automatically. The original image is never modified.

### Settings

All controls map directly to keys in the INI file. The **Basic** tab contains Fidelity, Shade levels, Paper, Orientation, Include shaded reference page, and Open in browser after generating; the remaining controls are under **Advanced Options**.

| Control | INI key | Default | Range / notes |
|---|---|---|---|
| Mode | `segmentation_mode` | `color` | `color` = Color shapes, `tone` = Tone bands |
| Working size | `working_size` | 1600 px | 400–3000 px; longest side used for segmentation; disabled when Fidelity is Draft |
| Fidelity | `preview_fidelity` | default | `draft` caps preview and export at 900 px; `default` uses Working size |
| Color detail | `color_clusters` | 16 | 6–32 palette groups for Color shapes (plus half as many local groups in an auto-detected detailed skin zone); higher = more color detail and more regions |
| Edge smoothing | `color_smoothing_px` | 2.0 px | 0–4 px edge-preserving Lab filter for Color shapes |
| Pre-blur | `blur_sigma` | 1.0 px | 0–4 px Gaussian blur; Tone bands only |
| Auto levels | `auto_levels` | on | stretches tones before assigning pencil shades |
| Contrast clip | `contrast_clip_percent` | 0.5% | 0–5% clipped at each end when auto levels is on |
| Gamma | `gamma` | 1.00 | 0.4–2.5; above 1 lightens midtones |
| Shade levels | `shade_levels` | 6 | 3–12; code 1 is bare paper; in Color shapes mode this reassigns tones and joins adjacent same-shade regions |
| Min region area | `min_region_percent` | 0.16% | 0–5% of page area; small regions merge into the closest-tone (Tone bands) or closest-color (Color shapes) neighbour |
| Boundary smoothing | `boundary_tolerance_px` | 0.7 px | 0–3 px; automatically reduced if topology validation fails |
| Edge antialiasing | `antialias_px` | 1.0 px | 0–2 px subpixel boundary smoothing for low-quality/noisy photos; 0 keeps pixel-step geometry |
| Paper | `paper` | `a4` | `a4` or `letter` |
| Orientation | `orientation` | `auto` | `auto`, `portrait`, or `landscape` |
| Outline width | `line_width_mm` | 0.25 mm | 0.1–1.0 mm printed line width |
| Include reference page | `include_reference` | on | adds the shaded greyscale page |
| Open after generating | `open_after_generate` | on | opens the saved HTML in the default browser |

In Color shapes mode, regions too narrow to hold a legible number at print scale are also merged into their closest-color neighbour. Regions inside the focus rectangle, regions in automatically detailed areas, and high-contrast detail regions outside it are allowed to stay smaller and thinner so eyes, lips, glasses frames, and similar features survive; low-detail slivers are cleaned more aggressively. Region and unnumbered counts depend on the image and settings and are shown in the preview below the legend.

**Restore defaults** resets only segmentation and output settings; saved folders, window geometry, and the chosen preview view are kept.

## Settings file

Settings are stored with `QSettings::IniFormat` at:

```
<QStandardPaths::AppConfigLocation>/settings.ini
```

On Linux this is normally `~/.config/PaintByPencil/settings.ini` (or under `$XDG_CONFIG_HOME`). The exact path is shown at the bottom of the settings panel. Changes are saved shortly after they are made, and on exit.

Example:

```ini
[meta]
schema=2

[algorithm]
segmentation_mode=color
working_size=1600
color_clusters=16
color_smoothing_px=2
blur_sigma=1
auto_levels=true
contrast_clip_percent=0.5
gamma=1
shade_levels=6
min_region_percent=0.16
boundary_tolerance_px=0.7
antialias_px=1

[output]
paper=a4
orientation=auto
line_width_mm=0.25
include_reference=true
open_after_generate=true

[ui]
last_input_dir=/home/me/Pictures
last_output_dir=/home/me/Documents
preview_mode=reference
preview_fidelity=default
window_geometry=@ByteArray(...)
```

Missing or malformed values fall back to defaults, out-of-range values are clamped, and unknown keys (including keys from future versions) are preserved. The selected live-preview view is stored as `ui.preview_mode` (`source`, `worksheet`, or `reference`), and preview/export fidelity as `ui.preview_fidelity` (`draft` or `default`). Existing files without the new mode keys load the new Color shapes defaults. The focus rectangle is image-specific and intentionally not persisted.

## How it works

### Color shapes (default)

1. **Working color image.** Source photos are decoded at up to 3000 px on their longest side (the maximum working size) so high-resolution compressed files stay memory-bounded and do not trip Qt's default image allocation limit; the original file is never modified. The image is auto-oriented, composited over white, converted to sRGB, and downsampled so its longest side is at most the working size. RGB bytes are converted to CIELAB (D65).
2. **Focus-aware smoothing.** A guided filter on each Lab channel reduces grain and tiny fragments while keeping color boundaries. Its radius comes from **Edge smoothing**. Edge strength is measured on the smoothed image across all Lab channels (not only lightness), so hue boundaries such as lips, eyes, and colored objects are detected too.
3. **Detail-importance map.** Local Lab-edge density is smoothed at two scales to estimate how much characterizing detail surrounds each pixel. This map is 0 on flat areas and approaches 1 around fine features. It drives importance-weighted palette sampling, cleanup protection, and the local tone adaptation pass.
4. **Luminance-weighted color groups.** Deterministic k-means clustering in Lab with `color_clusters` groups uses lightness at a higher weight than chroma, so groups follow facial planes and shading more than small skin-temperature shifts. Sampling is weighted toward detailed areas so the palette is not consumed by large flat background regions. When a focus rectangle is active, 55% of the sampling budget comes from inside it, steering more color groups toward the rectangle.
5. **Automatic portrait zone.** With no focus rectangle, the largest connected skin-colored area with real internal edge detail is detected and its enclosed holes (eyes, mouth, nostrils) are filled. Pixels in that zone are assigned to a local palette of roughly half `color_clusters` groups instead of the global palette, giving faces their own color groups for skin planes, eyes, and lips without starving the background.
6. **Regions and cleanup.** Same-group pixels form 4-connected regions. Small regions are merged into the adjacent region with the closest mean Lab color (ties broken by longest shared border). Regions with at least 15% of their pixels inside the focus rectangle, or with high automatic detail importance, use much smaller area and thickness thresholds; low-detail slivers are cleaned more aggressively. A drawability pass repeats until only non-protected slivers are merged.
7. **Pencil tones and same-shade merging.** Each region's mean lightness goes through detail-aware local contrast, auto-levels, contrast clip, gamma, and shade quantization. Adjacent regions that end up with the same pencil shade are then joined into one maximal 4-connected segment before vectorization, so each filled shade is a single merged shape rather than several same-colour pieces sharing redundant outlines.
8. **Vector geometry and edge antialiasing.** Shared boundaries are traced once as a planar network of half-edges. Chains between junctions are simplified with Ramer–Douglas–Peucker and validated for crossings, overlaps, and non-junction touches; if invalid, the tolerance is halved and retried. Region loops (including holes) are assembled from the shared chains. When **Edge antialiasing** is above zero, each dense raw chain gets endpoint-preserving binomial smoothing followed by subpixel simplification, and region loops are assembled from the same smoothed shared chains. This turns stair-stepped or noise-jagged boundaries from low-quality photos into smooth fractional-coordinate paths while keeping junctions pinned and neighbouring regions exactly shared. The preview and exported SVG draw these smoothed loops/chains with geometric-precision antialiasing.
9. **Tone output.** Regions retain their combined mean lightness and detail after merging. Light tones receive low shade codes (1 = bare paper, then light grades); dark tones receive high codes (dark pencils).

### Tone bands (legacy)

1. **Working grayscale.** The image is converted to Rec. 709 luma.
2. **Tone preparation.** Optional Gaussian blur, percentile auto-levels, and gamma produce normalized tones.
3. **Segmentation.** Tones are quantized into evenly spaced grey targets. Pixels are grouped into 4-connected regions per shade. Regions below the minimum area are merged into the adjacent region with the closest mean tone, the merged shade is recalculated, and adjacent equal-shade regions are combined. This repeats until no region is too small.

### Shared finishing steps

- **Label placement.** A chamfer distance transform finds a large inscribed circle in each region, preferring the one nearest the region centroid. Labels are sized to fit a conservative text box inside that circle, using a 6–12 pt range at print scale. Regions too thin to hold a legible number are left unnumbered; the preview shows region, numbered, and omitted counts beneath the legend.
- **Shared sheet layout.** Page geometry, print-scale label fitting, omission counts, legend entries, and target greys are computed once in `pencil_core` for both the live preview and HTML export. The in-app preview paints the vector figure and legend directly with `QPainter`; it does not embed a browser or require QtSvg.
- **HTML output.** Inline SVG is laid out for A4/Letter with print CSS. Outlines are drawn once as shared chains; region fills use even-odd paths for holes. Legend swatches show the target grey and a suggested pencil grade (levels from 2H to 8B). The geometry is independent of the display locale.

Shade numbers are **shade codes**, not unique region IDs: every region marked `3` gets the same suggested pencil treatment. In Color shapes mode adjacent regions that receive the same shade code are merged into one region, regardless of whether their original hues differed.

### Live preview scheduling

A single `PreviewController` owns the background worker shared by previews and exports:

- The Fidelity combo in the **Basic** settings tab chooses the segmentation resolution: **Draft** caps preview and export at 900 px, while **Default Fidelity** uses the selected Working size.
- The app runs one preview pass at the chosen fidelity instead of showing a draft and then a refined update. The previous preview stays visible while the new result is prepared, so changing settings such as the focus area produces a single stable update.
- **Draft** can look cleaner or smoother on noisy or low-quality photos because fewer pixels suppress grain and pixel-based smoothing/cleanup thresholds have more relative effect at 900 px. Because Draft also applies to export, the generated worksheet matches the Draft preview.
- Internally `PreviewController` still supports an automatic draft-then-refined mode (covered by its tests); the app disables it with `setDraftPreviewEnabled(false)` so the Fidelity combo is an explicit, single-pass choice.
- Only the newest request may update the UI; superseded results are discarded instead of queued.
- Output-layout changes reuse the cached vector document. In Color shapes mode, both shape settings (mode, working size, color detail, edge smoothing, region size, boundary smoothing, antialiasing, focus rectangle) and tone settings (auto levels, contrast clip, gamma, shade levels) rerun segmentation because same-shade merging depends on the final tones.
- Export takes priority, uses the active fidelity settings (Draft capped at 900 px or Default working size), and pauses preview work until it finishes.
- Closing cancels pending preview work and waits for any in-flight worker.

No preview job locks the settings or shows a busy cursor; only HTML export does.

## Tests

```sh
ctest --preset release --output-on-failure
```

The test suite covers:

- image flattening, luma, color working images, downsampling, and no-upscale behavior;
- tone stretching, gamma, clipping fallback, quantization, 4-connectivity, tone region merging, and random-image invariants;
- color shapes: adjacent same-shade regions merging into one segment, gradient posterization, color-region invariant checks, region-area cleanup, and a pixel-by-pixel check that assembled loops tile the color segmentation exactly;
- color tone assignment with auto-levels, gamma, and shade levels, verifying that dark regions receive darker pencil codes and that raw lightness is retained;
- focus-aware segmentation: a subtle thin stripe survives only when covered by the focus rectangle, a high-contrast thin feature survives outside the focus rectangle through the importance-aware cleanup, and an auto-detected detailed skin zone preserves separate eye and mouth segments without a focus rectangle;
- the legacy Tone bands pipeline end-to-end;
- shared-chain vectorization, loops, holes, checkerboards, tolerance fallback, segmentation tiling, and subpixel anti-aliased boundary loops for staircase edges;
- label placement and HTML structure, escaping, print dimensions, inline SVG well-formedness, determinism, locale independence, and shared preview/export layout decisions;
- INI round-trips, invalid-value handling, non-finite inputs, preservation of unknown keys, segmentation-mode validation, and preview-mode persistence;
- live-preview scheduling: explicit single-pass fidelity mode, internal draft/refined sequencing, single refined UI updates after focus/settings changes once a preview is visible, small-source shortcuts, rapid-change coalescing, stale-result rejection, cached layout-only updates, color tone changes reanalyzing for same-shade merging, shape changes that do reanalyze (including edge antialiasing), focus changes that do reanalyze, working-size growth reusing a draft then refining, Tone bands reanalysis, export priority and preview resumption, and source switching/cleanup;
- drag-and-drop acceptance/rejection, preview mode switching, status text, offscreen rendering of all three preview modes, and the focus tool (drag emits a normalized rectangle, Clear emits focusCleared, overlay renders, and the tool disables outside Color shapes mode).

Generated HTML was printed to PDF with Chromium at A4 and Letter, portrait and landscape. The live preview was checked in the running app under Xvfb, including Color shapes on Reference and Worksheet views, dragging and clearing a focus rectangle over a portrait, instant retoning after changing shade levels, color-detail updates with draft/refined status, switching to Tone bands, export, and preview-mode persistence.

## Project layout

```
CMakeLists.txt, CMakePresets.json
src/
  main.cpp
  core/          image loading, tone/color segmentation, shared sheet layout, HTML (pencil_core)
  app/           settings model, preview controller/pane, main window, Qt Designer .ui forms
tests/
  test_core.cpp
  test_settings.cpp
  test_ui.cpp
  test_preview_controller.cpp
```

`pencil_core` has no widget dependencies. `PreviewController` runs preview and export jobs on a worker thread via `QtConcurrent::run`; preview updates never lock the UI, while an HTML export disables editing until it finishes, and output is committed atomically with `QSaveFile`.

## Performance notes

On the development machine with the 2667 × 4000 Santorini sample, Release color-shape preview generation measured roughly:

- draft at 900 px: ~0.35 s
- refined at 1600 px: ~1.0 s
- refined at 3000 px: ~3.2 s

Tone bands at 1600 px is roughly 0.3 s. The draft/refined scheduler exists so color segmentation stays responsive while editing; the 3000 px maximum is intentionally a slower high-detail setting.

## Known limits

- Focus placement is manual. The automatic portrait zone is a heuristic skin-color and detail-density detector, not a learned face detector: unusual lighting, heavy makeup, very dark or very light skin tones, or small faces may not trigger it, in which case a focus rectangle is still the reliable option. A repeated background pattern can also attract high-detail protection.
- Focus regions and high-detail slivers may be too small for a legible number; they keep their outlines and are included in the reference page. The preview count line shows how many regions are unnumbered.
- Luminance weighting, the skin-zone heuristic, local tone adaptation, and the focus/importance thresholds are tuned image-processing heuristics, not a learned portrait model. Results vary with lighting, skin contrast, glasses, and pose.
- Adjacent objects with the same color and lighting still merge in Color shapes mode. Segmentation finds visible color/lightness boundaries; it does not understand objects semantically.
- Greyscale cannot show hue. Differently colored regions with equal lightness share a pencil grade and are distinguished by outlines and numbers.
- Color detail sets the coarse palette, with a local palette inside an auto-detected detailed skin zone. Very small, rare colors can still fall below the area/thickness cleanup; raising **Color detail** and lowering **Min region area** usually preserves more, at the cost of more regions to shade.
- Pencil grades are suggestions only; paper, pressure, and sharpening change the actual tone. Use the reference page for target values.
- The live preview renders the printable figure and legend natively, not the full HTML page. Browser font metrics and page chrome can differ slightly; the exported HTML remains the authority for exact print layout.
- **Draft** fidelity can look smoother/cleaner than **Default Fidelity** on low-quality photos because the 900 px cap hides fine noise. Select Draft on the Basic tab to keep that look in both the preview and exported worksheet, or raise **Edge smoothing** / **Edge antialiasing** (Advanced Options) in Default Fidelity.
- In-flight preview jobs are superseded rather than interrupted. A refined pass at the maximum 3000 px working size can take a few seconds before the next draft appears if settings change immediately afterward.
- The app has no preview zoom/pan, manual region merge/split, presets, undo, batch mode, or direct PDF export; use the browser's print-to-PDF feature.
- Extremely noisy/dithered images with the minimum region area set to zero can create very large numbers of regions and consume significant memory. Lower the working size or raise the minimum region area for those images.
