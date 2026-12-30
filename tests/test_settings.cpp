#include "app/AppSettings.h"
#include "core/Validation.h"

#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QTemporaryDir>

#include <QtTest>

#include <cmath>
#include <limits>

using namespace pencil;

class SettingsTests : public QObject
{
    Q_OBJECT

private slots:
    void missingFileGivesDefaults();
    void saveAndLoadRoundTrip();
    void invalidValuesAreClampedOrDefaulted();
    void unknownKeysSurviveSave();
    void validationReplacesNonFiniteNumbers();
    void defaultPathIsAnIniFile();
};

void SettingsTests::missingFileGivesDefaults()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    AppSettings settings;
    settings.algorithm.shadeLevels = 99;
    QString error;
    QVERIFY(loadAppSettings(dir.filePath(QStringLiteral("does-not-exist.ini")), settings, &error));
    QVERIFY(error.isEmpty());
    const AppSettings defaults;
    QCOMPARE(settings.algorithm.segmentationMode, defaults.algorithm.segmentationMode);
    QCOMPARE(settings.algorithm.workingSize, defaults.algorithm.workingSize);
    QCOMPARE(settings.algorithm.colorClusters, defaults.algorithm.colorClusters);
    QCOMPARE(settings.algorithm.colorSmoothingPx, defaults.algorithm.colorSmoothingPx);
    QCOMPARE(settings.algorithm.antialiasPx, defaults.algorithm.antialiasPx);
    QCOMPARE(settings.algorithm.blurSigma, defaults.algorithm.blurSigma);
    QCOMPARE(settings.algorithm.autoLevels, defaults.algorithm.autoLevels);
    QCOMPARE(settings.algorithm.shadeLevels, defaults.algorithm.shadeLevels);
    QCOMPARE(settings.algorithm.minRegionPercent, defaults.algorithm.minRegionPercent);
    QCOMPARE(settings.output.paper, defaults.output.paper);
    QCOMPARE(settings.output.orientation, defaults.output.orientation);
    QCOMPARE(settings.output.includeReference, defaults.output.includeReference);
    QCOMPARE(settings.ui.previewMode, QStringLiteral("reference"));
    QCOMPARE(settings.ui.previewFidelity, QStringLiteral("default"));
    QVERIFY(settings.ui.lastInputDir.isEmpty());
}

void SettingsTests::saveAndLoadRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("nested/settings.ini"));

    AppSettings original;
    original.algorithm.segmentationMode = QStringLiteral("tone");
    original.algorithm.workingSize = 2200;
    original.algorithm.colorClusters = 21;
    original.algorithm.colorSmoothingPx = 1.5;
    original.algorithm.blurSigma = 0.8;
    original.algorithm.autoLevels = false;
    original.algorithm.contrastClipPercent = 1.5;
    original.algorithm.gamma = 1.25;
    original.algorithm.shadeLevels = 9;
    original.algorithm.minRegionPercent = 0.15;
    original.algorithm.boundaryTolerancePx = 1.2;
    original.algorithm.antialiasPx = 0.6;
    original.output.paper = QStringLiteral("letter");
    original.output.orientation = QStringLiteral("landscape");
    original.output.lineWidthMm = 0.35;
    original.output.includeReference = false;
    original.output.openAfterGenerate = false;
    original.ui.lastInputDir = dir.filePath(QStringLiteral("inputs"));
    original.ui.lastOutputDir = dir.filePath(QStringLiteral("outputs"));
    original.ui.previewMode = QStringLiteral("reference");
    original.ui.previewFidelity = QStringLiteral("draft");
    original.ui.windowGeometry = QByteArray("geometry-bytes");

    QString error;
    QVERIFY2(saveAppSettings(path, original, &error), qPrintable(error));
    QVERIFY(QFileInfo::exists(path));

    QFile raw(path);
    QVERIFY(raw.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(raw.readAll());
    QVERIFY(text.contains(QStringLiteral("[algorithm]")));
    QVERIFY(text.contains(QStringLiteral("segmentation_mode=tone")));
    QVERIFY(text.contains(QStringLiteral("working_size=2200")));
    QVERIFY(text.contains(QStringLiteral("color_clusters=21")));
    QVERIFY(text.contains(QStringLiteral("color_smoothing_px=1.5")));
    QVERIFY(text.contains(QStringLiteral("shade_levels=9")));
    QVERIFY(text.contains(QStringLiteral("antialias_px=0.6")));
    QVERIFY(text.contains(QStringLiteral("preview_fidelity=draft")));
    QVERIFY(text.contains(QStringLiteral("open_after_generate=false")));
    QVERIFY(text.contains(QStringLiteral("schema=2")));

    AppSettings loaded;
    QVERIFY2(loadAppSettings(path, loaded, &error), qPrintable(error));
    QCOMPARE(loaded.algorithm.segmentationMode, original.algorithm.segmentationMode);
    QCOMPARE(loaded.algorithm.workingSize, original.algorithm.workingSize);
    QCOMPARE(loaded.algorithm.colorClusters, original.algorithm.colorClusters);
    QCOMPARE(loaded.algorithm.colorSmoothingPx, original.algorithm.colorSmoothingPx);
    QCOMPARE(loaded.algorithm.blurSigma, original.algorithm.blurSigma);
    QCOMPARE(loaded.algorithm.autoLevels, original.algorithm.autoLevels);
    QCOMPARE(loaded.algorithm.contrastClipPercent, original.algorithm.contrastClipPercent);
    QCOMPARE(loaded.algorithm.gamma, original.algorithm.gamma);
    QCOMPARE(loaded.algorithm.shadeLevels, original.algorithm.shadeLevels);
    QCOMPARE(loaded.algorithm.minRegionPercent, original.algorithm.minRegionPercent);
    QCOMPARE(loaded.algorithm.boundaryTolerancePx, original.algorithm.boundaryTolerancePx);
    QCOMPARE(loaded.algorithm.antialiasPx, original.algorithm.antialiasPx);
    QCOMPARE(loaded.output.paper, original.output.paper);
    QCOMPARE(loaded.output.orientation, original.output.orientation);
    QCOMPARE(loaded.output.lineWidthMm, original.output.lineWidthMm);
    QCOMPARE(loaded.output.includeReference, original.output.includeReference);
    QCOMPARE(loaded.output.openAfterGenerate, original.output.openAfterGenerate);
    QCOMPARE(loaded.ui.lastInputDir, original.ui.lastInputDir);
    QCOMPARE(loaded.ui.lastOutputDir, original.ui.lastOutputDir);
    QCOMPARE(loaded.ui.previewMode, QStringLiteral("reference"));
    QCOMPARE(loaded.ui.previewFidelity, QStringLiteral("draft"));
    QCOMPARE(loaded.ui.windowGeometry, original.ui.windowGeometry);
}

