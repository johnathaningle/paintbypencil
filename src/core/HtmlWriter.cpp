#include "core/HtmlWriter.h"

#include "core/Validation.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <string>
#include <vector>

namespace pencil {
namespace {

constexpr double kMinLabelPt = 6.0;
constexpr double kMaxLabelPt = 12.0;
constexpr double kPtToMm = 25.4 / 72.0;
constexpr double kMarginMm = 12.0;

std::string utf8(const QString &text)
{
    const QByteArray bytes = text.toUtf8();
    return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size()));
}

std::string escaped(const QString &text)
{
    return utf8(text.toHtmlEscaped());
}

std::string fixed(double value, int precision)
{
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::fixed, precision);
    return std::string(buffer, result.ptr);
}

void appendInt(std::string &out, int value)
{
    char buffer[24];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    out.append(buffer, result.ptr);
}

std::string htmlColor(int value)
{
    static constexpr char digits[] = "0123456789abcdef";
    const int clamped = std::clamp(value, 0, 255);
    std::string color = "#000000";
    color[1] = digits[(clamped >> 4) & 0xf];
    color[2] = digits[clamped & 0xf];
    color[3] = digits[(clamped >> 4) & 0xf];
    color[4] = digits[clamped & 0xf];
    color[5] = digits[(clamped >> 4) & 0xf];
    color[6] = digits[clamped & 0xf];
    return color;
}

int grayLevel(int shade, int levels)
{
    if (levels <= 1)
        return 255;
    // Shade 0 (code 1) is bare white paper; the highest shade is black. The grey level is
    // the target reflectance printed in the reference and shown in legend swatches.
    const double fraction = static_cast<double>(levels - 1 - std::clamp(shade, 0, levels - 1))
                            / static_cast<double>(levels - 1);
    return static_cast<int>(std::lround(255.0 * fraction));
}

std::string gradeName(int shade, int levels)
{
    static constexpr std::array<const char *, 11> grades = {
        "2H", "H", "HB", "B", "2B", "3B", "4B", "5B", "6B", "7B", "8B"};
    if (shade <= 0 || levels <= 2)
        return {};
    const int steps = levels - 1; // 1..11 non-blank shades
    const double position = static_cast<double>(shade - 1) / static_cast<double>(std::max(1, steps - 1));
    const int index = std::clamp(static_cast<int>(std::lround(position * (static_cast<int>(grades.size()) - 1))),
                                 0, static_cast<int>(grades.size()) - 1);
    return grades[static_cast<std::size_t>(index)];
}

void appendLoopPath(std::string &path, const std::vector<LatticePoint> &loop)
{
    if (loop.size() < 4)
        return;
    std::size_t count = loop.size();
    if (loop.front() == loop.back())
        --count;
    if (count < 3)
        return;
    path += 'M';
    appendInt(path, loop[0].x);
    path += ' ';
    appendInt(path, loop[0].y);
    for (std::size_t i = 1; i < count; ++i) {
        path += 'L';
        appendInt(path, loop[i].x);
        path += ' ';
        appendInt(path, loop[i].y);
    }
    path += 'Z';
}

void appendChainPath(std::string &path, const std::vector<LatticePoint> &points)
{
    if (points.size() < 2)
        return;
    path += 'M';
    appendInt(path, points[0].x);
    path += ' ';
    appendInt(path, points[0].y);
    for (std::size_t i = 1; i < points.size(); ++i) {
        path += 'L';
        appendInt(path, points[i].x);
        path += ' ';
        appendInt(path, points[i].y);
    }
    if (points.front() == points.back())
        path += 'Z';
}

