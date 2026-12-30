#include "app/PreviewController.h"

#include "core/SheetLayout.h"

#include <QCoreApplication>
#include <QImage>
#include <QStringList>

#include <QtTest>

#include <algorithm>
#include <memory>
#include <vector>

using namespace pencil;

namespace {

struct Update {
    std::shared_ptr<const SheetScene> scene;
    bool refined = false;
};

struct Recorder {
    std::vector<Update> updates;
    std::vector<bool> busyStates;
    int cleared = 0;
    int exports = 0;
    QStringList errors;
    QStringList events;
    GenerationResult lastExport;
};

void attach(PreviewController &controller, Recorder &recorder)
{
    QObject::connect(&controller, &PreviewController::previewUpdated, &controller,
                     [&recorder](std::shared_ptr<const SheetScene> scene, bool refined) {
                         recorder.updates.push_back(Update{std::move(scene), refined});
                         recorder.events.append(refined ? QStringLiteral("preview:refined") : QStringLiteral("preview:draft"));
                     });
    QObject::connect(&controller, &PreviewController::previewCleared, &controller, [&recorder]() {
        ++recorder.cleared;
        recorder.events.append(QStringLiteral("cleared"));
    });
    QObject::connect(&controller, &PreviewController::previewBusyChanged, &controller, [&recorder](bool busy) {
        recorder.busyStates.push_back(busy);
    });
    QObject::connect(&controller, &PreviewController::previewFailed, &controller, [&recorder](const QString &message) {
        recorder.errors.append(message);
    });
    QObject::connect(&controller, &PreviewController::exportFinished, &controller,
                     [&recorder](const GenerationResult &result) {
                         ++recorder.exports;
                         recorder.lastExport = result;
                         recorder.events.append(QStringLiteral("export"));
                     });
}

AlgorithmSettings makeAlgorithm()
{
    AlgorithmSettings alg;
    alg.segmentationMode = QStringLiteral("color");
    alg.workingSize = 500;
    alg.colorClusters = 6;
    alg.colorSmoothingPx = 1.0;
    alg.blurSigma = 0.0;
    alg.autoLevels = false;
    alg.gamma = 1.0;
    alg.shadeLevels = 5;
    alg.minRegionPercent = 0.5;
    alg.boundaryTolerancePx = 0.5;
    return alg;
}

QImage makeTestImage(int width = 480, int height = 320)
{
    QImage image(width, height, QImage::Format_RGB32);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            int level = 35 + (x * 190) / std::max(1, width - 1);
            if (x > width / 5 && x < width / 2 && y > height / 2)
                level = 40;
            if (x > width / 2 && y < height / 3)
                level = 225;
            if (y > height * 4 / 5)
                level = std::max(0, level - 50);
            image.setPixelColor(x, y, QColor(level, level, level));
        }
    }
    return image;
}

std::shared_ptr<const SheetScene> lastScene(const Recorder &recorder)
{
    return recorder.updates.empty() ? nullptr : recorder.updates.back().scene;
}

bool waitForRefined(PreviewController &controller, Recorder &recorder)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 8000) {
        QCoreApplication::processEvents();
        if (!recorder.updates.empty() && recorder.updates.back().refined && !controller.isPreviewBusy())
            return true;
        QTest::qWait(10);
    }
    return false;
}

} // namespace

class PreviewControllerTests : public QObject
{
    Q_OBJECT

private slots:
    void draftThenRefinedForNewSource();
    void smallSourceNeedsOnlyOneExactPass();
    void rapidChangesCoalesceToLatestSettings();
    void settingsChangeDiscardsInFlightResult();
    void layoutOnlyChangesReuseVectorDocument();
    void colorToneChangesReanalyzeForShadeMerge();
    void colorBlurChangeDoesNotResegment();
    void colorShapeChangeReanalyzes();
    void focusChangeReanalyzesColorShapes();
    void workingSizeGrowthReusesDraftThenRefines();
    void toneModeReusesLayoutButReanalyzesToneChanges();
    void irrelevantOutputChangesDoNotTriggerPreview();
    void exportUsesFullSettingsAndPreviewResumes();
    void sourceChangeResetsPreviewState();
    void stopAndWaitCancelsPendingPreviewWork();
    void explicitFidelityRunsSinglePass();
};

