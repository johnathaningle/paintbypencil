#pragma once

#include "core/SheetLayout.h"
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

// Render using a previously computed layout (preferred by the pipeline so export and preview
// share the exact same label decisions).
QByteArray renderWorksheetHtml(const VectorDocument &document, const SheetLayout &layout,
                               const HtmlOptions &options, HtmlStats *stats = nullptr);

// Convenience overload: compute the layout from the output options in HtmlOptions.
QByteArray renderWorksheetHtml(const VectorDocument &document, const HtmlOptions &options,
                               HtmlStats *stats = nullptr);

} // namespace pencil