bool pointInsideRegion(const RegionGeometry &geometry, double px, double py)
{
    bool inside = false;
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

struct Layout {
    double pageWidthMm = 210.0;
    double pageHeightMm = 297.0;
    double innerWidthMm = 186.0;
    double innerHeightMm = 273.0;
    double worksheetScale = 1.0;         // mm per working pixel
    double worksheetWidthMm = 100.0;
    double worksheetHeightMm = 100.0;
    double referenceScale = 1.0;
    double referenceWidthMm = 100.0;
    double referenceHeightMm = 100.0;
    bool landscape = false;
};

Layout computeLayout(const VectorDocument &doc, const HtmlOptions &options, int usedShadeCount)
{
    Layout layout;
    double shortSide = 210.0;
    double longSide = 297.0;
    if (options.paper == QLatin1String("letter")) {
        shortSide = 215.9;
        longSide = 279.4;
    }
    const bool autoLandscape = doc.width > doc.height;
    layout.landscape = options.orientation == QLatin1String("landscape")
                       || (options.orientation == QLatin1String("auto") && autoLandscape);
    if (options.orientation == QLatin1String("portrait"))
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

    // Reserve room for the title, legend, note, and gaps. The legend uses auto-fit columns
    // no narrower than 33 mm, with 4 mm gaps; one-line items are about 4.4 mm tall.
    const int legendColumns = std::max(1, static_cast<int>(std::floor((layout.innerWidthMm + 4.0) / 37.0)));
    const int legendRows = std::max(1, (std::max(1, usedShadeCount) + legendColumns - 1) / legendColumns);
    const double legendHeightMm = legendRows * 4.4 + (legendRows - 1) * 1.4 + 3.0;

    const double w = static_cast<double>(std::max(1, doc.width));
    const double h = static_cast<double>(std::max(1, doc.height));
    const double wsBoxHeight = std::max(30.0, layout.innerHeightMm - (38.0 + legendHeightMm));
    layout.worksheetScale = std::min(layout.innerWidthMm / w, wsBoxHeight / h);
    layout.worksheetWidthMm = w * layout.worksheetScale;
    layout.worksheetHeightMm = h * layout.worksheetScale;

    const double refBoxHeight = std::max(30.0, layout.innerHeightMm - (48.0 + legendHeightMm));
    layout.referenceScale = std::min(layout.innerWidthMm / w, refBoxHeight / h);
    layout.referenceWidthMm = w * layout.referenceScale;
    layout.referenceHeightMm = h * layout.referenceScale;
    return layout;
}

std::string buildLegend(const VectorDocument &doc, const std::vector<uint8_t> &used)
{
    std::string html;
    html += "<ul class=\"legend\">\n";
    for (int shade = 0; shade < doc.shadeLevels; ++shade) {
        if (shade >= static_cast<int>(used.size()) || !used[static_cast<std::size_t>(shade)])
            continue;
        const int gray = grayLevel(shade, doc.shadeLevels);
        html += "<li><span class=\"swatch\" style=\"background-color:";
        html += htmlColor(gray);
        html += "\"></span><span><strong>";
        appendInt(html, shade + 1);
        html += "</strong> &#183; ";
        if (shade == 0) {
            html += "leave unshaded";
        } else {
            html += gradeName(shade, doc.shadeLevels);
            html += " pencil";
        }
        html += "</span></li>\n";
    }
    html += "</ul>\n";
    return html;
}

std::string buildWorksheetSvg(const VectorDocument &doc, const HtmlOptions &options,
                              const Layout &layout, int &labeled, int &omitted)
{
    std::string svg;
    svg += "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 ";
    appendInt(svg, doc.width);
    svg += ' ';
    appendInt(svg, doc.height);
    svg += "\" width=\"";
    svg += fixed(layout.worksheetWidthMm, 2);
    svg += "mm\" height=\"";
    svg += fixed(layout.worksheetHeightMm, 2);
    svg += "mm\" role=\"img\" aria-label=\"Numbered shading worksheet\">\n";
    svg += "<rect x=\"0\" y=\"0\" width=\"";
    appendInt(svg, doc.width);
    svg += "\" height=\"";
    appendInt(svg, doc.height);
    svg += "\" fill=\"#ffffff\"/>\n";

    const double strokePx = std::max(0.05, options.lineWidthMm / std::max(1e-6, layout.worksheetScale));
    svg += "<g fill=\"none\" stroke=\"#262626\" stroke-width=\"";
    svg += fixed(strokePx, 2);
    svg += "\" stroke-linejoin=\"round\" stroke-linecap=\"round\">\n";
    for (const BoundaryChain &chain : doc.chains) {
        if (chain.points.size() < 2)
            continue;
        svg += "<path d=\"";
        appendChainPath(svg, chain.points);
        svg += "\"/>\n";
    }
    svg += "</g>\n";

    const double minFontPx = kMinLabelPt * kPtToMm / std::max(1e-6, layout.worksheetScale);
    const double maxFontPx = std::max(minFontPx, kMaxLabelPt * kPtToMm / std::max(1e-6, layout.worksheetScale));
    svg += "<g fill=\"#111111\" font-family=\"Arial, Helvetica, sans-serif\" font-weight=\"600\" text-anchor=\"middle\">\n";

    labeled = 0;
    omitted = 0;
    for (std::size_t i = 0; i < doc.regions.size() && i < doc.labels.size(); ++i) {
        const LabelAnchor &anchor = doc.labels[i];
        const RegionGeometry &geometry = doc.regions[i];
        if (anchor.radius <= 0.5) {
            ++omitted;
            continue;
        }
        const int code = geometry.shade + 1;
        const int digits = code >= 10 ? 2 : 1;
        // Keep a conservative text box inside the available circle: half-width 0.32 * digits * F,
        // half-height 0.36 * F, fitted at 85% of the safe radius.
        const double halfWidthFactor = 0.32 * digits;
        const double halfHeightFactor = 0.36;
        const double diagonal = std::sqrt(halfWidthFactor * halfWidthFactor + halfHeightFactor * halfHeightFactor);
        double fontPx = std::min(maxFontPx, 0.85 * anchor.radius / diagonal);

        // The circle estimate is deliberately conservative, but also verify the actual text
        // box against the final region loops (which may contain holes). Shrink if a corner
        // would cross a boundary; omit the label if it cannot stay legible.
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
            ++omitted;
            continue;
        }
        svg += "<text x=\"";
        svg += fixed(anchor.x, 1);
        svg += "\" y=\"";
        svg += fixed(anchor.y, 1);
        svg += "\" font-size=\"";
        svg += fixed(fontPx, 2);
        svg += "\" dy=\"0.35em\">";
        appendInt(svg, code);
        svg += "</text>\n";
        ++labeled;
    }
    svg += "</g>\n</svg>\n";
    return svg;
}

