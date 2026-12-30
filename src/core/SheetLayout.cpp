#include "core/SheetLayout.h"

#include "core/Validation.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace pencil {
namespace {

constexpr double kMinLabelPt = 6.0;
constexpr double kMaxLabelPt = 12.0;
constexpr double kPtToMm = 25.4 / 72.0;
constexpr double kMarginMm = 12.0;

QString gradeName(int shade, int levels)
{
    static constexpr std::array<const char *, 11> grades = {
        "2H", "H", "HB", "B", "2B", "3B", "4B", "5B", "6B", "7B", "8B"};
    if (shade <= 0 || levels <= 2)
        return {};
    const int steps = levels - 1; // 1..11 non-blank shades
    const double position = static_cast<double>(shade - 1) / static_cast<double>(std::max(1, steps - 1));
    const int index = std::clamp(static_cast<int>(std::lround(position * (static_cast<int>(grades.size()) - 1))),
                                 0, static_cast<int>(grades.size()) - 1);
    return QString::fromLatin1(grades[static_cast<std::size_t>(index)]);
}

bool pointInsideRegion(const RegionGeometry &geometry, double px, double py)
{
    bool inside = false;
    if (!geometry.smoothLoops.empty()) {
        for (const auto &loop : geometry.smoothLoops) {
            if (loop.size() < 4)
                continue;
            for (std::size_t i = 0; i + 1 < loop.size(); ++i) {
                const SmoothPoint &a = loop[i];
                const SmoothPoint &b = loop[i + 1];
                if ((a.y > py) != (b.y > py)) {
                    const double crossingX = a.x + (py - a.y) * (b.x - a.x) / (b.y - a.y);
                    if (px < crossingX)
                        inside = !inside;
                }
            }
        }
        return inside;
    }
    for (const auto &loop : geometry.loops) {
        if (loop.size() < 4)
            continue;
        for (std::size_t i = 0; i + 1 < loop.size(); ++i) {
            const LatticePoint &a = loop[i];
            const LatticePoint &b = loop[i + 1];
            if ((a.y > py) != (b.y > py)) {
                const double crossingX = static_cast<double>(a.x)
                                         + (py - a.y) * (b.x - a.x) / (b.y - a.y);
                if (px < crossingX)
                    inside = !inside;
            }
        }
    }
    return inside;
}

} // namespace

int shadeGray(int shade, int levels)
{
    if (levels <= 1)
        return 255;
    // Shade 0 (code 1) is bare white paper; the highest shade is black.
    const double fraction = static_cast<double>(levels - 1 - std::clamp(shade, 0, levels - 1))
                            / static_cast<double>(levels - 1);
    return static_cast<int>(std::lround(255.0 * fraction));
}