void PreviewControllerTests::draftThenRefinedForNewSource()
{
    Recorder recorder;
    PreviewController controller(nullptr, PreviewController::Timings{15, 45, 400});
    attach(controller, recorder);
    controller.setSettings(makeAlgorithm(), OutputSettings{});
    controller.setSource(makeTestImage());

    QCOMPARE(recorder.cleared, 1);
    QVERIFY(controller.isPreviewBusy());

    QTRY_VERIFY_WITH_TIMEOUT(recorder.updates.size() >= 2 && recorder.updates.back().refined, 8000);
    QTRY_VERIFY_WITH_TIMEOUT(!controller.isPreviewBusy(), 2000);

    QVERIFY(!recorder.updates.front().refined);
    QVERIFY(recorder.updates.back().refined);
    QVERIFY(recorder.updates.front().scene != nullptr);
    QVERIFY(recorder.updates.front().scene->document != nullptr);
    QCOMPARE(recorder.updates.front().scene->document->width, 400);
    QCOMPARE(recorder.updates.back().scene->document->width, 480);

    for (const Update &update : recorder.updates) {
        QVERIFY(update.scene != nullptr);
        QVERIFY(update.scene->document != nullptr);
        const auto &doc = *update.scene->document;
        QVERIFY(!doc.regions.empty());
        QVERIFY(!update.scene->layout.legend.empty());
        QCOMPARE(static_cast<int>(update.scene->layout.labels.size()) + update.scene->layout.omittedLabels,
                 static_cast<int>(doc.regions.size()));
        QVERIFY(update.scene->layout.worksheetScale > 0.0);
        QVERIFY(update.scene->layout.landscape); // 480 x 320 with auto orientation
    }

    QVERIFY(!recorder.busyStates.empty());
    QCOMPARE(recorder.busyStates.front(), true);
    QCOMPARE(recorder.busyStates.back(), false);
    QVERIFY(recorder.errors.isEmpty());
}

void PreviewControllerTests::smallSourceNeedsOnlyOneExactPass()
{
    Recorder recorder;
    PreviewController controller(nullptr, PreviewController::Timings{10, 80, 400});
    attach(controller, recorder);

    AlgorithmSettings alg = makeAlgorithm();
    alg.workingSize = 500; // above the draft cap, but the 300 px source is never upscaled
    controller.setSettings(alg, OutputSettings{});
    controller.setSource(makeTestImage(300, 200));

    QTRY_VERIFY_WITH_TIMEOUT(recorder.updates.size() == 1 && !controller.isPreviewBusy(), 5000);
    QVERIFY(recorder.updates.front().refined);
    QCOMPARE(recorder.updates.front().scene->document->width, 300);
    QCOMPARE(recorder.updates.front().scene->document->height, 200);

    QTest::qWait(140); // longer than the refine delay: no second pass should be scheduled
    QCOMPARE(recorder.updates.size(), static_cast<std::size_t>(1));
    QVERIFY(!controller.isPreviewBusy());
}

void PreviewControllerTests::rapidChangesCoalesceToLatestSettings()
{
    Recorder recorder;
    PreviewController controller(nullptr, PreviewController::Timings{35, 60, 400});
    attach(controller, recorder);

    controller.setSettings(makeAlgorithm(), OutputSettings{});
    controller.setSource(makeTestImage());

    AlgorithmSettings alg = makeAlgorithm();
    for (int levels = 4; levels <= 9; ++levels) {
        alg.shadeLevels = levels;
        controller.setSettings(alg, OutputSettings{});
    }

    QTRY_VERIFY_WITH_TIMEOUT(!recorder.updates.empty() && recorder.updates.back().refined && !controller.isPreviewBusy(),
                             8000);
    QVERIFY(recorder.updates.size() >= 1);
    for (const Update &update : recorder.updates)
        QCOMPARE(update.scene->document->shadeLevels, 9);
    QCOMPARE(recorder.updates.back().scene->document->shadeLevels, 9);
}