std::string buildReferenceSvg(const VectorDocument &doc, const HtmlOptions &options, const Layout &layout)
{
    std::string svg;
    svg += "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 ";
    appendInt(svg, doc.width);
    svg += ' ';
    appendInt(svg, doc.height);
    svg += "\" width=\"";
    svg += fixed(layout.referenceWidthMm, 2);
    svg += "mm\" height=\"";
    svg += fixed(layout.referenceHeightMm, 2);
    svg += "mm\" role=\"img\" aria-label=\"Greyscale tone reference\">\n";
    svg += "<rect x=\"0\" y=\"0\" width=\"";
    appendInt(svg, doc.width);
    svg += "\" height=\"";
    appendInt(svg, doc.height);
    svg += "\" fill=\"#ffffff\"/>\n";

    std::vector<uint8_t> used(static_cast<std::size_t>(std::max(0, doc.shadeLevels)), 0);
    for (const RegionGeometry &region : doc.regions) {
        if (region.shade >= 0 && region.shade < doc.shadeLevels)
            used[static_cast<std::size_t>(region.shade)] = 1;
        std::string path;
        for (const auto &loop : region.loops)
            appendLoopPath(path, loop);
        if (path.empty())
            continue;
        svg += "<path fill=\"";
        svg += htmlColor(grayLevel(region.shade, doc.shadeLevels));
        svg += "\" fill-rule=\"evenodd\" d=\"";
        svg += path;
        svg += "\"/>\n";
    }

    const double strokePx = std::max(0.05, options.lineWidthMm * 0.65 / std::max(1e-6, layout.referenceScale));
    svg += "<g fill=\"none\" stroke=\"#303030\" stroke-width=\"";
    svg += fixed(strokePx, 2);
    svg += "\" stroke-linejoin=\"round\" stroke-linecap=\"round\">\n";
    for (const BoundaryChain &chain : doc.chains) {
        if (chain.points.size() < 2)
            continue;
        svg += "<path d=\"";
        appendChainPath(svg, chain.points);
        svg += "\"/>\n";
    }
    svg += "</g>\n</svg>\n";
    return svg;
}

} // namespace

