#include "core/Pipeline.h"

#include "core/GrayImage.h"
#include "core/HtmlWriter.h"
#include "core/Segmenter.h"
#include "core/Validation.h"
#include "core/Vectorizer.h"

namespace pencil {

GenerationResult generateWorksheet(const QImage &source, const AlgorithmSettings &algorithm,
                                   const OutputSettings &output, const QString &title,
                                   const QString &detailsText)
{
    GenerationResult result;
    if (source.isNull()) {
        result.error = QStringLiteral("No source image is loaded.");
        return result;
    }

    AlgorithmSettings alg = algorithm;
    OutputSettings out = output;
    validate(alg);
    validate(out);

    const GrayImage gray = makeWorkingGray(source, alg.workingSize);
    if (gray.empty()) {
        result.error = QStringLiteral("The image could not be converted to a working greyscale image.");
        return result;
    }

    const Segmentation segmentation = segmentImage(gray, alg);
    if (segmentation.regions.empty()) {
        result.error = QStringLiteral("No regions could be created from this image.");
        return result;
    }

    const VectorDocument document = vectorizeSegmentation(segmentation, alg.boundaryTolerancePx);
    if (document.regions.empty()) {
        result.error = QStringLiteral("No vector regions could be created from this image.");
        return result;
    }

    HtmlOptions options;
    options.title = title;
    options.detailsText = detailsText;
    options.paper = out.paper;
    options.orientation = out.orientation;
    options.lineWidthMm = out.lineWidthMm;
    options.includeReference = out.includeReference;

    HtmlStats htmlStats;
    result.html = renderWorksheetHtml(document, options, &htmlStats);
    if (result.html.isEmpty()) {
        result.error = QStringLiteral("The HTML document could not be rendered.");
        return result;
    }

    result.stats.regionCount = static_cast<int>(document.regions.size());
    result.stats.labeledRegions = htmlStats.labeledRegions;
    result.stats.omittedLabels = htmlStats.omittedLabels;
    result.stats.usedTolerancePx = document.usedTolerancePx;
    result.stats.mmPerPixel = htmlStats.mmPerPixel;
    return result;
}

} // namespace pencil
