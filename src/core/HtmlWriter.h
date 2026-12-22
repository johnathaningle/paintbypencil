#pragma once

#include "core/Types.h"

#include <QByteArray>
#include <QString>

namespace pencil {

struct HtmlOptions {
    QString title = QStringLiteral("Paint by Pencil");
    QString detailsText;                 // optional one-line settings summary for the reference page
    QString paper = QStringLiteral("a4");
    QString orientation = QStringLiteral("auto");
    double lineWidthMm = 0.25;
    bool includeReference = true;
};

struct HtmlStats {
    int labeledRegions = 0;
    int omittedLabels = 0;
    double mmPerPixel = 0.0;
};

// Render a self-contained, print-ready HTML document with inline SVG.
QByteArray renderWorksheetHtml(const VectorDocument &document, const HtmlOptions &options,
                               HtmlStats *stats = nullptr);

} // namespace pencil
