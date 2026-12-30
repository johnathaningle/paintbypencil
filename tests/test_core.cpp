#include "core/ColorImage.h"
#include "core/ColorSegmenter.h"
#include "core/GrayImage.h"
#include "core/HtmlWriter.h"
#include "core/ImageLoader.h"
#include "core/Pipeline.h"
#include "core/Segmenter.h"
#include "core/Validation.h"
#include "core/Vectorizer.h"

#include <QColor>
#include <QImage>
#include <QImageReader>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QLocale>
#include <QSet>
#include <QXmlStreamReader>

#include <QtTest>

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <vector>

using namespace pencil;

namespace {

GrayImage grayFromTones(int width, int height, const std::vector<float> &tones)
{
    GrayImage image;
    image.width = width;
    image.height = height;
    image.pixels = tones;
    return image;
}

Segmentation makeSegmentation(int width, int height, int levels, const std::vector<int> &regionAt,
                              const std::vector<int> &regionShades)
{
    Segmentation seg;
    seg.width = width;
    seg.height = height;
    seg.shadeLevels = levels;
    seg.regionAt = regionAt;
    seg.regions.resize(regionShades.size());
    for (int r = 0; r < static_cast<int>(regionShades.size()); ++r) {
        seg.regions[static_cast<std::size_t>(r)].shade = regionShades[static_cast<std::size_t>(r)];
        seg.regions[static_cast<std::size_t>(r)].area = 0;
        seg.regions[static_cast<std::size_t>(r)].meanTone = 0.0;
    }
    for (int region : regionAt) {
        if (region >= 0 && region < static_cast<int>(seg.regions.size())) {
            auto &info = seg.regions[static_cast<std::size_t>(region)];
            ++info.area;
            info.meanTone = static_cast<double>(info.shade) / static_cast<double>(std::max(1, levels - 1));
        }
    }
    return seg;
}

bool pointInRegionLoops(const RegionGeometry &region, double px, double py)
{
    bool inside = false;
    for (const auto &loop : region.loops) {
        for (std::size_t i = 0; i + 1 < loop.size(); ++i) {
            const LatticePoint &a = loop[i];
            const LatticePoint &b = loop[i + 1];
            if ((a.y > py) != (b.y > py)) {
                const double crossingX = a.x + (py - a.y) * static_cast<double>(b.x - a.x) / (b.y - a.y);
                if (px < crossingX)
                    inside = !inside;
            }
        }
    }
    return inside;
}

struct PixelBounds {
    int minX = 0;
    int minY = 0;
    int maxX = 0;
    int maxY = 0;
    [[nodiscard]] int width() const { return maxX - minX; }
    [[nodiscard]] int height() const { return maxY - minY; }
};

PixelBounds boundsOfRegion(const RegionGeometry &region)
{
    int minX = std::numeric_limits<int>::max();
    int minY = std::numeric_limits<int>::max();
    int maxX = std::numeric_limits<int>::min();
    int maxY = std::numeric_limits<int>::min();
    for (const auto &loop : region.loops) {
        for (const LatticePoint &p : loop) {
            minX = std::min(minX, p.x);
            minY = std::min(minY, p.y);
            maxX = std::max(maxX, p.x);
            maxY = std::max(maxY, p.y);
        }
    }
    return PixelBounds{minX, minY, maxX, maxY};
}

int regionContaining(const VectorDocument &doc, double px, double py)
{
    for (std::size_t r = 0; r < doc.regions.size(); ++r) {
        if (pointInRegionLoops(doc.regions[r], px, py))
            return static_cast<int>(r);
    }
    return -1;
}

void verifyClosedLoops(const VectorDocument &doc)
{
    for (const auto &region : doc.regions) {
        for (const auto &loop : region.loops) {
            QVERIFY2(loop.size() >= 4, "Every region loop must form a closed polygon");
            QVERIFY2(loop.front() == loop.back(), "Region loops must repeat their first point at the end");
        }
    }
}

QImage makeTestImage()
{
    QImage image(160, 100, QImage::Format_RGB32);
    for (int y = 0; y < 100; ++y) {
        for (int x = 0; x < 160; ++x) {
            int level = 35;
            if (x >= 50 && x < 80)
                level = 105;
            else if (x >= 80 && x < 110)
                level = 175;
            else if (x >= 110)
                level = 235;
            if (y > 60 && y < 80 && x > 20 && x < 140)
                level = std::clamp(level - 45, 0, 255);
            image.setPixelColor(x, y, QColor(level, level, level));
        }
    }
    return image;
}

void parseEverySvg(const QByteArray &html)
{
    int from = 0;
    int count = 0;
    while (true) {
        const qsizetype start = html.indexOf("<svg", from);
        if (start < 0)
            break;
        const qsizetype end = html.indexOf("</svg>", start);
        QVERIFY2(end > start, "Every inline SVG must be closed");
        const QByteArray svg = html.mid(start, end + 6 - start);
        QXmlStreamReader reader(svg);
        while (!reader.atEnd())
            reader.readNext();
        QVERIFY2(!reader.hasError(), qPrintable(QStringLiteral("SVG is not well-formed XML: %1").arg(reader.errorString())));
        ++count;
        from = end + 6;
    }
    QVERIFY2(count > 0, "The HTML must contain inline SVG");
}

} // namespace

class CoreTests : public QObject
{
    Q_OBJECT

private slots:
    void workingGrayHandlesAlphaLumaAndDownscale();
    void tonePreparationStretchesAndAppliesGamma();
    void tonePreparationKeepsContrastWithHeavyClipping();
    void quantizationAndFourConnectivity();
    void smallRegionsMergeIntoClosestTone();
    void hugeThresholdCollapsesWithoutLooping();
    void segmentationInvariantsOnRandomImage();
    void vectorizesTwoStripesWithSharedChains();
    void antialiasSmoothsStaircaseSegmentEdges();
    void vectorizesSingleRegionAndPlacesLabel();
    void vectorizesRegionWithHole();
    void vectorizesCheckerboardWithoutLosingRegions();
    void vectorizedLoopsTileEveryOriginalPixel();
    void highToleranceStaysWithinLimit();
    void htmlIsSelfContainedWellFormedAndEscaped();
    void htmlRespectsPaperOrientationAndReferenceSwitch();
    void htmlIsDeterministicAndLocaleIndependent();
    void sharedSheetLayoutDrivesPreviewAndHtml();
    void workingColorFlattensAndDownscales();
    void imageLoaderDownscalesWithinAllocationLimit();
    void colorSegmentationSeparatesEqualLightnessHues();
    void colorSegmentationPosterizesGradient();
    void colorLoopsTileEveryOriginalPixel();
    void colorToneAssignmentUsesRegionControls();
    void focusRectPreservesSubtleDetail();
    void highDetailThinFeatureSurvivesOutsideFocus();
    void autoSkinDetailZoneKeepsFacialFeatures();
    void toneModePipelineStillWorks();
};