void PreviewControllerTests::settingsChangeDiscardsInFlightResult()
{
    Recorder recorder;
    PreviewController controller(nullptr, PreviewController::Timings{0, 30, 400});
    attach(controller, recorder);

    AlgorithmSettings alg = makeAlgorithm();
    controller.setSettings(alg, OutputSettings{});
    controller.setSource(makeTestImage());

    // Fire the zero-delay draft timer so a draft job with 5 shades is in flight.
    QCoreApplication::processEvents();
    alg.shadeLevels = 7;
    controller.setSettings(alg, OutputSettings{});

    QTRY_VERIFY_WITH_TIMEOUT(!recorder.updates.empty() && recorder.updates.back().refined && !controller.isPreviewBusy(),
                             8000);
    QVERIFY(!recorder.updates.empty());
    for (const Update &update : recorder.updates)
        QCOMPARE(update.scene->document->shadeLevels, 7);
    QCOMPARE(lastScene(recorder)->document->shadeLevels, 7);
}

void PreviewControllerTests::layoutOnlyChangesReuseVectorDocument()
{
    Recorder recorder;
    PreviewController controller(nullptr, PreviewController::Timings{10, 35, 400});
    attach(controller, recorder);
    const AlgorithmSettings alg = makeAlgorithm();
    controller.setSettings(alg, OutputSettings{});
    controller.setSource(makeTestImage());
    QVERIFY(waitForRefined(controller, recorder));

    const std::shared_ptr<const VectorDocument> beforeDocument = lastScene(recorder)->document;
    const std::size_t beforeCount = recorder.updates.size();

    OutputSettings portrait;
    portrait.orientation = QStringLiteral("portrait");
    portrait.lineWidthMm = 0.4;
    controller.setSettings(alg, portrait);

    QCOMPARE(recorder.updates.size(), beforeCount + 1); // relayout happens synchronously from the cache
    QCOMPARE(lastScene(recorder)->document.get(), beforeDocument.get());
    QVERIFY(recorder.updates.back().refined);
    QCOMPARE(lastScene(recorder)->layout.lineWidthMm, 0.4);
    QCOMPARE(lastScene(recorder)->layout.pageWidthMm, 210.0);
    QCOMPARE(lastScene(recorder)->layout.pageHeightMm, 297.0);
    QVERIFY(!lastScene(recorder)->layout.landscape);
    QVERIFY(!controller.isPreviewBusy());

    OutputSettings letterLandscape;
    letterLandscape.paper = QStringLiteral("letter");
    letterLandscape.orientation = QStringLiteral("landscape");
    letterLandscape.lineWidthMm = 0.3;
    controller.setSettings(alg, letterLandscape);

    QCOMPARE(recorder.updates.size(), beforeCount + 2);
    QCOMPARE(lastScene(recorder)->document.get(), beforeDocument.get());
    QVERIFY(recorder.updates.back().refined);
    QCOMPARE(lastScene(recorder)->layout.pageWidthMm, 279.4);
    QCOMPARE(lastScene(recorder)->layout.pageHeightMm, 215.9);
    QCOMPARE(lastScene(recorder)->layout.lineWidthMm, 0.3);
}