SheetLayout layoutSheet(const VectorDocument &document, const OutputSettings &outputSettings)
{
    SheetLayout layout;
    if (document.width <= 0 || document.height <= 0 || document.regions.empty() || document.shadeLevels < 2)
        return layout;

    OutputSettings out = outputSettings;
    validate(out);
    layout.lineWidthMm = out.lineWidthMm;

    double shortSide = 210.0;
    double longSide = 297.0;
    if (out.paper == QLatin1String("letter")) {
        shortSide = 215.9;
        longSide = 279.4;
    }
    const bool autoLandscape = document.width > document.height;
    layout.landscape = out.orientation == QLatin1String("landscape")
                       || (out.orientation == QLatin1String("auto") && autoLandscape);
    if (out.orientation == QLatin1String("portrait"))
        layout.landscape = false;

    if (layout.landscape) {
        layout.pageWidthMm = longSide;
        layout.pageHeightMm = shortSide;
    } else {
        layout.pageWidthMm = shortSide;
        layout.pageHeightMm = longSide;
    }
    layout.innerWidthMm = layout.pageWidthMm - 2.0 * kMarginMm;
    layout.innerHeightMm = layout.pageHeightMm - 2.0 * kMarginMm;

    // Legend: only used shades, in ascending code order.
    std::vector<uint8_t> used(static_cast<std::size_t>(document.shadeLevels), 0);
    for (const RegionGeometry &region : document.regions) {
        if (region.shade >= 0 && region.shade < document.shadeLevels)
            used[static_cast<std::size_t>(region.shade)] = 1;
    }
    for (int shade = 0; shade < document.shadeLevels; ++shade) {
        if (!used[static_cast<std::size_t>(shade)])
            continue;
        LegendEntry entry;
        entry.shade = shade;
        entry.code = shade + 1;
        entry.gray = shadeGray(shade, document.shadeLevels);
        entry.label = shade == 0 ? QStringLiteral("leave unshaded")
                                 : gradeName(shade, document.shadeLevels) + QStringLiteral(" pencil");
        layout.legend.push_back(std::move(entry));
    }

    // Reserve room for the title, legend, note, and gaps. The legend uses auto-fit columns
    // no narrower than 33 mm, with 4 mm gaps; one-line items are about 4.4 mm tall.
    const int usedShadeCount = static_cast<int>(layout.legend.size());
    const int legendColumns = std::max(1, static_cast<int>(std::floor((layout.innerWidthMm + 4.0) / 37.0)));
    const int legendRows = std::max(1, (std::max(1, usedShadeCount) + legendColumns - 1) / legendColumns);
    const double legendHeightMm = legendRows * 4.4 + (legendRows - 1) * 1.4 + 3.0;

    const double w = static_cast<double>(std::max(1, document.width));
    const double h = static_cast<double>(std::max(1, document.height));
    const double wsBoxHeight = std::max(30.0, layout.innerHeightMm - (38.0 + legendHeightMm));
    layout.worksheetScale = std::min(layout.innerWidthMm / w, wsBoxHeight / h);
    layout.worksheetWidthMm = w * layout.worksheetScale;
    layout.worksheetHeightMm = h * layout.worksheetScale;

    const double refBoxHeight = std::max(30.0, layout.innerHeightMm - (48.0 + legendHeightMm));
    layout.referenceScale = std::min(layout.innerWidthMm / w, refBoxHeight / h);
    layout.referenceWidthMm = w * layout.referenceScale;
    layout.referenceHeightMm = h * layout.referenceScale;

    // Labels use print-scale type sizes, so paper/orientation changes can change which
    // labels fit. Keep a conservative text box inside the safe circle.
    const double minFontPx = kMinLabelPt * kPtToMm / std::max(1e-6, layout.worksheetScale);
    const double maxFontPx = std::max(minFontPx, kMaxLabelPt * kPtToMm / std::max(1e-6, layout.worksheetScale));

    for (std::size_t i = 0; i < document.regions.size() && i < document.labels.size(); ++i) {
        const LabelAnchor &anchor = document.labels[i];
        const RegionGeometry &geometry = document.regions[i];
        if (anchor.radius <= 0.5) {
            ++layout.omittedLabels;
            continue;
        }
        const int code = geometry.shade + 1;
        const int digits = code >= 10 ? 2 : 1;
        // Half-width 0.32 * digits * F, half-height 0.36 * F, fitted at 85% of the safe radius.
        const double halfWidthFactor = 0.32 * digits;
        const double halfHeightFactor = 0.36;
        const double diagonal = std::sqrt(halfWidthFactor * halfWidthFactor + halfHeightFactor * halfHeightFactor);
        double fontPx = std::min(maxFontPx, 0.85 * anchor.radius / diagonal);

        // Also verify the actual text box against the final region loops (which may contain
        // holes). Shrink if a corner would cross a boundary; omit if it cannot stay legible.
        bool fits = false;
        for (int attempt = 0; attempt < 5 && fontPx + 1e-9 >= minFontPx; ++attempt) {
            const double halfW = halfWidthFactor * fontPx + 0.75;
            const double halfH = halfHeightFactor * fontPx + 0.75;
            if (pointInsideRegion(geometry, anchor.x, anchor.y)
                && pointInsideRegion(geometry, anchor.x - halfW, anchor.y - halfH)
                && pointInsideRegion(geometry, anchor.x + halfW, anchor.y - halfH)
                && pointInsideRegion(geometry, anchor.x - halfW, anchor.y + halfH)
                && pointInsideRegion(geometry, anchor.x + halfW, anchor.y + halfH)) {
                fits = true;
                break;
            }
            fontPx *= 0.88;
        }
        if (!fits) {
            ++layout.omittedLabels;
            continue;
        }
        PlacedLabel label;
        label.region = static_cast<int>(i);
        label.code = code;
        label.x = anchor.x;
        label.y = anchor.y;
        label.fontPx = fontPx;
        layout.labels.push_back(label);
    }

    return layout;
}

} // namespace pencil
