#include "app/AppSettings.h"

#include "core/Validation.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QVariant>

#include <cmath>

namespace pencil {
namespace {

//Chore: Do we really need a helper for this?
int readInt(QSettings &settings, const char *key, int fallback)
{
    const QVariant value = settings.value(QLatin1String(key));
    if (!value.isValid())
        return fallback;
    bool ok = false;
    const int result = value.toInt(&ok);
    return ok ? result : fallback;
}

//Chore: Do we really need a helper for this?
double readDouble(QSettings &settings, const char *key, double fallback)
{
    const QVariant value = settings.value(QLatin1String(key));
    if (!value.isValid())
        return fallback;
    bool ok = false;
    const double result = value.toDouble(&ok);
    return ok && std::isfinite(result) ? result : fallback;
}

//Chore: Do we really need a helper for this?
bool readBool(QSettings &settings, const char *key, bool fallback)
{
    const QVariant value = settings.value(QLatin1String(key));
    if (!value.isValid())
        return fallback;
    const QString text = value.toString().trimmed().toLower();
    if (text == QLatin1String("true") || text == QLatin1String("1"))
        return true;
    if (text == QLatin1String("false") || text == QLatin1String("0"))
        return false;
    return fallback;
}

//Chore: Do we really need a helper for this?
QString readString(QSettings &settings, const char *key, const QString &fallback)
{
    const QVariant value = settings.value(QLatin1String(key));
    return value.isValid() ? value.toString() : fallback;
}

} // namespace

QString defaultSettingsPath()
{
    QString directory = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    if (directory.isEmpty())
        directory = QDir::home().filePath(QStringLiteral(".config/PaintByPencil"));
    return QDir(directory).filePath(QStringLiteral("settings.ini"));
}

bool loadAppSettings(const QString &path, AppSettings &settings, QString *error)
{
    const AppSettings defaults;
    settings.algorithm = defaults.algorithm;
    settings.output = defaults.output;
    settings.ui = defaults.ui;

    QSettings file(path, QSettings::IniFormat);
    if (file.status() != QSettings::NoError) {
        if (error)
            *error = QStringLiteral("Could not read settings file: %1").arg(path);
        return false;
    }

    file.beginGroup(QStringLiteral("meta"));
    const int schema = readInt(file, "schema", 1);
    file.endGroup();
    Q_UNUSED(schema);

    auto &alg = settings.algorithm;
    file.beginGroup(QStringLiteral("algorithm"));
    alg.segmentationMode = readString(file, "segmentation_mode", alg.segmentationMode);
    alg.workingSize = readInt(file, "working_size", alg.workingSize);
    alg.colorClusters = readInt(file, "color_clusters", alg.colorClusters);
    alg.colorSmoothingPx = readDouble(file, "color_smoothing_px", alg.colorSmoothingPx);
    alg.blurSigma = readDouble(file, "blur_sigma", alg.blurSigma);
    alg.autoLevels = readBool(file, "auto_levels", alg.autoLevels);
    alg.contrastClipPercent = readDouble(file, "contrast_clip_percent", alg.contrastClipPercent);
    alg.gamma = readDouble(file, "gamma", alg.gamma);
    alg.shadeLevels = readInt(file, "shade_levels", alg.shadeLevels);
    alg.minRegionPercent = readDouble(file, "min_region_percent", alg.minRegionPercent);
    alg.boundaryTolerancePx = readDouble(file, "boundary_tolerance_px", alg.boundaryTolerancePx);
    alg.antialiasPx = readDouble(file, "antialias_px", alg.antialiasPx);
    file.endGroup();

    auto &out = settings.output;
    file.beginGroup(QStringLiteral("output"));
    out.paper = readString(file, "paper", out.paper);
    out.orientation = readString(file, "orientation", out.orientation);
    out.lineWidthMm = readDouble(file, "line_width_mm", out.lineWidthMm);
    out.includeReference = readBool(file, "include_reference", out.includeReference);
    out.openAfterGenerate = readBool(file, "open_after_generate", out.openAfterGenerate);
    file.endGroup();

    auto &ui = settings.ui;
    file.beginGroup(QStringLiteral("ui"));
    ui.lastInputDir = readString(file, "last_input_dir", ui.lastInputDir);
    ui.lastOutputDir = readString(file, "last_output_dir", ui.lastOutputDir);
    ui.previewMode = readString(file, "preview_mode", ui.previewMode);
    ui.previewFidelity = readString(file, "preview_fidelity", ui.previewFidelity);
    ui.windowGeometry = file.value(QStringLiteral("window_geometry")).toByteArray();
    file.endGroup();

    validate(settings.algorithm);
    validate(settings.output);
    if (ui.previewMode != QLatin1String("source") && ui.previewMode != QLatin1String("worksheet")
        && ui.previewMode != QLatin1String("reference")) {
        ui.previewMode = QStringLiteral("reference");
    }
    if (ui.previewFidelity != QLatin1String("draft") && ui.previewFidelity != QLatin1String("default"))
        ui.previewFidelity = QStringLiteral("default");

    if (file.status() != QSettings::NoError) {
        if (error)
            *error = QStringLiteral("The settings file could not be parsed completely: %1").arg(path);
        return false;
    }
    return true;
}

bool saveAppSettings(const QString &path, const AppSettings &settings, QString *error)
{
    const QString directory = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(directory)) {
        if (error)
            *error = QStringLiteral("Could not create the settings directory: %1").arg(directory);
        return false;
    }

