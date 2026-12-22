#pragma once

#include "core/Types.h"

#include <QByteArray>
#include <QImage>
#include <QString>

namespace pencil {

struct GenerationStats {
    int regionCount = 0;
    int labeledRegions = 0;
    int omittedLabels = 0;
    double usedTolerancePx = 0.0;
    double mmPerPixel = 0.0;
};

struct GenerationResult {
    QByteArray html;
    GenerationStats stats;
    QString error;
};

// Run the complete pipeline. This function performs no widget access and is safe to call
// from a worker thread with a copy of the source image.
GenerationResult generateWorksheet(const QImage &source, const AlgorithmSettings &algorithm,
                                   const OutputSettings &output, const QString &title,
                                   const QString &detailsText = QString());

} // namespace pencil