void CoreTests::workingGrayHandlesAlphaLumaAndDownscale()
{
    QImage transparent(2, 1, QImage::Format_ARGB32);
    transparent.fill(Qt::transparent);
    transparent.setPixelColor(0, 0, QColor(0, 0, 0, 0));   // transparent -> white paper
    transparent.setPixelColor(1, 0, QColor(0, 0, 0, 255)); // opaque black
    const GrayImage flat = makeWorkingGray(transparent, 400);
    QCOMPARE(flat.width, 2);
    QCOMPARE(flat.height, 1);
    QVERIFY(flat.pixels[0] > 0.99f);
    QVERIFY(flat.pixels[1] < 0.01f);

    QImage green(1, 1, QImage::Format_RGB32);
    green.fill(QColor(0, 255, 0));
    const GrayImage luma = makeWorkingGray(green, 400);
    QVERIFY(std::abs(luma.pixels[0] - 0.7152f) < 0.01f);

    QImage large(800, 400, QImage::Format_RGB32);
    large.fill(QColor(128, 128, 128));
    const GrayImage scaled = makeWorkingGray(large, 400);
    QCOMPARE(scaled.width, 400);
    QCOMPARE(scaled.height, 200);
    QCOMPARE(scaled.pixels.size(), static_cast<std::size_t>(400 * 200));

    QImage small(10, 5, QImage::Format_RGB32);
    small.fill(QColor(128, 128, 128));
    const GrayImage untouched = makeWorkingGray(small, 400);
    QCOMPARE(untouched.width, 10);
    QCOMPARE(untouched.height, 5);
}

void CoreTests::tonePreparationStretchesAndAppliesGamma()
{
    AlgorithmSettings alg;
    alg.blurSigma = 0.0;
    alg.autoLevels = true;
    alg.contrastClipPercent = 0.0;
    alg.gamma = 1.0;
    alg.workingSize = 400;

    const GrayImage input = grayFromTones(3, 1, {0.25f, 0.5f, 0.75f});
    const std::vector<float> tones = prepareTones(input, alg);
    QCOMPARE(tones.size(), static_cast<std::size_t>(3));
    QVERIFY(std::abs(tones[0] - 0.0f) < 0.002f);
    QVERIFY(std::abs(tones[1] - 0.5f) < 0.002f);
    QVERIFY(std::abs(tones[2] - 1.0f) < 0.002f);

    alg.gamma = 2.0;
    const std::vector<float> brightened = prepareTones(input, alg);
    QVERIFY(std::abs(brightened[0] - 0.0f) < 0.002f);
    QVERIFY(std::abs(brightened[1] - std::sqrt(0.5f)) < 0.003f);
    QVERIFY(std::abs(brightened[2] - 1.0f) < 0.002f);

    alg.autoLevels = false;
    alg.gamma = 1.0;
    const std::vector<float> untouched = prepareTones(input, alg);
    QCOMPARE(untouched.size(), static_cast<std::size_t>(3));
    QVERIFY(std::abs(untouched[0] - 0.25f) < 1e-5f);
    QVERIFY(std::abs(untouched[2] - 0.75f) < 1e-5f);
}

void CoreTests::tonePreparationKeepsContrastWithHeavyClipping()
{
    // One black pixel among 99 white pixels: clipping 5% would collapse both percentiles onto
    // white, so auto-levels must fall back to the true minimum and maximum.
    std::vector<float> tones(100, 1.0f);
    tones[0] = 0.0f;
    AlgorithmSettings alg;
    alg.blurSigma = 0.0;
    alg.autoLevels = true;
    alg.contrastClipPercent = 5.0;
    alg.gamma = 1.0;

    const std::vector<float> prepared = prepareTones(grayFromTones(100, 1, tones), alg);
    QVERIFY(prepared[0] < 0.01f);
    QVERIFY(prepared[1] > 0.99f);
}

void CoreTests::quantizationAndFourConnectivity()
{
    const std::vector<float> tones = {0.0f, 0.1f, 0.34f, 1.0f};
    const Segmentation seg = segmentTones(4, 1, tones, 3, 0.0);
    QCOMPARE(seg.regions.size(), static_cast<std::size_t>(3));
    // Shade codes run from light (0 = bare paper) to dark. Luminance tones here are
    // 0.0, 0.1, 0.34, 1.0, so the darkest pixels get the highest codes.
    QCOMPARE(seg.regions[0].shade, 2);
    QCOMPARE(seg.regions[1].shade, 1);
    QCOMPARE(seg.regions[2].shade, 0);
    QCOMPARE(seg.regionAt, (std::vector<int>{0, 0, 1, 2}));

    // Diagonally touching pixels of the same shade are separate 4-connected regions.
    const Segmentation checker = segmentTones(2, 2, {0.0f, 1.0f, 1.0f, 0.0f}, 3, 0.0);
    QCOMPARE(checker.regions.size(), static_cast<std::size_t>(4));
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 2; ++x) {
            const int r = checker.regionAt[static_cast<std::size_t>(y * 2 + x)];
            QCOMPARE(checker.regions[static_cast<std::size_t>(r)].area, 1);
        }
    }
}

void CoreTests::smallRegionsMergeIntoClosestTone()
{
    const int width = 30;
    const int height = 10;
    std::vector<float> tones(static_cast<std::size_t>(width * height));
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float tone = 0.05f;
            if (x >= 8 && x < 10)
                tone = 0.55f;
            else if (x >= 10)
                tone = 0.95f;
            tones[static_cast<std::size_t>(y * width + x)] = tone;
        }
    }

    const Segmentation raw = segmentTones(width, height, tones, 3, 0.0);
    QCOMPARE(raw.regions.size(), static_cast<std::size_t>(3));

    // Threshold = 8% of 300 = 24 px. The 20 px middle stripe must be absorbed. It is closer in
    // tone to the dark stripe (0.40) than to the light stripe (0.50).
    const Segmentation merged = segmentTones(width, height, tones, 3, 8.0);
    QCOMPARE(merged.regions.size(), static_cast<std::size_t>(2));
    const auto regionAt = [&](int x, int y) {
        return merged.regionAt[static_cast<std::size_t>(y * width + x)];
    };
    QCOMPARE(regionAt(8, 5), regionAt(10, 5));
    QCOMPARE(regionAt(9, 5), regionAt(29, 5));
    QVERIFY(regionAt(8, 5) != regionAt(0, 5));
    QCOMPARE(merged.regions[static_cast<std::size_t>(regionAt(8, 5))].shade, 0); // dark stripe
    QCOMPARE(merged.regions[static_cast<std::size_t>(regionAt(0, 5))].shade, 2); // light stripe

    int totalArea = 0;
    for (const Region &region : merged.regions) {
        totalArea += region.area;
        QVERIFY(static_cast<double>(region.area) >= 24.0);
    }
    QCOMPARE(totalArea, width * height);
}

void CoreTests::hugeThresholdCollapsesWithoutLooping()
{
    std::vector<float> tones(64);
    for (int i = 0; i < 64; ++i)
        tones[static_cast<std::size_t>(i)] = static_cast<float>((i * 7) % 64) / 63.0f;
    const Segmentation seg = segmentTones(8, 8, tones, 6, 100.0);
    QCOMPARE(seg.regions.size(), static_cast<std::size_t>(1));
    QCOMPARE(seg.regions[0].area, 64);
}