void PreviewControllerTests::colorToneChangesReanalyzeForShadeMerge()
{
    Recorder recorder;
    PreviewController controller(nullptr, PreviewController::Timings{10, 35, 400});
    attach(controller, recorder);
    AlgorithmSettings alg = makeAlgorithm();
    controller.setSettings(alg, OutputSettings{});
    controller.setSource(makeTestImage());
    QVERIFY(waitForRefined(controller, recorder));

    const std::shared_ptr<const SheetScene> beforeScene = lastScene(recorder);
    const std::shared_ptr<const VectorDocument> beforeDocument = beforeScene->document;
    const std::size_t beforeCount = recorder.updates.size();
    QCOMPARE(beforeDocument->shadeLevels, 5);

    alg.shadeLevels = 8;
    alg.gamma = 1.15;
    alg.autoLevels = true;
    controller.setSettings(alg, OutputSettings{});

    // Tone changes affect which adjacent regions share a shade, so color mode reanalyzes
    // geometry asynchronously instead of reusing the old merged segments.
    QCOMPARE(recorder.updates.size(), beforeCount);
    QVERIFY(controller.isPreviewBusy());
    QTRY_VERIFY_WITH_TIMEOUT(recorder.updates.size() > beforeCount && recorder.updates.back().refined
                                 && !controller.isPreviewBusy(),
                             8000);
    const std::shared_ptr<const SheetScene> afterScene = lastScene(recorder);
    QVERIFY(afterScene->document.get() != beforeDocument.get());
    QCOMPARE(afterScene->document->shadeLevels, 8);
    QCOMPARE(beforeDocument->shadeLevels, 5); // old scene was not mutated
    // Every shared border now separates two different pencil shades.
    const VectorDocument &doc = *afterScene->document;
    for (std::size_t i = 0; i < doc.adjacency.size(); ++i) {
        for (const auto &[neighbour, shared] : doc.adjacency[i]) {
            Q_UNUSED(shared);
            if (neighbour > static_cast<int>(i) && neighbour < static_cast<int>(doc.regions.size()))
                QVERIFY(doc.regions[i].shade != doc.regions[static_cast<std::size_t>(neighbour)].shade);
        }
    }
    QCOMPARE(static_cast<int>(afterScene->layout.labels.size()) + afterScene->layout.omittedLabels,
             static_cast<int>(doc.regions.size()));
    QVERIFY(!afterScene->layout.legend.empty());
    QVERIFY(afterScene->layout.legend.size() <= 8);
}

void PreviewControllerTests::colorBlurChangeDoesNotResegment()
{
    Recorder recorder;
    PreviewController controller(nullptr, PreviewController::Timings{10, 35, 400});
    attach(controller, recorder);
    AlgorithmSettings alg = makeAlgorithm();
    controller.setSettings(alg, OutputSettings{});
    controller.setSource(makeTestImage());
    QVERIFY(waitForRefined(controller, recorder));

    const std::shared_ptr<const VectorDocument> beforeDocument = lastScene(recorder)->document;
    const std::size_t beforeCount = recorder.updates.size();

    // Gaussian pre-blur belongs to Tone bands mode; in Color shapes mode the edge-preserving
    // smoothing control is used instead, so changing pre-blur should not schedule a job.
    alg.blurSigma = 3.5;
    controller.setSettings(alg, OutputSettings{});
    QCOMPARE(recorder.updates.size(), beforeCount + 1);
    QVERIFY(recorder.updates.back().refined);
    QCOMPARE(lastScene(recorder)->document.get(), beforeDocument.get());
    QVERIFY(!controller.isPreviewBusy());
}

