#pragma once

#include "core/Types.h"

#include <QByteArray>
#include <QString>

namespace pencil {

struct UiSettings {
    QString lastInputDir;
    QString lastOutputDir;
    QString previewMode = QStringLiteral("reference");  // "source" | "worksheet" | "reference"
    QString previewFidelity = QStringLiteral("default"); // "draft" | "default"
    QByteArray windowGeometry;
};

struct AppSettings {
    AlgorithmSettings algorithm;
    OutputSettings output;
    UiSettings ui;
};

QString defaultSettingsPath();

// Loads known keys from an INI file. Missing keys and malformed values fall back to defaults,
// and all values are clamped into range. Unknown keys are left untouched on save.
bool loadAppSettings(const QString &path, AppSettings &settings, QString *error = nullptr);

bool saveAppSettings(const QString &path, const AppSettings &settings, QString *error = nullptr);

} // namespace pencil