void SettingsTests::invalidValuesAreClampedOrDefaulted()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("bad.ini"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
    file.write(R"([algorithm]
segmentation_mode=banana
working_size=99999
color_clusters=999
color_smoothing_px=-4
blur_sigma=-3
auto_levels=banana
contrast_clip_percent=99
gamma=not-a-number
shade_levels=99
min_region_percent=-2
boundary_tolerance_px=50
antialias_px=99

[output]
paper=A3
orientation=diagonal
line_width_mm=0
include_reference=banana
open_after_generate=0

[ui]
last_input_dir=/tmp/example
preview_mode=sideways
preview_fidelity=ultra
)");
    file.close();

    AppSettings settings;
    QString error;
    QVERIFY2(loadAppSettings(path, settings, &error), qPrintable(error));
    QCOMPARE(settings.algorithm.segmentationMode, QStringLiteral("color"));
    QCOMPARE(settings.algorithm.workingSize, kMaxWorkingSize);
    QCOMPARE(settings.algorithm.colorClusters, kMaxColorClusters);
    QCOMPARE(settings.algorithm.colorSmoothingPx, kMinColorSmoothingPx);
    QCOMPARE(settings.algorithm.blurSigma, kMinBlurSigma);
    QCOMPARE(settings.algorithm.autoLevels, true); // malformed bool falls back to its default
    QCOMPARE(settings.algorithm.contrastClipPercent, kMaxContrastClipPercent);
    QCOMPARE(settings.algorithm.gamma, AlgorithmSettings{}.gamma);
    QCOMPARE(settings.algorithm.shadeLevels, kMaxShadeLevels);
    QCOMPARE(settings.algorithm.minRegionPercent, kMinRegionPercent);
    QCOMPARE(settings.algorithm.boundaryTolerancePx, kMaxBoundaryTolerancePx);
    QCOMPARE(settings.algorithm.antialiasPx, kMaxAntialiasPx);
    QCOMPARE(settings.output.paper, QStringLiteral("a4"));
    QCOMPARE(settings.output.orientation, QStringLiteral("auto"));
    QCOMPARE(settings.output.lineWidthMm, kMinLineWidthMm);
    QCOMPARE(settings.output.includeReference, true);
    QCOMPARE(settings.output.openAfterGenerate, false);
    QCOMPARE(settings.ui.lastInputDir, QStringLiteral("/tmp/example"));
    QCOMPARE(settings.ui.previewMode, QStringLiteral("reference"));
    QCOMPARE(settings.ui.previewFidelity, QStringLiteral("default"));
}

