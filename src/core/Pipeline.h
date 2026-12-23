#pragma once

#include "core/SheetLayout.h"
#include "core/Types.h"

#include <QByteArray>
#include <QImage>
#include <QString>

#include <memory>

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

struct PreviewResult {
    std::shared_ptr<const VectorDocument> document;
    SheetLayout layout;
    QString error;
};

// Analyze one image into vector geometry. Pass a positive workingSizeOverride to force a
// different working resolution (used by the fast draft preview).
PreviewResult analyzePreview(const QImage &source, const AlgorithmSettings &algorithm,
                             const OutputSettings &output, int workingSizeOverride = 0);

// Run analysis and layout without serializing HTML. Safe to call from a worker thread.
PreviewResult generatePreview(const QImage &source, const AlgorithmSettings &algorithm,
                              const OutputSettings &output);

// Run the complete pipeline. This function performs no widget access and is safe to call
// from a worker thread with a copy of the source image.
GenerationResult generateWorksheet(const QImage &source, const AlgorithmSettings &algorithm,
                                   const OutputSettings &output, const QString &title,
                                   const QString &detailsText = QString());

} // namespace pencil