void CoreTests::segmentationInvariantsOnRandomImage()
{
    const int width = 41;
    const int height = 29;
    std::mt19937 rng(12345);
    std::uniform_real_distribution<float> distribution(0.0f, 1.0f);
    std::vector<float> tones(static_cast<std::size_t>(width * height));
    for (float &tone : tones)
        tone = distribution(rng);

    const Segmentation seg = segmentTones(width, height, tones, 5, 0.5);
    QVERIFY(!seg.regions.empty());
    QCOMPARE(seg.regionAt.size(), tones.size());

    const double threshold = 0.005 * static_cast<double>(tones.size());
    int areaSum = 0;
    for (const Region &region : seg.regions) {
        areaSum += region.area;
        QVERIFY(region.shade >= 0 && region.shade < 5);
        if (seg.regions.size() > 1)
            QVERIFY(static_cast<double>(region.area) >= threshold);
        QVERIFY(region.meanTone >= 0.0 && region.meanTone <= 1.0);
    }
    QCOMPARE(areaSum, width * height);

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int p = y * width + x;
            const int r = seg.regionAt[static_cast<std::size_t>(p)];
            QVERIFY(r >= 0 && r < static_cast<int>(seg.regions.size()));
            if (x + 1 < width) {
                const int q = seg.regionAt[static_cast<std::size_t>(p + 1)];
                if (q != r) {
                    QVERIFY2(seg.regions[static_cast<std::size_t>(r)].shade
                                 != seg.regions[static_cast<std::size_t>(q)].shade,
                             "Adjacent regions must have different shade codes");
                }
            }
            if (y + 1 < height) {
                const int q = seg.regionAt[static_cast<std::size_t>(p + width)];
                if (q != r) {
                    QVERIFY2(seg.regions[static_cast<std::size_t>(r)].shade
                                 != seg.regions[static_cast<std::size_t>(q)].shade,
                             "Adjacent regions must have different shade codes");
                }
            }
        }
    }
}

void CoreTests::vectorizesTwoStripesWithSharedChains()
{
    const int width = 20;
    const int height = 12;
    std::vector<int> regionAt(static_cast<std::size_t>(width * height), 0);
    for (int y = 0; y < height; ++y) {
        for (int x = width / 2; x < width; ++x)
            regionAt[static_cast<std::size_t>(y * width + x)] = 1;
    }
    const Segmentation seg = makeSegmentation(width, height, 3, regionAt, {0, 2});
    const VectorDocument doc = vectorizeSegmentation(seg, 0.7);

    QCOMPARE(doc.width, width);
    QCOMPARE(doc.height, height);
    QCOMPARE(doc.regions.size(), static_cast<std::size_t>(2));
    // Both outer chains start and end at the top/bottom junctions, so they are open chains.
    // Only a region completely enclosed by a chain (no junctions) produces a closed chain.
    QCOMPARE(doc.chains.size(), static_cast<std::size_t>(3)); // left outer, shared, right outer
    QVERIFY(std::abs(doc.usedTolerancePx - 0.7) < 1e-9);

    int twoPointChains = 0;
    for (const BoundaryChain &chain : doc.chains) {
        QVERIFY(chain.points.size() >= 2);
        if (chain.points.size() == 2)
            ++twoPointChains;
    }
    // The shared vertical boundary is a single straight segment between two junctions.
    QCOMPARE(twoPointChains, 1);

    QCOMPARE(doc.regions[0].loops.size(), static_cast<std::size_t>(1));
    QCOMPARE(doc.regions[1].loops.size(), static_cast<std::size_t>(1));
    QCOMPARE(doc.regions[0].loops[0].size(), static_cast<std::size_t>(5));
    QCOMPARE(doc.regions[1].loops[0].size(), static_cast<std::size_t>(5));
    verifyClosedLoops(doc);

    QCOMPARE(doc.labels.size(), static_cast<std::size_t>(2));
    QVERIFY(doc.labels[0].radius > 0.0);
    QVERIFY(doc.labels[1].radius > 0.0);
    QVERIFY(doc.labels[0].x < 10.0);
    QVERIFY(doc.labels[1].x > 10.0);
}

void CoreTests::antialiasSmoothsStaircaseSegmentEdges()
{
    // A diagonal staircase boundary is the classic aliased edge in a low-resolution photo.
    const int width = 40;
    const int height = 40;
    std::vector<int> regionAt(static_cast<std::size_t>(width * height), 0);
    int area1 = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (x < y) {
                regionAt[static_cast<std::size_t>(y * width + x)] = 1;
                ++area1;
            }
        }
    }
    Segmentation seg;
    seg.width = width;
    seg.height = height;
    seg.shadeLevels = 3;
    seg.regionAt = regionAt;
    seg.regions.resize(2);
    seg.regions[0].area = width * height - area1;
    seg.regions[0].shade = 0;
    seg.regions[1].area = area1;
    seg.regions[1].shade = 1;

    const VectorDocument raw = vectorizeSegmentation(seg, 0.7, 0.0);
    const VectorDocument smooth = vectorizeSegmentation(seg, 0.7, 1.0);
    QCOMPARE(raw.antialiasPx, 0.0);
    QVERIFY(std::abs(smooth.antialiasPx - 1.0) < 1e-9);
    QCOMPARE(raw.chains.size(), smooth.chains.size());
    QVERIFY(!smooth.chains.empty());

    std::size_t rawPoints = 0;
    std::size_t smoothPoints = 0;
    bool hasFractionalPoint = false;
    for (std::size_t i = 0; i < smooth.chains.size(); ++i) {
        QVERIFY(raw.chains[i].smoothPoints.empty());
        const BoundaryChain &chain = smooth.chains[i];
        QVERIFY(chain.smoothPoints.size() >= 2);
        rawPoints += raw.chains[i].points.size();
        smoothPoints += chain.smoothPoints.size();
        // Endpoints stay pinned so shared junction topology is preserved.
        QVERIFY(std::abs(chain.smoothPoints.front().x - chain.points.front().x) < 1e-9);
        QVERIFY(std::abs(chain.smoothPoints.front().y - chain.points.front().y) < 1e-9);
        QVERIFY(std::abs(chain.smoothPoints.back().x - chain.points.back().x) < 1e-9);
        QVERIFY(std::abs(chain.smoothPoints.back().y - chain.points.back().y) < 1e-9);
        for (const SmoothPoint &p : chain.smoothPoints) {
            if (std::abs(p.x - std::round(p.x)) > 0.01 || std::abs(p.y - std::round(p.y)) > 0.01)
                hasFractionalPoint = true;
        }
    }
    QVERIFY2(smoothPoints < rawPoints, "Anti-aliasing should collapse the staircase into fewer smooth points");
    QVERIFY(hasFractionalPoint);

    for (std::size_t r = 0; r < smooth.regions.size(); ++r) {
        QCOMPARE(smooth.regions[r].smoothLoops.size(), smooth.regions[r].loops.size());
        QVERIFY(!smooth.regions[r].smoothLoops.empty());
        for (const auto &loop : smooth.regions[r].smoothLoops) {
            QVERIFY(loop.size() >= 4);
            QVERIFY(loop.front() == loop.back());
        }
    }

    OutputSettings out;
    const SheetLayout layout = layoutSheet(smooth, out);
    HtmlOptions options;
    options.includeReference = true;
    const QByteArray html = renderWorksheetHtml(smooth, layout, options);
    QVERIFY(html.contains("shape-rendering=\"geometricPrecision\""));
    QVERIFY(html.contains("39.53")); // subpixel smoothed corner coordinate
}