void PreviewControllerTests::colorShapeChangeReanalyzes()
{
    Recorder recorder;
    PreviewController controller(nullptr, PreviewController::Timings{10, 35, 400});
    attach(controller, recorder);
    AlgorithmSettings alg = makeAlgorithm();
    controller.setSettings(alg, OutputSettings{});
    controller.setSource(makeTestImage());
    QVERIFY(waitForRefined(controller, recorder));

    const std::size_t beforeCount = recorder.updates.size();
    alg.colorClusters = 20;
    controller.setSettings(alg, OutputSettings{});
    QCOMPARE(recorder.updates.size(), beforeCount); // no synchronous cached result
    QVERIFY(controller.isPreviewBusy());

    QTRY_VERIFY_WITH_TIMEOUT(!recorder.updates.empty() && recorder.updates.back().refined
                                 && recorder.updates.size() > beforeCount && !controller.isPreviewBusy(),
                             8000);
    QVERIFY(lastScene(recorder)->layout.legend.size() > 0);

    // Edge antialiasing changes the vector geometry, so it must schedule a fresh analysis.
    const std::size_t beforeAntialias = recorder.updates.size();
    alg.antialiasPx = 0.0;
    controller.setSettings(alg, OutputSettings{});
    QCOMPARE(recorder.updates.size(), beforeAntialias);
    QVERIFY(controller.isPreviewBusy());
    QTRY_VERIFY_WITH_TIMEOUT(!recorder.updates.empty() && recorder.updates.back().refined
                                 && recorder.updates.size() > beforeAntialias && !controller.isPreviewBusy(),
                             8000);
    QCOMPARE(lastScene(recorder)->document->antialiasPx, 0.0);
}

void PreviewControllerTests::focusChangeReanalyzesColorShapes()
{
    Recorder recorder;
    PreviewController controller(nullptr, PreviewController::Timings{10, 35, 400});
    attach(controller, recorder);
    AlgorithmSettings alg = makeAlgorithm();
    controller.setSettings(alg, OutputSettings{});
    controller.setSource(makeTestImage());
    QVERIFY(waitForRefined(controller, recorder));

    const std::shared_ptr<const VectorDocument> beforeDocument = lastScene(recorder)->document;
    const std::size_t beforeCount = recorder.updates.size();

    alg.focusX = 0.3;
    alg.focusY = 0.2;
    alg.focusWidth = 0.4;
    alg.focusHeight = 0.5;
    controller.setSettings(alg, OutputSettings{});
    QCOMPARE(recorder.updates.size(), beforeCount); // focus is a shape setting: no cached reuse
    QVERIFY(controller.isPreviewBusy());

    QTRY_VERIFY_WITH_TIMEOUT(recorder.updates.size() > beforeCount && recorder.updates.back().refined
                                 && !controller.isPreviewBusy(),
                             8000);
    // The previous refined preview stays visible during the draft pass, so changing focus
    // produces one refined UI update rather than a draft flash followed by refined.
    QCOMPARE(recorder.updates.size(), beforeCount + 1);
    QVERIFY(lastScene(recorder)->document.get() != beforeDocument.get());
    QVERIFY(!lastScene(recorder)->layout.legend.empty());

    // Clearing the focus rectangle is also a shape change and returns to a fresh analysis.
    const std::size_t focusedCount = recorder.updates.size();
    alg.focusWidth = 0.0;
    alg.focusHeight = 0.0;
    controller.setSettings(alg, OutputSettings{});
    QCOMPARE(recorder.updates.size(), focusedCount);
    QVERIFY(controller.isPreviewBusy());
    QTRY_VERIFY_WITH_TIMEOUT(recorder.updates.size() > focusedCount && recorder.updates.back().refined
                                 && !controller.isPreviewBusy(),
                             8000);
    QCOMPARE(recorder.updates.size(), focusedCount + 1);
}

void PreviewControllerTests::workingSizeGrowthReusesDraftThenRefines()
{
    Recorder recorder;
    PreviewController controller(nullptr, PreviewController::Timings{10, 30, 400});
    attach(controller, recorder);
    AlgorithmSettings alg = makeAlgorithm();
    alg.workingSize = 400; // exact (<= draft cap) with the 400 px working size
    controller.setSettings(alg, OutputSettings{});
    controller.setSource(makeTestImage(480, 320));
    QVERIFY(waitForRefined(controller, recorder));
    QCOMPARE(lastScene(recorder)->document->width, 400);

    const std::size_t beforeCount = recorder.updates.size();
    alg.workingSize = 500; // 500 > draft cap: the 400 px document is now a draft, not final
    controller.setSettings(alg, OutputSettings{});

    QCOMPARE(recorder.updates.size(), beforeCount + 1);
    QVERIFY(!recorder.updates.back().refined);
    QVERIFY(controller.isPreviewBusy());

    QTRY_VERIFY_WITH_TIMEOUT(recorder.updates.size() > beforeCount + 1 && recorder.updates.back().refined
                                 && !controller.isPreviewBusy(),
                             8000);
    QCOMPARE(lastScene(recorder)->document->width, 480);
}

