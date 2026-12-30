#include "core/HtmlWriter.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>
#include <vector>

namespace pencil {
namespace {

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

void appendSmoothCoord(std::string &out, double value)
{
    if (!std::isfinite(value))
        value = 0.0;
    double rounded = std::round(value * 100.0) / 100.0;
    if (std::abs(rounded) < 0.005)
        rounded = 0.0;
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), rounded, std::chars_format::fixed, 2);
    std::size_t length = static_cast<std::size_t>(result.ptr - buffer);
    while (length > 1 && buffer[length - 1] == '0')
        --length;
    if (length > 1 && buffer[length - 1] == '.')
        --length;
    out.append(buffer, length);
}

void appendSmoothLoopPath(std::string &path, const std::vector<SmoothPoint> &loop)
{
    if (loop.size() < 4)
        return;
    std::size_t count = loop.size();
    if (loop.front() == loop.back())
        --count;
    if (count < 3)
        return;
    path += 'M';
    appendSmoothCoord(path, loop[0].x);
    path += ' ';
    appendSmoothCoord(path, loop[0].y);
    for (std::size_t i = 1; i < count; ++i) {
        path += 'L';
        appendSmoothCoord(path, loop[i].x);
        path += ' ';
        appendSmoothCoord(path, loop[i].y);
    }
    path += 'Z';
}

void appendSmoothChainPath(std::string &path, const std::vector<SmoothPoint> &points)
{
    if (points.size() < 2)
        return;
    path += 'M';
    appendSmoothCoord(path, points[0].x);
    path += ' ';
    appendSmoothCoord(path, points[0].y);
    for (std::size_t i = 1; i < points.size(); ++i) {
        path += 'L';
        appendSmoothCoord(path, points[i].x);
        path += ' ';
        appendSmoothCoord(path, points[i].y);
    }
    if (points.front() == points.back())
        path += 'Z';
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

std::string buildLegend(const SheetLayout &layout)
{
    std::string html;
    html += "<ul class=\"legend\">\n";
    for (const LegendEntry &entry : layout.legend) {
        html += "<li><span class=\"swatch\" style=\"background-color:";
        html += htmlColor(entry.gray);
        html += "\"></span><span><strong>";
        appendInt(html, entry.code);
        html += "</strong> &#183; ";
        html += escaped(entry.label);
        html += "</span></li>\n";
    }
    html += "</ul>\n";
    return html;
}

std::string buildWorksheetSvg(const VectorDocument &doc, const SheetLayout &layout)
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
    svg += "mm\" role=\"img\" aria-label=\"Numbered shading worksheet\" shape-rendering=\"geometricPrecision\">\n";
    svg += "<rect x=\"0\" y=\"0\" width=\"";
    appendInt(svg, doc.width);
    svg += "\" height=\"";
    appendInt(svg, doc.height);
    svg += "\" fill=\"#ffffff\"/>\n";

    const double strokePx = std::max(0.05, layout.lineWidthMm / std::max(1e-6, layout.worksheetScale));
    svg += "<g fill=\"none\" stroke=\"#262626\" stroke-width=\"";
    svg += fixed(strokePx, 2);
    svg += "\" stroke-linejoin=\"round\" stroke-linecap=\"round\">\n";
    for (const BoundaryChain &chain : doc.chains) {
        if (chain.points.size() < 2)
            continue;
        svg += "<path d=\"";
        if (!chain.smoothPoints.empty())
            appendSmoothChainPath(svg, chain.smoothPoints);
        else
            appendChainPath(svg, chain.points);
        svg += "\"/>\n";
    }
    svg += "</g>\n";

    svg += "<g fill=\"#111111\" font-family=\"Arial, Helvetica, sans-serif\" font-weight=\"600\" text-anchor=\"middle\">\n";
    for (const PlacedLabel &label : layout.labels) {
        svg += "<text x=\"";
        svg += fixed(label.x, 1);
        svg += "\" y=\"";
        svg += fixed(label.y, 1);
        svg += "\" font-size=\"";
        svg += fixed(label.fontPx, 2);
        svg += "\" dy=\"0.35em\">";
        appendInt(svg, label.code);
        svg += "</text>\n";
    }
    svg += "</g>\n</svg>\n";
    return svg;
}