void CoreTests::vectorizesSingleRegionAndPlacesLabel()
{
    const int width = 40;
    const int height = 20;
    const Segmentation seg = makeSegmentation(width, height, 3, std::vector<int>(width * height, 0), {0});
    const VectorDocument doc = vectorizeSegmentation(seg, 0.7);

    QCOMPARE(doc.chains.size(), static_cast<std::size_t>(1));
    QCOMPARE(doc.chains[0].points.size(), static_cast<std::size_t>(5));
    QVERIFY(doc.chains[0].points.front() == doc.chains[0].points.back());
    QCOMPARE(doc.regions[0].loops.size(), static_cast<std::size_t>(1));
    verifyClosedLoops(doc);

    QCOMPARE(doc.labels.size(), static_cast<std::size_t>(1));
    QVERIFY(doc.labels[0].radius > 6.0);
    QVERIFY(std::abs(doc.labels[0].x - 20.0) < 1.5);
    QVERIFY(std::abs(doc.labels[0].y - 10.0) < 1.5);
}

void CoreTests::vectorizesRegionWithHole()
{
    const int width = 15;
    const int height = 15;
    std::vector<int> regionAt(static_cast<std::size_t>(width * height), 0);
    for (int y = 4; y < 11; ++y) {
        for (int x = 4; x < 11; ++x)
            regionAt[static_cast<std::size_t>(y * width + x)] = 1;
    }
    const Segmentation seg = makeSegmentation(width, height, 3, regionAt, {0, 2});
    const VectorDocument doc = vectorizeSegmentation(seg, 0.5);

    QCOMPARE(doc.regions[0].loops.size(), static_cast<std::size_t>(2));
    QCOMPARE(doc.regions[1].loops.size(), static_cast<std::size_t>(1));
    QCOMPARE(doc.chains.size(), static_cast<std::size_t>(2));
    verifyClosedLoops(doc);

    QVERIFY(doc.labels[1].radius > 0.5);
    QVERIFY(std::abs(doc.labels[1].x - 7.5) < 0.01);
    QVERIFY(std::abs(doc.labels[1].y - 7.5) < 0.01);
}

void CoreTests::vectorizesCheckerboardWithoutLosingRegions()
{
    const int width = 5;
    const int height = 5;
    std::vector<int> regionAt(static_cast<std::size_t>(width * height));
    std::vector<int> shades(static_cast<std::size_t>(width * height));
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int index = y * width + x;
            regionAt[static_cast<std::size_t>(index)] = index;
            shades[static_cast<std::size_t>(index)] = (x + y) % 2 == 0 ? 0 : 2;
        }
    }
    const Segmentation seg = makeSegmentation(width, height, 3, regionAt, shades);
    // Half a pixel of tolerance keeps every corner of these one-pixel squares.
    const VectorDocument doc = vectorizeSegmentation(seg, 0.5);

    QCOMPARE(doc.regions.size(), static_cast<std::size_t>(width * height));
    for (const auto &region : doc.regions) {
        QCOMPARE(region.loops.size(), static_cast<std::size_t>(1));
        QCOMPARE(region.loops[0].size(), static_cast<std::size_t>(5));
    }
    verifyClosedLoops(doc);
    QVERIFY(doc.chains.size() >= static_cast<std::size_t>(16));
}

void CoreTests::vectorizedLoopsTileEveryOriginalPixel()
{
    const int width = 29;
    const int height = 23;
    for (int seed = 1; seed <= 6; ++seed) {
        std::mt19937 rng(static_cast<std::mt19937::result_type>(seed * 7919));
        std::uniform_real_distribution<float> distribution(0.0f, 1.0f);
        std::vector<float> tones(static_cast<std::size_t>(width * height));
        for (float &tone : tones)
            tone = distribution(rng);

        const int levels = 3 + (seed % 4);
        const double minPercent = seed == 5 ? 0.0 : 0.35;
        const Segmentation seg = segmentTones(width, height, tones, levels, minPercent);
        const VectorDocument doc = vectorizeSegmentation(seg, 0.0);
        QCOMPARE(doc.usedTolerancePx, 0.0);
        QCOMPARE(doc.regions.size(), seg.regions.size());
        QCOMPARE(doc.chains.empty(), false);

        for (std::size_t r = 0; r < doc.regions.size(); ++r)
            QVERIFY2(!doc.regions[r].loops.empty(), "Every region must get at least one assembled loop");

        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const double px = static_cast<double>(x) + 0.5;
                const double py = static_cast<double>(y) + 0.5;
                int containing = -1;
                int matches = 0;
                for (std::size_t r = 0; r < doc.regions.size(); ++r) {
                    if (pointInRegionLoops(doc.regions[r], px, py)) {
                        containing = static_cast<int>(r);
                        ++matches;
                    }
                }
                const int expected = seg.regionAt[static_cast<std::size_t>(y * width + x)];
                QVERIFY2(matches == 1 && containing == expected,
                         qPrintable(QStringLiteral("seed %1 pixel (%2,%3): expected region %4, found %5 matches")
                                        .arg(seed)
                                        .arg(x)
                                        .arg(y)
                                        .arg(expected)
                                        .arg(matches)));
            }
        }
    }
}

void CoreTests::highToleranceStaysWithinLimit()
{
    const Segmentation seg = makeSegmentation(20, 12, 3, std::vector<int>(240, 0), {0});
    const VectorDocument doc = vectorizeSegmentation(seg, 500.0);
    QVERIFY(doc.usedTolerancePx <= 64.0);
    QVERIFY(doc.usedTolerancePx >= 0.0);
    verifyClosedLoops(doc);
    // A closed loop is never allowed to collapse to fewer than three corners.
    QVERIFY(doc.regions[0].loops[0].size() >= 4);
    QVERIFY(doc.chains[0].points.size() >= 4);
}