void PreviewControllerTests::toneModeReusesLayoutButReanalyzesToneChanges()
{
    Recorder recorder;
    PreviewController controller(nullptr, PreviewController::Timings{10, 35, 400});
    attach(controller, recorder);
    AlgorithmSettings alg = makeAlgorithm();
    alg.segmentationMode = QStringLiteral("tone");
    OutputSettings out;
    controller.setSettings(alg, out);
    controller.setSource(makeTestImage());
    QVERIFY(waitForRefined(controller, recorder));

    const std::shared_ptr<const VectorDocument> beforeDocument = lastScene(recorder)->document;
    const std::size_t beforeCount = recorder.updates.size();

    out.orientation = QStringLiteral("portrait");
    controller.setSettings(alg, out);
    QCOMPARE(recorder.updates.size(), beforeCount + 1);
    QCOMPARE(lastScene(recorder)->document.get(), beforeDocument.get());
    QVERIFY(recorder.updates.back().refined);
    QVERIFY(!controller.isPreviewBusy());

    // In Tone bands mode, gamma changes the bands themselves, so it must go back to the
    // worker instead of reusing the cached document.
    const std::size_t beforeToneCount = recorder.updates.size();
    alg.gamma = 1.3;
    controller.setSettings(alg, out);
    QCOMPARE(recorder.updates.size(), beforeToneCount);
    QVERIFY(controller.isPreviewBusy());

    QTRY_VERIFY_WITH_TIMEOUT(recorder.updates.size() > beforeToneCount && recorder.updates.back().refined
                                 && !controller.isPreviewBusy(),
                             8000);
}

void PreviewControllerTests::irrelevantOutputChangesDoNotTriggerPreview()
{
    Recorder recorder;
    PreviewController controller(nullptr, PreviewController::Timings{10, 35, 400});
    attach(controller, recorder);
    const AlgorithmSettings alg = makeAlgorithm();
    OutputSettings out;
    controller.setSettings(alg, out);
    controller.setSource(makeTestImage());
    QVERIFY(waitForRefined(controller, recorder));

    const std::size_t count = recorder.updates.size();
    out.includeReference = !out.includeReference;
    out.openAfterGenerate = !out.openAfterGenerate;
    controller.setSettings(alg, out);
    QTest::qWait(90);

    QCOMPARE(recorder.updates.size(), count);
    QVERIFY(!controller.isPreviewBusy());
}