void SettingsTests::unknownKeysSurviveSave()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("forward.ini"));
    {
        QSettings file(path, QSettings::IniFormat);
        file.beginGroup(QStringLiteral("future"));
        file.setValue(QStringLiteral("mystery"), 42);
        file.endGroup();
        file.beginGroup(QStringLiteral("algorithm"));
        file.setValue(QStringLiteral("new_knob_from_a_later_version"), QStringLiteral("keep me"));
        file.setValue(QStringLiteral("shade_levels"), 8);
        file.endGroup();
    }

    AppSettings settings;
    QVERIFY(loadAppSettings(path, settings));
    QCOMPARE(settings.algorithm.shadeLevels, 8);
    settings.algorithm.shadeLevels = 7;
    QVERIFY(saveAppSettings(path, settings));

    QSettings file(path, QSettings::IniFormat);
    file.beginGroup(QStringLiteral("future"));
    QCOMPARE(file.value(QStringLiteral("mystery")).toInt(), 42);
    file.endGroup();
    file.beginGroup(QStringLiteral("algorithm"));
    QCOMPARE(file.value(QStringLiteral("new_knob_from_a_later_version")).toString(), QStringLiteral("keep me"));
    QCOMPARE(file.value(QStringLiteral("shade_levels")).toInt(), 7);
    file.endGroup();
}

void SettingsTests::validationReplacesNonFiniteNumbers()
{
    AlgorithmSettings alg;
    alg.segmentationMode = QStringLiteral("not-a-mode");
    alg.colorClusters = 1;
    alg.colorSmoothingPx = std::numeric_limits<double>::quiet_NaN();
    alg.blurSigma = std::numeric_limits<double>::quiet_NaN();
    alg.gamma = std::numeric_limits<double>::infinity();
    alg.minRegionPercent = -std::numeric_limits<double>::infinity();
    alg.antialiasPx = std::numeric_limits<double>::quiet_NaN();
    alg.workingSize = 1;
    QVERIFY(validate(alg));
    QCOMPARE(alg.segmentationMode, AlgorithmSettings{}.segmentationMode);
    QCOMPARE(alg.colorClusters, kMinColorClusters);
    QCOMPARE(alg.colorSmoothingPx, AlgorithmSettings{}.colorSmoothingPx);
    QCOMPARE(alg.blurSigma, AlgorithmSettings{}.blurSigma);
    QCOMPARE(alg.gamma, AlgorithmSettings{}.gamma);
    QCOMPARE(alg.minRegionPercent, AlgorithmSettings{}.minRegionPercent);
    QCOMPARE(alg.antialiasPx, AlgorithmSettings{}.antialiasPx);
    QCOMPARE(alg.workingSize, kMinWorkingSize);

    AlgorithmSettings focus;
    focus.focusX = 0.8;
    focus.focusY = 0.9;
    focus.focusWidth = 0.5;
    focus.focusHeight = 0.5;
    QVERIFY(validate(focus));
    QVERIFY(std::abs(focus.focusX - 0.8) < 1e-12);
    QVERIFY(std::abs(focus.focusY - 0.9) < 1e-12);
    QVERIFY(std::abs(focus.focusWidth - 0.2) < 1e-12);
    QVERIFY(std::abs(focus.focusHeight - 0.1) < 1e-12);
    QVERIFY(!validate(focus));

    AlgorithmSettings tinyFocus;
    tinyFocus.focusX = 0.4;
    tinyFocus.focusY = 0.4;
    tinyFocus.focusWidth = 0.01;
    tinyFocus.focusHeight = 0.4;
    QVERIFY(validate(tinyFocus));
    QCOMPARE(tinyFocus.focusX, 0.0);
    QCOMPARE(tinyFocus.focusY, 0.0);
    QCOMPARE(tinyFocus.focusWidth, 0.0);
    QCOMPARE(tinyFocus.focusHeight, 0.0);

    OutputSettings out;
    out.paper = QStringLiteral("poster");
    out.orientation = QStringLiteral("sideways");
    out.lineWidthMm = 99.0;
    QVERIFY(validate(out));
    QCOMPARE(out.paper, QStringLiteral("a4"));
    QCOMPARE(out.orientation, QStringLiteral("auto"));
    QCOMPARE(out.lineWidthMm, kMaxLineWidthMm);
    QVERIFY(!validate(out));
}

void SettingsTests::defaultPathIsAnIniFile()
{
    const QString path = defaultSettingsPath();
    QVERIFY(path.endsWith(QStringLiteral("settings.ini"), Qt::CaseInsensitive));
    QVERIFY(!QFileInfo(path).fileName().isEmpty());
}

QTEST_GUILESS_MAIN(SettingsTests)
#include "test_settings.moc"