void CoreTests::htmlIsSelfContainedWellFormedAndEscaped()
{
    AlgorithmSettings alg;
    alg.workingSize = 400; // test image is smaller, so it is not upscaled
    alg.blurSigma = 0.0;
    alg.autoLevels = false;
    alg.gamma = 1.0;
    alg.shadeLevels = 5;
    alg.minRegionPercent = 0.5;
    alg.boundaryTolerancePx = 0.7;

    OutputSettings out;
    out.paper = QStringLiteral("a4");
    out.orientation = QStringLiteral("auto");
    out.lineWidthMm = 0.25;
    out.includeReference = true;

    const GenerationResult result = generateWorksheet(
        makeTestImage(), alg, out, QStringLiteral("<Photo & \"sample\">"), QStringLiteral("6 shades & test"));
    QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
    QVERIFY(!result.html.isEmpty());
    QVERIFY(result.stats.regionCount >= 3);
    QVERIFY(result.stats.labeledRegions > 0);
    QCOMPARE(result.stats.labeledRegions + result.stats.omittedLabels, result.stats.regionCount);
    QVERIFY(result.stats.mmPerPixel > 0.0);

    const QString html = QString::fromUtf8(result.html);
    QVERIFY(html.startsWith(QStringLiteral("<!DOCTYPE html>")));
    QVERIFY(html.contains(QStringLiteral("<title>&lt;Photo &amp; &quot;sample&quot;&gt; &#183; Paint by Pencil</title>")));
    QVERIFY(html.contains(QStringLiteral("6 shades &amp; test")));
    QVERIFY(html.contains(QStringLiteral("Tone reference")));
    QVERIFY(html.contains(QStringLiteral("leave unshaded")));
    QVERIFY(html.contains(QStringLiteral("&#183; 8B pencil</span></li>")));
    QVERIFY(html.contains(QStringLiteral("<text ")));
    QVERIFY(html.contains(QStringLiteral("@page { size:297.00mm 210.00mm; margin:0; }")));
    // Legend swatches: code 1 is white paper, the darkest code is black ink.
    QVERIFY(html.contains(QStringLiteral("<strong>1</strong> &#183; leave unshaded")));
    QVERIFY(html.contains(QStringLiteral("background-color:#ffffff\"></span><span><strong>1</strong>")));
    QVERIFY(html.contains(QStringLiteral("background-color:#000000\"></span><span><strong>5</strong>")));

    QCOMPARE(result.html.count("<svg"), 2);
    QCOMPARE(result.html.count("</svg>"), 2);
    parseEverySvg(result.html);

    QByteArray withoutXmlns = result.html;
    withoutXmlns.replace("http://www.w3.org/2000/svg", "");
    QVERIFY(!withoutXmlns.contains("http://"));
    QVERIFY(!withoutXmlns.contains("https://"));
    QVERIFY(!withoutXmlns.contains("<script"));
    QVERIFY(!withoutXmlns.contains("<link"));
    QVERIFY(!withoutXmlns.contains(" src="));
}

void CoreTests::htmlRespectsPaperOrientationAndReferenceSwitch()
{
    AlgorithmSettings alg;
    alg.workingSize = 400;
    alg.blurSigma = 0.0;
    alg.autoLevels = false;
    alg.shadeLevels = 4;
    alg.minRegionPercent = 0.5;

    OutputSettings out;
    out.paper = QStringLiteral("a4");
    out.orientation = QStringLiteral("portrait");
    out.includeReference = false;
    const GenerationResult portrait = generateWorksheet(makeTestImage(), alg, out, QStringLiteral("Portrait"));
    QVERIFY(portrait.error.isEmpty());
    QVERIFY(portrait.html.contains("@page { size:210.00mm 297.00mm; margin:0; }"));
    QCOMPARE(portrait.html.count("<svg"), 1);
    QVERIFY(!portrait.html.contains("<section class=\"sheet reference\">"));
    QVERIFY(!portrait.html.contains("Tone reference"));

    out.paper = QStringLiteral("letter");
    out.orientation = QStringLiteral("landscape");
    out.includeReference = true;
    const GenerationResult letter = generateWorksheet(makeTestImage(), alg, out, QStringLiteral("Letter"));
    QVERIFY(letter.error.isEmpty());
    QVERIFY(letter.html.contains("@page { size:279.40mm 215.90mm; margin:0; }"));
    QCOMPARE(letter.html.count("<svg"), 2);
    QVERIFY(letter.html.contains("<section class=\"sheet reference\">"));
}

void CoreTests::htmlIsDeterministicAndLocaleIndependent()
{
    AlgorithmSettings alg;
    alg.workingSize = 400;
    alg.blurSigma = 0.5;
    alg.autoLevels = true;
    alg.shadeLevels = 5;
    alg.minRegionPercent = 0.5;
    alg.boundaryTolerancePx = 0.7;
    OutputSettings out;

    const GenerationResult first = generateWorksheet(makeTestImage(), alg, out, QStringLiteral("Sample"));
    const GenerationResult second = generateWorksheet(makeTestImage(), alg, out, QStringLiteral("Sample"));
    QVERIFY(first.error.isEmpty());
    QCOMPARE(first.html, second.html);

    const QLocale previous = QLocale();
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    const GenerationResult german = generateWorksheet(makeTestImage(), alg, out, QStringLiteral("Sample"));
    QLocale::setDefault(previous);
    QVERIFY(german.error.isEmpty());
    QCOMPARE(german.html, first.html);
    QVERIFY(!first.html.contains(",00\""));
}

void CoreTests::sharedSheetLayoutDrivesPreviewAndHtml()
{
    AlgorithmSettings alg;
    alg.workingSize = 400; // test image is smaller, so it is not upscaled
    alg.blurSigma = 0.0;
    alg.autoLevels = false;
    alg.gamma = 1.0;
    alg.shadeLevels = 5;
    alg.minRegionPercent = 0.5;
    alg.boundaryTolerancePx = 0.7;

    OutputSettings out;
    out.paper = QStringLiteral("a4");
    out.orientation = QStringLiteral("auto");
    out.lineWidthMm = 0.3;
    out.includeReference = true;

    const QImage image = makeTestImage();
    const PreviewResult preview = generatePreview(image, alg, out);
    QVERIFY2(preview.error.isEmpty(), qPrintable(preview.error));
    QVERIFY(preview.document != nullptr);

    // The preview result carries exactly the layout the HTML writer uses.
    const SheetLayout recomputed = layoutSheet(*preview.document, out);
    QCOMPARE(preview.layout.pageWidthMm, recomputed.pageWidthMm);
    QCOMPARE(preview.layout.pageHeightMm, recomputed.pageHeightMm);
    QCOMPARE(preview.layout.landscape, recomputed.landscape);
    QCOMPARE(preview.layout.labels.size(), recomputed.labels.size());
    QCOMPARE(preview.layout.omittedLabels, recomputed.omittedLabels);
    QCOMPARE(preview.layout.legend.size(), recomputed.legend.size());
    for (std::size_t i = 0; i < preview.layout.legend.size(); ++i) {
        QCOMPARE(preview.layout.legend[i].code, recomputed.legend[i].code);
        QCOMPARE(preview.layout.legend[i].gray, recomputed.legend[i].gray);
        QCOMPARE(preview.layout.legend[i].label, recomputed.legend[i].label);
    }
    for (std::size_t i = 0; i < preview.layout.labels.size(); ++i) {
        QCOMPARE(preview.layout.labels[i].code, recomputed.labels[i].code);
        QCOMPARE(preview.layout.labels[i].x, recomputed.labels[i].x);
        QCOMPARE(preview.layout.labels[i].y, recomputed.labels[i].y);
        QCOMPARE(preview.layout.labels[i].fontPx, recomputed.labels[i].fontPx);
    }

    HtmlOptions options;
    options.title = QStringLiteral("Shared layout");
    options.paper = out.paper;
    options.orientation = out.orientation;
    options.lineWidthMm = out.lineWidthMm;
    options.includeReference = out.includeReference;
    HtmlStats htmlStats;
    const QByteArray html = renderWorksheetHtml(*preview.document, preview.layout, options, &htmlStats);
    QVERIFY(!html.isEmpty());
    QCOMPARE(htmlStats.labeledRegions, static_cast<int>(preview.layout.labels.size()));
    QCOMPARE(htmlStats.omittedLabels, preview.layout.omittedLabels);
    QCOMPARE(html.count("<text "), static_cast<qsizetype>(preview.layout.labels.size()));
    QCOMPARE(static_cast<int>(preview.layout.labels.size()) + preview.layout.omittedLabels,
             static_cast<int>(preview.document->regions.size()));
    for (const LegendEntry &entry : preview.layout.legend) {
        QVERIFY2(html.contains(entry.label.toUtf8()), qPrintable(entry.label));
    }

    const GenerationResult exported = generateWorksheet(image, alg, out, QStringLiteral("Shared layout"));
    QVERIFY2(exported.error.isEmpty(), qPrintable(exported.error));
    QCOMPARE(exported.stats.regionCount, static_cast<int>(preview.document->regions.size()));
    QCOMPARE(exported.stats.labeledRegions, static_cast<int>(preview.layout.labels.size()));
    QCOMPARE(exported.stats.omittedLabels, preview.layout.omittedLabels);
    QVERIFY(std::abs(exported.stats.mmPerPixel - preview.layout.worksheetScale) < 1e-12);
    QVERIFY(exported.html.contains("outline 0.30 mm"));

    OutputSettings letterPortrait = out;
    letterPortrait.paper = QStringLiteral("letter");
    letterPortrait.orientation = QStringLiteral("portrait");
    const SheetLayout otherLayout = layoutSheet(*preview.document, letterPortrait);
    QCOMPARE(otherLayout.pageWidthMm, 215.9);
    QCOMPARE(otherLayout.pageHeightMm, 279.4);
    QVERIFY(!otherLayout.landscape);
    QVERIFY(otherLayout.worksheetScale > 0.0);
    QVERIFY(otherLayout.referenceScale > 0.0);
    QCOMPARE(otherLayout.lineWidthMm, out.lineWidthMm);
}