void PreviewControllerTests::exportUsesFullSettingsAndPreviewResumes()
{
    Recorder recorder;
    PreviewController controller(nullptr, PreviewController::Timings{0, 40, 400});
    attach(controller, recorder);
    const AlgorithmSettings alg = makeAlgorithm();
    controller.setSettings(alg, OutputSettings{});
    controller.setSource(makeTestImage());

    // Let the zero-delay draft timer fire so export has to wait behind an in-flight preview job.
    QCoreApplication::processEvents();
    controller.requestExport(QStringLiteral("Test image"), QStringLiteral("test details"));
    QVERIFY(controller.isExportActive());

    QTRY_VERIFY_WITH_TIMEOUT(recorder.exports == 1, 8000);
    const GenerationResult exported = recorder.lastExport;
    QVERIFY2(exported.error.isEmpty(), qPrintable(exported.error));
    QVERIFY(!exported.html.isEmpty());
    QVERIFY(exported.html.contains("<svg"));
    QVERIFY(exported.stats.regionCount > 0);
    QCOMPARE(exported.stats.labeledRegions + exported.stats.omittedLabels, exported.stats.regionCount);
    QVERIFY(!controller.isExportActive());

    // Preview work resumes after the export and converges on the same result.
    QTRY_VERIFY_WITH_TIMEOUT(!recorder.updates.empty() && recorder.updates.back().refined && !controller.isPreviewBusy(),
                             8000);
    const std::shared_ptr<const SheetScene> scene = lastScene(recorder);
    QCOMPARE(static_cast<int>(scene->document->regions.size()), exported.stats.regionCount);
    QCOMPARE(static_cast<int>(scene->layout.labels.size()), exported.stats.labeledRegions);
    QCOMPARE(scene->layout.omittedLabels, exported.stats.omittedLabels);
    QVERIFY(recorder.errors.isEmpty());
}

void PreviewControllerTests::sourceChangeResetsPreviewState()
{
    Recorder recorder;
    PreviewController controller(nullptr, PreviewController::Timings{10, 30, 400});
    attach(controller, recorder);
    controller.setSettings(makeAlgorithm(), OutputSettings{});
    controller.setSource(makeTestImage(480, 320));
    QVERIFY(waitForRefined(controller, recorder));
    QVERIFY(lastScene(recorder)->layout.landscape);
    QCOMPARE(lastScene(recorder)->document->height, 320);

    controller.setSource(makeTestImage(200, 300));
    QCOMPARE(recorder.cleared, 2);
    QTRY_VERIFY_WITH_TIMEOUT(recorder.updates.back().scene->document->height == 300
                                 && recorder.updates.back().refined && !controller.isPreviewBusy(),
                             6000);
    QVERIFY(!lastScene(recorder)->layout.landscape);
    QCOMPARE(lastScene(recorder)->document->width, 200);

    const std::size_t count = recorder.updates.size();
    controller.clearSource();
    QCOMPARE(recorder.cleared, 3);
    QVERIFY(!controller.isPreviewBusy());
    QTest::qWait(90);
    QCOMPARE(recorder.updates.size(), count);
}

void PreviewControllerTests::stopAndWaitCancelsPendingPreviewWork()
{
    Recorder recorder;
    PreviewController controller(nullptr, PreviewController::Timings{0, 40, 400});
    attach(controller, recorder);
    controller.setSettings(makeAlgorithm(), OutputSettings{});
    controller.setSource(makeTestImage());
    QCoreApplication::processEvents(); // start the zero-delay draft job
    controller.stopAndWait();

    QVERIFY(!controller.isPreviewBusy());
    QTest::qWait(150);
    QVERIFY(recorder.updates.empty());
    QVERIFY(recorder.exports == 0);
    QVERIFY(!controller.isPreviewBusy());
}

void PreviewControllerTests::explicitFidelityRunsSinglePass()
{
    Recorder recorder;
    PreviewController controller(nullptr, PreviewController::Timings{10, 35, 400});
    controller.setDraftPreviewEnabled(false);
    QVERIFY(!controller.draftPreviewEnabled());
    attach(controller, recorder);
    AlgorithmSettings alg = makeAlgorithm();
    alg.workingSize = 500;
    controller.setSettings(alg, OutputSettings{});
    controller.setSource(makeTestImage(480, 320));

    QTRY_VERIFY_WITH_TIMEOUT(!recorder.updates.empty() && recorder.updates.back().refined
                                 && !controller.isPreviewBusy(),
                             5000);
    QCOMPARE(recorder.updates.size(), static_cast<std::size_t>(1));
    QCOMPARE(recorder.updates.front().scene->document->width, 480); // full working size, no draft
}

QTEST_GUILESS_MAIN(PreviewControllerTests)
#include "test_preview_controller.moc"
