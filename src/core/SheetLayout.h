#pragma once

#include "core/Types.h"

#include <QString>

#include <memory>
#include <vector>

namespace pencil {

struct LegendEntry {
    int shade = 0;          // 0-based shade index
    int code = 0;           // printed shade code, shade + 1
    int gray = 255;         // target reflectance, 0 = black, 255 = white
    QString label;          // "leave unshaded" or "<grade> pencil"
};

struct PlacedLabel {
    int region = -1;
    int code = 0;
    double x = 0.0;         // working pixel coordinates
    double y = 0.0;
    double fontPx = 0.0;    // font size in working pixels at print scale
};

// Print geometry shared by the HTML writer and the live preview. All lengths except label
// coordinates/font sizes are millimetres.
struct SheetLayout {
    double pageWidthMm = 210.0;
    double pageHeightMm = 297.0;
    double marginMm = 12.0;
    double innerWidthMm = 186.0;
    double innerHeightMm = 273.0;
    bool landscape = false;

    double worksheetScale = 1.0;          // mm per working pixel
    double worksheetWidthMm = 100.0;
    double worksheetHeightMm = 100.0;

    double referenceScale = 1.0;          // mm per working pixel
    double referenceWidthMm = 100.0;
    double referenceHeightMm = 100.0;

    double lineWidthMm = 0.25;
    std::vector<LegendEntry> legend;
    std::vector<PlacedLabel> labels;      // labels that fit at print scale
    int omittedLabels = 0;
};

// Immutable preview payload: the vector geometry plus the print layout/label decisions that
// the HTML export would use for the same document and output settings.
struct SheetScene {
    std::shared_ptr<const VectorDocument> document;
    SheetLayout layout;
};

// Target reflectance for a shade code: 255 (bare white paper) for shade 0 down to 0 for the
// darkest shade.
int shadeGray(int shade, int levels);

// Compute page geometry, print-scale label placement, omission count, and legend entries.
// OutputSettings values are validated and clamped.
SheetLayout layoutSheet(const VectorDocument &document, const OutputSettings &output);

} // namespace pencil