void CoreTests::workingColorFlattensAndDownscales()
{
    QImage transparent(2, 1, QImage::Format_ARGB32);
    transparent.fill(Qt::transparent);
    transparent.setPixelColor(0, 0, QColor(0, 0, 0, 0));
    transparent.setPixelColor(1, 0, QColor(10, 20, 30, 255));
    const ColorImage flat = makeWorkingColor(transparent, 400);
    QCOMPARE(flat.width, 2);
    QCOMPARE(flat.height, 1);
    QCOMPARE(flat.rgb.size(), static_cast<std::size_t>(6));
    QCOMPARE(flat.rgb[0], static_cast<uint8_t>(255)); // transparent -> white paper
    QCOMPARE(flat.rgb[1], static_cast<uint8_t>(255));
    QCOMPARE(flat.rgb[2], static_cast<uint8_t>(255));
    QCOMPARE(flat.rgb[3], static_cast<uint8_t>(10));
    QCOMPARE(flat.rgb[4], static_cast<uint8_t>(20));
    QCOMPARE(flat.rgb[5], static_cast<uint8_t>(30));

    QImage large(800, 400, QImage::Format_RGB32);
    large.fill(QColor(255, 0, 0));
    const ColorImage scaled = makeWorkingColor(large, 400);
    QCOMPARE(scaled.width, 400);
    QCOMPARE(scaled.height, 200);
    QCOMPARE(scaled.rgb.size(), static_cast<std::size_t>(400 * 200 * 3));
    QVERIFY(scaled.rgb[0] > 245); // red channel preserved
    QVERIFY(scaled.rgb[1] < 10);
    QVERIFY(scaled.rgb[2] < 10);

    QImage small(10, 5, QImage::Format_RGB32);
    small.fill(QColor(30, 60, 90));
    const ColorImage untouched = makeWorkingColor(small, 400);
    QCOMPARE(untouched.width, 10);
    QCOMPARE(untouched.height, 5);
}

void CoreTests::imageLoaderDownscalesWithinAllocationLimit()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const QString largePath = dir.filePath(QStringLiteral("large.png"));
    QImage large(1000, 600, QImage::Format_RGB32);
    for (int y = 0; y < large.height(); ++y) {
        for (int x = 0; x < large.width(); ++x)
            large.setPixelColor(x, y, QColor((x * 255) / 999, (y * 255) / 599, 120));
    }
    QVERIFY(large.save(largePath));

    const int previousLimit = QImageReader::allocationLimit();
    const auto restoreLimit = qScopeGuard([previousLimit] {
        QImageReader::setAllocationLimit(previousLimit);
    });
    // Force the decoded full image to exceed Qt's limit so the loader must use its bounded
    // decode path rather than a plain QImageReader::read().
    QImageReader::setAllocationLimit(1);

    const LoadedImage bounded = loadImageBounded(largePath, 400);
    QVERIFY2(bounded.error.isEmpty(), qPrintable(bounded.error));
    QVERIFY(!bounded.image.isNull());
    QCOMPARE(bounded.image.width(), 400);
    QCOMPARE(bounded.image.height(), 240);
    QCOMPARE(bounded.originalSize, QSize(1000, 600));
    QVERIFY(bounded.downscaled);
    QCOMPARE(QImageReader::allocationLimit(), 1);

    // Without scaling, the same photo would still fail the 1 MB limit unless the loader's
    // bounded temporary limit works; the cap path should decode it and restore the limit.
    const LoadedImage full = loadImageBounded(largePath, 4000);
    QVERIFY2(full.error.isEmpty(), qPrintable(full.error));
    QVERIFY(!full.image.isNull());
    QCOMPARE(full.image.size(), QSize(1000, 600));
    QVERIFY(!full.downscaled);
    QCOMPARE(QImageReader::allocationLimit(), 1);

    const QString smallPath = dir.filePath(QStringLiteral("small.png"));
    QImage small(200, 100, QImage::Format_RGB32);
    small.fill(QColor(80, 120, 160));
    QVERIFY(small.save(smallPath));
    const LoadedImage untouched = loadImageBounded(smallPath, 400);
    QVERIFY2(untouched.error.isEmpty(), qPrintable(untouched.error));
    QCOMPARE(untouched.image.size(), QSize(200, 100));
    QCOMPARE(untouched.originalSize, QSize(200, 100));
    QVERIFY(!untouched.downscaled);
}

void CoreTests::colorSegmentationSeparatesEqualLightnessHues()
{
    // Saturated red and neutral grey 127 have nearly identical CIELAB lightness (~53) but
    // very different chroma. Color shapes must keep them as two outlined regions that share
    // the same pencil shade code.
    QImage image(120, 60, QImage::Format_RGB32);
    for (int y = 0; y < 60; ++y) {
        for (int x = 0; x < 120; ++x)
            image.setPixelColor(x, y, x < 60 ? QColor(255, 0, 0) : QColor(127, 127, 127));
    }

    AlgorithmSettings alg;
    alg.segmentationMode = QStringLiteral("color");
    alg.workingSize = 400; // smaller than the working size, so no upscaling
    alg.colorClusters = 4;
    alg.colorSmoothingPx = 0.0;
    alg.autoLevels = false;
    alg.gamma = 1.0;
    alg.shadeLevels = 5;
    alg.minRegionPercent = 0.0;
    alg.boundaryTolerancePx = 0.7;
    OutputSettings out;

    const PreviewResult preview = generatePreview(image, alg, out);
    QVERIFY2(preview.error.isEmpty(), qPrintable(preview.error));
    QVERIFY(preview.document != nullptr);
    QCOMPARE(preview.document->regions.size(), static_cast<std::size_t>(2));
    QCOMPARE(preview.document->chains.size(), static_cast<std::size_t>(3));
    for (const RegionGeometry &region : preview.document->regions) {
        QVERIFY(!region.loops.empty());
        QCOMPARE(region.shade, 2); // both are the same middle-low pencil shade
    }
    QCOMPARE(preview.document->regions[0].shade, preview.document->regions[1].shade);
    QCOMPARE(static_cast<int>(preview.layout.labels.size()) + preview.layout.omittedLabels, 2);
}

