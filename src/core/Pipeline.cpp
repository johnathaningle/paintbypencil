#include "core/Pipeline.h"

#include "core/ColorImage.h"
#include "core/ColorSegmenter.h"
#include "core/GrayImage.h"
#include "core/HtmlWriter.h"
#include "core/Segmenter.h"
#include "core/Validation.h"
#include "core/Vectorizer.h"

#include <vector>

namespace pencil {
namespace {

PreviewResult analyze(const QImage &source, const AlgorithmSettings &algorithm,
                      const OutputSettings &output, int workingSizeOverride)
{
    PreviewResult result;
    if (source.isNull()) {
        result.error = QStringLiteral("No source image is loaded.");
        return result;
    }

    AlgorithmSettings alg = algorithm;
    OutputSettings out = output;
    if (workingSizeOverride > 0)
        alg.workingSize = workingSizeOverride;
    validate(alg);
    validate(out);

    std::shared_ptr<VectorDocument> document;
    if (alg.segmentationMode == QLatin1String("color")) {
        const ColorImage color = makeWorkingColor(source, alg.workingSize);
        if (color.empty()) {
            result.error = QStringLiteral("The image could not be converted to a working color image.");
            return result;
        }
        const Segmentation rawSegmentation = segmentColorImage(color, alg);
        if (rawSegmentation.regions.empty()) {
            result.error = QStringLiteral("No color regions could be created from this image.");
            return result;
        }
        // Assign final shades and join adjacent regions that end up with the same pencil
        // shade, so each filled color is one maximal connected segment.
        const Segmentation segmentation = mergeColorRegionsByShade(rawSegmentation, alg);
        if (segmentation.regions.empty()) {
            result.error = QStringLiteral("No color regions could be created from this image.");
            return result;
        }
        document = std::make_shared<VectorDocument>(vectorizeSegmentation(segmentation, alg.boundaryTolerancePx, alg.antialiasPx));
        if (document->regions.empty()) {
            result.error = QStringLiteral("No vector regions could be created from this image.");
            return result;
        }
    } else {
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
        document = std::make_shared<VectorDocument>(vectorizeSegmentation(segmentation, alg.boundaryTolerancePx, alg.antialiasPx));
        if (document->regions.empty()) {
            result.error = QStringLiteral("No vector regions could be created from this image.");
            return result;
        }
    }

    result.layout = layoutSheet(*document, out);
    result.document = std::move(document);
    return result;
}

} // namespace

PreviewResult analyzePreview(const QImage &source, const AlgorithmSettings &algorithm,
                             const OutputSettings &output, int workingSizeOverride)
{
    return analyze(source, algorithm, output, workingSizeOverride);
}

PreviewResult generatePreview(const QImage &source, const AlgorithmSettings &algorithm, const OutputSettings &output)
{
    return analyze(source, algorithm, output, 0);
}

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

    PreviewResult preview = analyze(source, alg, out, 0);
    if (!preview.error.isEmpty()) {
        result.error = preview.error;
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
    result.html = renderWorksheetHtml(*preview.document, preview.layout, options, &htmlStats);
    if (result.html.isEmpty()) {
        result.error = QStringLiteral("The HTML document could not be rendered.");
        return result;
    }

    result.stats.regionCount = static_cast<int>(preview.document->regions.size());
    result.stats.labeledRegions = htmlStats.labeledRegions;
    result.stats.omittedLabels = htmlStats.omittedLabels;
    result.stats.usedTolerancePx = preview.document->usedTolerancePx;
    result.stats.mmPerPixel = htmlStats.mmPerPixel;
    return result;
}

} // namespace pencil