    AppSettings copy = settings;
    validate(copy.algorithm);
    validate(copy.output);
    if (copy.ui.previewMode != QLatin1String("source") && copy.ui.previewMode != QLatin1String("worksheet")
        && copy.ui.previewMode != QLatin1String("reference")) {
        copy.ui.previewMode = QStringLiteral("reference");
    }
    if (copy.ui.previewFidelity != QLatin1String("draft") && copy.ui.previewFidelity != QLatin1String("default"))
        copy.ui.previewFidelity = QStringLiteral("default");

    QSettings file(path, QSettings::IniFormat);
    file.beginGroup(QStringLiteral("meta"));
    file.setValue(QStringLiteral("schema"), 2);
    file.endGroup();

    file.beginGroup(QStringLiteral("algorithm"));
    file.setValue(QStringLiteral("segmentation_mode"), copy.algorithm.segmentationMode);
    file.setValue(QStringLiteral("working_size"), copy.algorithm.workingSize);
    file.setValue(QStringLiteral("color_clusters"), copy.algorithm.colorClusters);
    file.setValue(QStringLiteral("color_smoothing_px"), copy.algorithm.colorSmoothingPx);
    file.setValue(QStringLiteral("blur_sigma"), copy.algorithm.blurSigma);
    file.setValue(QStringLiteral("auto_levels"), copy.algorithm.autoLevels);
    file.setValue(QStringLiteral("contrast_clip_percent"), copy.algorithm.contrastClipPercent);
    file.setValue(QStringLiteral("gamma"), copy.algorithm.gamma);
    file.setValue(QStringLiteral("shade_levels"), copy.algorithm.shadeLevels);
    file.setValue(QStringLiteral("min_region_percent"), copy.algorithm.minRegionPercent);
    file.setValue(QStringLiteral("boundary_tolerance_px"), copy.algorithm.boundaryTolerancePx);
    file.setValue(QStringLiteral("antialias_px"), copy.algorithm.antialiasPx);
    file.endGroup();

    file.beginGroup(QStringLiteral("output"));
    file.setValue(QStringLiteral("paper"), copy.output.paper);
    file.setValue(QStringLiteral("orientation"), copy.output.orientation);
    file.setValue(QStringLiteral("line_width_mm"), copy.output.lineWidthMm);
    file.setValue(QStringLiteral("include_reference"), copy.output.includeReference);
    file.setValue(QStringLiteral("open_after_generate"), copy.output.openAfterGenerate);
    file.endGroup();

    file.beginGroup(QStringLiteral("ui"));
    file.setValue(QStringLiteral("last_input_dir"), copy.ui.lastInputDir);
    file.setValue(QStringLiteral("last_output_dir"), copy.ui.lastOutputDir);
    file.setValue(QStringLiteral("preview_mode"), copy.ui.previewMode);
    file.setValue(QStringLiteral("preview_fidelity"), copy.ui.previewFidelity);
    file.setValue(QStringLiteral("window_geometry"), copy.ui.windowGeometry);
    file.endGroup();

    file.sync();
    if (file.status() != QSettings::NoError) {
        if (error)
            *error = QStringLiteral("Could not write settings file: %1").arg(path);
        return false;
    }
    return true;
}

} // namespace pencil