std::string buildReferenceSvg(const VectorDocument &doc, const SheetLayout &layout)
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
    svg += "mm\" role=\"img\" aria-label=\"Greyscale tone reference\" shape-rendering=\"geometricPrecision\">\n";
    svg += "<rect x=\"0\" y=\"0\" width=\"";
    appendInt(svg, doc.width);
    svg += "\" height=\"";
    appendInt(svg, doc.height);
    svg += "\" fill=\"#ffffff\"/>\n";

    for (const RegionGeometry &region : doc.regions) {
        std::string path;
        if (!region.smoothLoops.empty()) {
            for (const auto &loop : region.smoothLoops)
                appendSmoothLoopPath(path, loop);
        } else {
            for (const auto &loop : region.loops)
                appendLoopPath(path, loop);
        }
        if (path.empty())
            continue;
        svg += "<path fill=\"";
        svg += htmlColor(shadeGray(region.shade, doc.shadeLevels));
        svg += "\" fill-rule=\"evenodd\" d=\"";
        svg += path;
        svg += "\"/>\n";
    }

    const double strokePx = std::max(0.05, layout.lineWidthMm * 0.65 / std::max(1e-6, layout.referenceScale));
    svg += "<g fill=\"none\" stroke=\"#303030\" stroke-width=\"";
    svg += fixed(strokePx, 2);
    svg += "\" stroke-linejoin=\"round\" stroke-linecap=\"round\">\n";
    for (const BoundaryChain &chain : doc.chains) {
        if (chain.points.size() < 2)
            continue;
        svg += "<path d=\"";
        if (!chain.smoothPoints.empty())
            appendSmoothChainPath(svg, chain.smoothPoints);
        else
            appendChainPath(svg, chain.points);
        svg += "\"/>\n";
    }
    svg += "</g>\n</svg>\n";
    return svg;
}

} // namespace

QByteArray renderWorksheetHtml(const VectorDocument &document, const SheetLayout &layout, const HtmlOptions &options,
                               HtmlStats *stats)
{
    if (stats)
        *stats = HtmlStats{};
    if (document.width <= 0 || document.height <= 0 || document.shadeLevels < 2 || document.regions.empty())
        return {};

    const bool includeReference = options.includeReference;
    const std::string legend = buildLegend(layout);
    const std::string worksheetSvg = buildWorksheetSvg(document, layout);
    const std::string referenceSvg = buildReferenceSvg(document, layout);
    const std::string title = escaped(options.title.isEmpty() ? QStringLiteral("Paint by Pencil") : options.title);
    const std::string details = escaped(options.detailsText);
    const int labeled = static_cast<int>(layout.labels.size());
    const int omitted = layout.omittedLabels;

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
    html += fixed(layout.marginMm, 2);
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
        if (includeReference)
            html += "; match it against the shaded reference page.";
        else
            html += "; try fewer shade levels or a larger minimum region area.";
    } else {
        html += "All regions are numbered. Follow the key, and shade gently so the outlines and numbers remain visible.";
    }
    html += "</p>\n</section>\n";

    if (includeReference) {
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
        html += fixed(layout.lineWidthMm, 2);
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

QByteArray renderWorksheetHtml(const VectorDocument &document, const HtmlOptions &options, HtmlStats *stats)
{
    OutputSettings output;
    output.paper = options.paper;
    output.orientation = options.orientation;
    output.lineWidthMm = options.lineWidthMm;
    output.includeReference = options.includeReference;
    const SheetLayout layout = layoutSheet(document, output);
    return renderWorksheetHtml(document, layout, options, stats);
}

} // namespace pencil