void CoreTests::colorSegmentationPosterizesGradient()
{
    QImage image(240, 80, QImage::Format_RGB32);
    for (int y = 0; y < 80; ++y) {
        for (int x = 0; x < 240; ++x) {
            const int level = static_cast<int>(std::lround(255.0 * x / 239.0));
            image.setPixelColor(x, y, QColor(level, level, level));
        }
    }

    AlgorithmSettings alg;
    alg.segmentationMode = QStringLiteral("color");
    alg.workingSize = 400;
    alg.colorClusters = 8;
    alg.colorSmoothingPx = 0.0;
    alg.autoLevels = false;
    alg.gamma = 1.0;
    alg.shadeLevels = 6;
    alg.minRegionPercent = 0.0;
    OutputSettings out;

    const PreviewResult preview = generatePreview(image, alg, out);
    QVERIFY2(preview.error.isEmpty(), qPrintable(preview.error));
    QVERIFY(preview.document != nullptr);
    const auto &regions = preview.document->regions;
    QVERIFY2(regions.size() >= 5 && regions.size() <= 16, qPrintable(QStringLiteral("regions=%1").arg(regions.size())));
    QSet<int> shades;
    for (const RegionGeometry &region : regions) {
        QVERIFY(!region.loops.empty());
        QVERIFY(region.shade >= 0 && region.shade < 6);
        shades.insert(region.shade);
    }
    QVERIFY2(shades.size() >= 4, "A greyscale gradient should span several pencil shades");
    QVERIFY(layoutSheet(*preview.document, out).labels.size() > 0);
}

void CoreTests::colorLoopsTileEveryOriginalPixel()
{
    const int width = 24;
    const int height = 18;
    std::mt19937 rng(424242);
    std::uniform_int_distribution<int> channel(0, 255);
    QImage image(width, height, QImage::Format_RGB32);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x)
            image.setPixelColor(x, y, QColor(channel(rng), channel(rng), channel(rng)));
    }

    AlgorithmSettings alg;
    alg.segmentationMode = QStringLiteral("color");
    alg.workingSize = 400;
    alg.colorClusters = 6;
    alg.colorSmoothingPx = 0.0;
    alg.autoLevels = false;
    alg.shadeLevels = 5;
    alg.minRegionPercent = 0.0;
    const ColorImage color = makeWorkingColor(image, alg.workingSize);
    const Segmentation seg = segmentColorImage(color, alg);
    QVERIFY(!seg.regions.empty());

    const VectorDocument doc = vectorizeSegmentation(seg, 0.0);
    QCOMPARE(doc.usedTolerancePx, 0.0);
    QCOMPARE(doc.regions.size(), seg.regions.size());
    QVERIFY(!doc.chains.empty());
    for (std::size_t r = 0; r < doc.regions.size(); ++r)
        QVERIFY2(!doc.regions[r].loops.empty(), "Every color region needs at least one assembled loop");

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const double px = static_cast<double>(x) + 0.5;
            const double py = static_cast<double>(y) + 0.5;
            int containing = -1;
            int matches = 0;
            for (std::size_t r = 0; r < doc.regions.size(); ++r) {
                if (pointInRegionLoops(doc.regions[r], px, py)) {
                    containing = static_cast<int>(r);
                    ++matches;
                }
            }
            const int expected = seg.regionAt[static_cast<std::size_t>(y * width + x)];
            QVERIFY2(matches == 1 && containing == expected,
                     qPrintable(QStringLiteral("pixel (%1,%2): expected region %3, found %4 matches")
                                    .arg(x)
                                    .arg(y)
                                    .arg(expected)
                                    .arg(matches)));
        }
    }
}

void CoreTests::colorToneAssignmentUsesRegionControls()
{
    VectorDocument doc;
    doc.shadeLevels = 3;
    RegionGeometry low;
    low.area = 10;
    low.meanTone = 0.25;
    RegionGeometry high;
    high.area = 10;
    high.meanTone = 0.75;
    doc.regions = {low, high};

    AlgorithmSettings alg;
    alg.segmentationMode = QStringLiteral("color");
    alg.shadeLevels = 3;
    alg.gamma = 1.0;
    alg.autoLevels = false;
    applyColorTones(doc, alg);
    QCOMPARE(doc.regions[0].shade, 2); // darker region -> darker pencil code
    QCOMPARE(doc.regions[1].shade, 1);

    alg.autoLevels = true;
    alg.contrastClipPercent = 0.0;
    applyColorTones(doc, alg);
    QCOMPARE(doc.regions[0].shade, 2); // darkest -> black / highest code
    QCOMPARE(doc.regions[1].shade, 0); // lightest -> bare paper
    // Raw region lightness is retained so tone-only changes can be reapplied without
    // re-segmenting.
    QCOMPARE(doc.regions[0].meanTone, 0.25);
    QCOMPARE(doc.regions[1].meanTone, 0.75);

    alg.shadeLevels = 5;
    applyColorTones(doc, alg);
    QCOMPARE(doc.shadeLevels, 5);
    QCOMPARE(doc.regions[0].shade, 4);
    QCOMPARE(doc.regions[1].shade, 0);
}

void CoreTests::focusRectPreservesSubtleDetail()
{
    // A skin-colored block with a narrow, slightly darker vertical shading stripe. The stripe
    // passes the area threshold but is thinner than the normal drawability cleanup limit. It
    // has low edge contrast, so only the manual focus rectangle should keep it.
    const int width = 240;
    const int height = 160;
    QImage image(width, height, QImage::Format_RGB32);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            QColor color(120, 130, 140);
            if (x >= 60 && x < 180 && y >= 20 && y < 140)
                color = QColor(214, 165, 135);
            if (x >= 117 && x < 123 && y >= 40 && y < 120)
                color = QColor(201, 152, 125); // subtle: a low-contrast shadow strip
            image.setPixelColor(x, y, color);
        }
    }

    AlgorithmSettings alg;
    alg.segmentationMode = QStringLiteral("color");
    alg.workingSize = 400;
    alg.colorClusters = 8;
    alg.colorSmoothingPx = 2.0;
    alg.autoLevels = false;
    alg.shadeLevels = 5;
    alg.minRegionPercent = 0.16;
    alg.boundaryTolerancePx = 0.5;
    OutputSettings out;

    const PreviewResult plain = generatePreview(image, alg, out);
    QVERIFY2(plain.error.isEmpty(), qPrintable(plain.error));

    alg.focusX = 108.0 / width;
    alg.focusY = 32.0 / height;
    alg.focusWidth = 24.0 / width;
    alg.focusHeight = 96.0 / height;
    const PreviewResult focused = generatePreview(image, alg, out);
    QVERIFY2(focused.error.isEmpty(), qPrintable(focused.error));

    QVERIFY(focused.document != nullptr);
    QVERIFY(plain.document != nullptr);
    QVERIFY2(focused.document->regions.size() > plain.document->regions.size(),
             "The focus rectangle should keep extra detail");
    QVERIFY(focused.document->chains.size() > plain.document->chains.size());

    const int plainRegion = regionContaining(*plain.document, 120.0, 80.0);
    const int focusedRegion = regionContaining(*focused.document, 120.0, 80.0);
    QVERIFY(plainRegion >= 0);
    QVERIFY(focusedRegion >= 0);
    const PixelBounds plainBounds = boundsOfRegion(plain.document->regions[static_cast<std::size_t>(plainRegion)]);
    const PixelBounds focusedBounds = boundsOfRegion(focused.document->regions[static_cast<std::size_t>(focusedRegion)]);
    QVERIFY2(plainBounds.width() > 50, "Without focus the subtle stripe is absorbed into the face region");
    QVERIFY2(focusedBounds.width() <= 10, "With focus the subtle stripe survives as its own thin region");
    QVERIFY(focusedBounds.height() >= 60);
    QCOMPARE(static_cast<int>(focused.layout.labels.size()) + focused.layout.omittedLabels,
             static_cast<int>(focused.document->regions.size()));
}

