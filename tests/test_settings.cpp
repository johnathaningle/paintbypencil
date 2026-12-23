#include "app/AppSettings.h"
#include "core/Validation.h"

#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QTemporaryDir>

#include <QtTest>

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
    QCOMPARE(settings.algorithm.workingSize, defaults.algorithm.workingSize);
    QCOMPARE(settings.algorithm.blurSigma, defaults.algorithm.blurSigma);
    QCOMPARE(settings.algorithm.autoLevels, defaults.algorithm.autoLevels);
    QCOMPARE(settings.algorithm.shadeLevels, defaults.algorithm.shadeLevels);
    QCOMPARE(settings.algorithm.minRegionPercent, defaults.algorithm.minRegionPercent);
    QCOMPARE(settings.output.paper, defaults.output.paper);
    QCOMPARE(settings.output.orientation, defaults.output.orientation);
    QCOMPARE(settings.output.includeReference, defaults.output.includeReference);
    QVERIFY(settings.ui.lastInputDir.isEmpty());
}

void SettingsTests::saveAndLoadRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("nested/settings.ini"));

    AppSettings original;
    original.algorithm.workingSize = 2200;
    original.algorithm.blurSigma = 0.8;
    original.algorithm.autoLevels = false;
    original.algorithm.contrastClipPercent = 1.5;
    original.algorithm.gamma = 1.25;
    original.algorithm.shadeLevels = 9;
    original.algorithm.minRegionPercent = 0.15;
    original.algorithm.boundaryTolerancePx = 1.2;
    original.output.paper = QStringLiteral("letter");
    original.output.orientation = QStringLiteral("landscape");
    original.output.lineWidthMm = 0.35;
    original.output.includeReference = false;
    original.output.openAfterGenerate = false;
    original.ui.lastInputDir = dir.filePath(QStringLiteral("inputs"));
    original.ui.lastOutputDir = dir.filePath(QStringLiteral("outputs"));
    original.ui.previewMode = QStringLiteral("reference");
    original.ui.windowGeometry = QByteArray("geometry-bytes");

    QString error;
    QVERIFY2(saveAppSettings(path, original, &error), qPrintable(error));
    QVERIFY(QFileInfo::exists(path));

    QFile raw(path);
    QVERIFY(raw.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(raw.readAll());
    QVERIFY(text.contains(QStringLiteral("[algorithm]")));
    QVERIFY(text.contains(QStringLiteral("working_size=2200")));
    QVERIFY(text.contains(QStringLiteral("shade_levels=9")));
    QVERIFY(text.contains(QStringLiteral("open_after_generate=false")));
    QVERIFY(text.contains(QStringLiteral("schema=1")));

    AppSettings loaded;
    QVERIFY2(loadAppSettings(path, loaded, &error), qPrintable(error));
    QCOMPARE(loaded.algorithm.workingSize, original.algorithm.workingSize);
    QCOMPARE(loaded.algorithm.blurSigma, original.algorithm.blurSigma);
    QCOMPARE(loaded.algorithm.autoLevels, original.algorithm.autoLevels);
    QCOMPARE(loaded.algorithm.contrastClipPercent, original.algorithm.contrastClipPercent);
    QCOMPARE(loaded.algorithm.gamma, original.algorithm.gamma);
    QCOMPARE(loaded.algorithm.shadeLevels, original.algorithm.shadeLevels);
    QCOMPARE(loaded.algorithm.minRegionPercent, original.algorithm.minRegionPercent);
    QCOMPARE(loaded.algorithm.boundaryTolerancePx, original.algorithm.boundaryTolerancePx);
    QCOMPARE(loaded.output.paper, original.output.paper);
    QCOMPARE(loaded.output.orientation, original.output.orientation);
    QCOMPARE(loaded.output.lineWidthMm, original.output.lineWidthMm);
    QCOMPARE(loaded.output.includeReference, original.output.includeReference);
    QCOMPARE(loaded.output.openAfterGenerate, original.output.openAfterGenerate);
    QCOMPARE(loaded.ui.lastInputDir, original.ui.lastInputDir);
    QCOMPARE(loaded.ui.lastOutputDir, original.ui.lastOutputDir);
    QCOMPARE(loaded.ui.previewMode, QStringLiteral("reference"));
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
working_size=99999
blur_sigma=-3
auto_levels=banana
contrast_clip_percent=99
gamma=not-a-number
shade_levels=99
min_region_percent=-2
boundary_tolerance_px=50

[output]
paper=A3
orientation=diagonal
line_width_mm=0
include_reference=banana
open_after_generate=0

[ui]
last_input_dir=/tmp/example
preview_mode=sideways
)");
    file.close();

    AppSettings settings;
    QString error;
    QVERIFY2(loadAppSettings(path, settings, &error), qPrintable(error));
    QCOMPARE(settings.algorithm.workingSize, kMaxWorkingSize);
    QCOMPARE(settings.algorithm.blurSigma, kMinBlurSigma);
    QCOMPARE(settings.algorithm.autoLevels, true); // malformed bool falls back to its default
    QCOMPARE(settings.algorithm.contrastClipPercent, kMaxContrastClipPercent);
    QCOMPARE(settings.algorithm.gamma, AlgorithmSettings{}.gamma);
    QCOMPARE(settings.algorithm.shadeLevels, kMaxShadeLevels);
    QCOMPARE(settings.algorithm.minRegionPercent, kMinRegionPercent);
    QCOMPARE(settings.algorithm.boundaryTolerancePx, kMaxBoundaryTolerancePx);
    QCOMPARE(settings.output.paper, QStringLiteral("a4"));
    QCOMPARE(settings.output.orientation, QStringLiteral("auto"));
    QCOMPARE(settings.output.lineWidthMm, kMinLineWidthMm);
    QCOMPARE(settings.output.includeReference, true);
    QCOMPARE(settings.output.openAfterGenerate, false);
    QCOMPARE(settings.ui.lastInputDir, QStringLiteral("/tmp/example"));
    QCOMPARE(settings.ui.previewMode, QStringLiteral("worksheet"));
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
    alg.blurSigma = std::numeric_limits<double>::quiet_NaN();
    alg.gamma = std::numeric_limits<double>::infinity();
    alg.minRegionPercent = -std::numeric_limits<double>::infinity();
    alg.workingSize = 1;
    QVERIFY(validate(alg));
    QCOMPARE(alg.blurSigma, AlgorithmSettings{}.blurSigma);
    QCOMPARE(alg.gamma, AlgorithmSettings{}.gamma);
    QCOMPARE(alg.minRegionPercent, AlgorithmSettings{}.minRegionPercent);
    QCOMPARE(alg.workingSize, kMinWorkingSize);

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