QByteArray renderWorksheetHtml(const VectorDocument &document, const HtmlOptions &options, HtmlStats *stats)
{
    if (stats)
        *stats = HtmlStats{};
    if (document.width <= 0 || document.height <= 0 || document.shadeLevels < 2 || document.regions.empty())
        return {};

    HtmlOptions safe = options;
    if (safe.paper != QLatin1String("a4") && safe.paper != QLatin1String("letter"))
        safe.paper = QStringLiteral("a4");
    if (safe.orientation != QLatin1String("auto") && safe.orientation != QLatin1String("portrait")
        && safe.orientation != QLatin1String("landscape"))
        safe.orientation = QStringLiteral("auto");
    safe.lineWidthMm = std::clamp(safe.lineWidthMm, kMinLineWidthMm, kMaxLineWidthMm);

    std::vector<uint8_t> used(static_cast<std::size_t>(document.shadeLevels), 0);
    for (const RegionGeometry &region : document.regions) {
        if (region.shade >= 0 && region.shade < document.shadeLevels)
            used[static_cast<std::size_t>(region.shade)] = 1;
    }
    const int usedShadeCount = static_cast<int>(std::count(used.begin(), used.end(), uint8_t{1}));
    const Layout layout = computeLayout(document, safe, usedShadeCount);
    const std::string legend = buildLegend(document, used);

    int labeled = 0;
    int omitted = 0;
    const std::string worksheetSvg = buildWorksheetSvg(document, safe, layout, labeled, omitted);
    const std::string referenceSvg = buildReferenceSvg(document, safe, layout);
    const std::string title = escaped(safe.title.isEmpty() ? QStringLiteral("Paint by Pencil") : safe.title);
    const std::string details = escaped(safe.detailsText);

    std::string html;
    html.reserve(worksheetSvg.size() + referenceSvg.size() + 8192);
    html += "<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n";
    html += "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n";
    html += "<title>";
    html += title;
    html += " &#183; Paint by Pencil</title>\n<style>\n";
    html += ":root { --ink:#1b1b1b; --muted:#555555; }\n";
    html += "* { box-sizing: border-box; }\n";
    html += "html, body { margin:0; padding:0; }\n";
    html += "body { background:#d9d9d9; color:var(--ink); font-family:-apple-system, BlinkMacSystemFont, \"Segoe UI\", Roboto, Helvetica, Arial, sans-serif; -webkit-print-color-adjust:exact; print-color-adjust:exact; }\n";
    html += ".sheet { width:";
    html += fixed(layout.pageWidthMm, 2);
    html += "mm; height:";
    html += fixed(layout.pageHeightMm, 2);
    html += "mm; padding:";
    html += fixed(kMarginMm, 2);
    html += "mm; background:#ffffff; margin:8mm auto; box-shadow:0 2px 14px rgba(0,0,0,0.22); overflow:hidden; position:relative; page-break-after:always; break-after:page; }\n";
    html += ".sheet:last-child { page-break-after:auto; break-after:auto; }\n";
    html += "h1 { font-size:16pt; line-height:1.15; margin:0 0 1.2mm; font-weight:650; white-space:nowrap; overflow:hidden; text-overflow:ellipsis; }\n";
    html += ".subtitle { font-size:8.5pt; line-height:1.3; color:var(--muted); margin:0 0 4mm; }\n";
    html += ".figure { margin:0 0 3.5mm; text-align:center; line-height:0; }\n";
    html += ".figure svg { display:inline-block; }\n";
    html += ".legend { list-style:none; display:grid; grid-template-columns:repeat(auto-fit, minmax(33mm, 1fr)); gap:1.4mm 4mm; padding:0; margin:0; font-size:8pt; line-height:1.25; }\n";
    html += ".legend li { display:flex; align-items:center; gap:1.5mm; min-width:0; }\n";
    html += ".swatch { display:inline-block; width:4.4mm; height:4.4mm; flex:0 0 auto; border:0.2mm solid #444444; }\n";
    html += ".note { font-size:7.5pt; color:var(--muted); margin:3mm 0 0; line-height:1.35; }\n";
    html += ".meta { font-size:8pt; color:var(--muted); margin:2.2mm 0 0; line-height:1.4; }\n";
    html += "@page { size:";
    html += fixed(layout.pageWidthMm, 2);
    html += "mm ";
    html += fixed(layout.pageHeightMm, 2);
    html += "mm; margin:0; }\n";
    html += "@media print { body { background:#ffffff; } .sheet { margin:0; box-shadow:none; } }\n";
    html += "</style>\n</head>\n<body>\n";

    // Worksheet sheet.
    html += "<section class=\"sheet worksheet\">\n<h1>";
    html += title;
    html += "</h1>\n<p class=\"subtitle\">Shade each numbered region with the pencil grade shown for it in the key. A white swatch means leave that region unshaded.</p>\n";
    html += "<div class=\"figure\">\n";
    html += worksheetSvg;
    html += "</div>\n";
    html += legend;
    html += "<p class=\"note\">";
    if (omitted > 0) {
        appendInt(html, omitted);
        html += omitted == 1 ? " tiny region is too narrow for a legible number" : " tiny regions are too narrow for legible numbers";
        if (safe.includeReference)
            html += "; match it against the shaded reference page.";
        else
            html += "; try fewer shade levels or a larger minimum region area.";
    } else {
        html += "All regions are numbered. Follow the key, and shade gently so the outlines and numbers remain visible.";
    }
    html += "</p>\n</section>\n";

    if (safe.includeReference) {
        html += "<section class=\"sheet reference\">\n<h1>Tone reference</h1>\n";
        html += "<p class=\"subtitle\">Greyscale target for the worksheet. Use it to check a region when pencil tests differ from the swatches.</p>\n";
        html += "<div class=\"figure\">\n";
        html += referenceSvg;
        html += "</div>\n";
        html += legend;
        html += "<p class=\"meta\">";
        if (!details.empty()) {
            html += details;
            html += " &#183; ";
        }
        appendInt(html, static_cast<int>(document.regions.size()));
        html += document.regions.size() == 1 ? " region" : " regions";
        html += " &#183; ";
        appendInt(html, document.shadeLevels);
        html += " shade levels &#183; ";
        if (labeled > 0)
            appendInt(html, labeled);
        else
            html += "no";
        html += " numbered &#183; outline ";
        html += fixed(safe.lineWidthMm, 2);
        html += " mm</p>\n";
        html += "<p class=\"note\">Pencil grades are starting suggestions; paper, pressure, and sharpening change the resulting tone. The swatches show the intended greyscale value.</p>\n";
        html += "</section>\n";
    }

    html += "</body>\n</html>\n";

    if (stats) {
        stats->labeledRegions = labeled;
        stats->omittedLabels = omitted;
        stats->mmPerPixel = layout.worksheetScale;
    }
    return QByteArray(html.data(), static_cast<qsizetype>(html.size()));
}

} // namespace pencil