void CoreTests::autoSkinDetailZoneKeepsFacialFeatures()
{
    // A synthetic portrait: a textured skin-colored face with dark eyes and a darker mouth.
    // Without a manual focus rectangle, the automatically detected detailed skin zone must
    // keep the eyes and mouth as separate small segments instead of absorbing them.
    const int width = 240;
    const int height = 300;
    QImage image(width, height, QImage::Format_RGB32);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            QColor color(120, 130, 140);
            if (x >= 60 && x < 180 && y >= 70 && y < 270) {
                const int texture = ((x / 6 + y / 6) % 2 == 0) ? 5 : -5;
                color = QColor(214 + texture, 165 + texture, 135 + texture);
            }
            const auto inEllipse = [](int px, int py, int cx, int cy, int rx, int ry) {
                const double dx = static_cast<double>(px - cx) / rx;
                const double dy = static_cast<double>(py - cy) / ry;
                return dx * dx + dy * dy <= 1.0;
            };
            if (inEllipse(x, y, 100, 145, 13, 7) || inEllipse(x, y, 160, 145, 13, 7))
                color = QColor(35, 30, 28);
            if (x >= 118 && x < 162 && y >= 210 && y < 218)
                color = QColor(125, 50, 48);
            image.setPixelColor(x, y, color);
        }
    }

    AlgorithmSettings alg;
    alg.segmentationMode = QStringLiteral("color");
    alg.workingSize = 400;
    alg.colorClusters = 12;
    alg.colorSmoothingPx = 2.0;
    alg.autoLevels = false;
    alg.shadeLevels = 6;
    alg.minRegionPercent = 0.16;
    alg.boundaryTolerancePx = 0.5;
    OutputSettings out;

    const PreviewResult preview = generatePreview(image, alg, out);
    QVERIFY2(preview.error.isEmpty(), qPrintable(preview.error));
    QVERIFY(preview.document != nullptr);

    const int eye = regionContaining(*preview.document, 100.5, 145.5);
    const int mouth = regionContaining(*preview.document, 140.5, 214.5);
    const int cheek = regionContaining(*preview.document, 80.5, 180.5);
    QVERIFY(eye >= 0);
    QVERIFY(mouth >= 0);
    QVERIFY(cheek >= 0);
    QVERIFY(eye != cheek);
    QVERIFY(mouth != cheek);
    const PixelBounds eyeBounds = boundsOfRegion(preview.document->regions[static_cast<std::size_t>(eye)]);
    const PixelBounds mouthBounds = boundsOfRegion(preview.document->regions[static_cast<std::size_t>(mouth)]);
    QVERIFY2(eyeBounds.width() <= 40, qPrintable(QStringLiteral("eye width=%1").arg(eyeBounds.width())));
    QVERIFY2(eyeBounds.height() <= 24, qPrintable(QStringLiteral("eye height=%1").arg(eyeBounds.height())));
    QVERIFY2(mouthBounds.width() <= 60, qPrintable(QStringLiteral("mouth width=%1").arg(mouthBounds.width())));
    QVERIFY2(mouthBounds.height() <= 18, qPrintable(QStringLiteral("mouth height=%1").arg(mouthBounds.height())));
}

void CoreTests::highDetailThinFeatureSurvivesOutsideFocus()
{
    // A high-contrast thin dark bar (eye/glasses-like) on a skin-colored block. Even without a
    // manual focus rectangle, the importance-aware cleanup should keep this feature.
    const int width = 240;
    const int height = 160;
    QImage image(width, height, QImage::Format_RGB32);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            QColor color(120, 130, 140);
            if (x >= 60 && x < 180 && y >= 20 && y < 140)
                color = QColor(214, 165, 135);
            if (x >= 117 && x < 123 && y >= 45 && y < 115)
                color = QColor(35, 30, 28);
            image.setPixelColor(x, y, color);
        }
    }

    AlgorithmSettings alg;
    alg.segmentationMode = QStringLiteral("color");
    alg.workingSize = 400;
    alg.colorClusters = 8;
    alg.colorSmoothingPx = 0.0;
    alg.autoLevels = false;
    alg.shadeLevels = 5;
    alg.minRegionPercent = 0.16;
    alg.boundaryTolerancePx = 0.5;
    OutputSettings out;

    const PreviewResult preview = generatePreview(image, alg, out);
    QVERIFY2(preview.error.isEmpty(), qPrintable(preview.error));
    QVERIFY(preview.document != nullptr);
    const int region = regionContaining(*preview.document, 120.0, 80.0);
    QVERIFY(region >= 0);
    const PixelBounds bounds = boundsOfRegion(preview.document->regions[static_cast<std::size_t>(region)]);
    QVERIFY2(bounds.width() <= 10, "A high-contrast thin feature should survive without a focus rectangle");
    QVERIFY(bounds.height() >= 60);
}

void CoreTests::toneModePipelineStillWorks()
{
    AlgorithmSettings alg;
    alg.segmentationMode = QStringLiteral("tone");
    alg.workingSize = 400;
    alg.blurSigma = 0.0;
    alg.autoLevels = false;
    alg.gamma = 1.0;
    alg.shadeLevels = 4;
    alg.minRegionPercent = 0.5;
    alg.boundaryTolerancePx = 0.7;

    OutputSettings out;
    out.paper = QStringLiteral("a4");
    out.orientation = QStringLiteral("auto");
    out.includeReference = true;

    const GenerationResult result = generateWorksheet(makeTestImage(), alg, out, QStringLiteral("Legacy tone"));
    QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
    QVERIFY(!result.html.isEmpty());
    QVERIFY(result.stats.regionCount > 0);
    QCOMPARE(result.stats.labeledRegions + result.stats.omittedLabels, result.stats.regionCount);
    QVERIFY(result.html.contains("Tone reference"));
    QCOMPARE(result.html.count("<svg"), 2);

    const PreviewResult preview = generatePreview(makeTestImage(), alg, out);
    QVERIFY2(preview.error.isEmpty(), qPrintable(preview.error));
    QCOMPARE(static_cast<int>(preview.document->regions.size()), result.stats.regionCount);
    QCOMPARE(static_cast<int>(preview.layout.labels.size()), result.stats.labeledRegions);
}

QTEST_GUILESS_MAIN(CoreTests)
#include "test_core.moc"
