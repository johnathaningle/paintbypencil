#include "app/MainWindow.h"

#include "app/PreviewPane.h"
#include "core/ImageLoader.h"
#include "core/Validation.h"
#include "ui_MainWindow.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QImageReader>
#include <QLabel>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSaveFile>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <memory>

//Chore: I really don't like where these methods are placed?
// Do we need them or can we get rid of them entirely somehow? Can these be consolidated somewhere else?
namespace pencil {
namespace {

QString imageFileFilter()
{
    QStringList patterns;
    const QList<QByteArray> formats = QImageReader::supportedImageFormats();
    for (const QByteArray &format : formats)
        patterns.append(QStringLiteral("*.") + QString::fromLatin1(format).toLower());
    patterns.removeDuplicates();
    patterns.sort();
    return QObject::tr("Image files (%1);;All files (*)").arg(patterns.join(QLatin1Char(' ')));
}

QString settingsDetails(const AlgorithmSettings &alg, const OutputSettings &out)
{
    const QString clip = alg.autoLevels
                             ? QObject::tr("auto levels %1%").arg(alg.contrastClipPercent, 0, 'f', 1)
                             : QObject::tr("no auto levels");
    const QString paper = out.paper == QLatin1String("letter") ? QStringLiteral("Letter") : QStringLiteral("A4");
    const bool colorMode = alg.segmentationMode != QLatin1String("tone");
    QString shape = colorMode ? QObject::tr("color shapes, %1 clusters, edge smoothing %2 px")
                                    .arg(alg.colorClusters)
                                    .arg(alg.colorSmoothingPx, 0, 'f', 1)
                              : QObject::tr("tone bands, blur %1 px").arg(alg.blurSigma, 0, 'f', 1);
    return QObject::tr("%1 px detail \u00b7 %2 \u00b7 %3 shades \u00b7 gamma %4 \u00b7 %5 \u00b7 "
                       "min region %6% \u00b7 boundary %7 px \u00b7 antialias %8 px \u00b7 %9 %10")
        .arg(alg.workingSize)
        .arg(shape)
        .arg(alg.shadeLevels)
        .arg(alg.gamma, 0, 'f', 2)
        .arg(clip)
        .arg(alg.minRegionPercent, 0, 'f', 2)
        .arg(alg.boundaryTolerancePx, 0, 'f', 1)
        .arg(alg.antialiasPx, 0, 'f', 1)
        .arg(paper, out.orientation);
}

QString localFilePathFromMime(const QMimeData *mime)
{
    if (!mime || !mime->hasUrls())
        return {};
    for (const QUrl &url : mime->urls()) {
        if (url.isLocalFile() && !url.toLocalFile().isEmpty())
            return url.toLocalFile();
    }
    return {};
}

constexpr int kPreviewLimit = 1400;

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setAcceptDrops(true); // dropping anywhere on the window loads a source image

    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(350);
    connect(m_saveTimer, &QTimer::timeout, this, &MainWindow::saveSettingsNow);

    QString loadError;
    const bool loaded = loadAppSettings(defaultSettingsPath(), m_settings, &loadError);

    buildUi();
    buildMenus();
    applyStyles();

    m_previewController = new PreviewController(this);
    // The fidelity combo explicitly chooses Draft (<=900 px) or Default Fidelity (working
    // size), so run a single preview pass instead of flashing an automatic draft first.
    m_previewController->setDraftPreviewEnabled(false);
    connect(m_previewController, &PreviewController::previewCleared, this,
            [this]() { m_previewPane->clearSheetScene(); });
    connect(m_previewController, &PreviewController::previewUpdated, this,
            [this](std::shared_ptr<const SheetScene> scene, bool refined) {
                m_previewPane->setSheetScene(std::move(scene), refined);
            });
    connect(m_previewController, &PreviewController::previewFailed, this, [this](const QString &message) {
        m_previewPane->setPreviewError(message);
        statusBar()->showMessage(tr("Live preview failed: %1").arg(message), 8000);
    });
    connect(m_previewController, &PreviewController::previewBusyChanged, this,
            [this](bool busy) { m_previewPane->setPreviewBusy(busy); });
    connect(m_previewController, &PreviewController::exportFinished, this, &MainWindow::onExportFinished);

    m_previewPane->setViewMode(previewModeFromName(m_settings.ui.previewMode));
    connect(m_previewPane, &PreviewPane::fileDropped, this, [this](const QString &path) {
        if (!m_busy)
            loadImageFile(path);
    });
    connect(m_previewPane, &PreviewPane::viewModeChanged, this, [this](PreviewMode mode) {
        const QString name = previewModeName(mode);
        if (m_settings.ui.previewMode == name)
            return;
        m_settings.ui.previewMode = name;
        scheduleSave();
    });
    connect(m_previewPane, &PreviewPane::focusChanged, this, [this](const QRectF &rect) {
        m_settings.algorithm.focusX = rect.left();
        m_settings.algorithm.focusY = rect.top();
        m_settings.algorithm.focusWidth = rect.width();
        m_settings.algorithm.focusHeight = rect.height();
        validate(m_settings.algorithm);
        m_previewController->setSettings(effectiveAlgorithm(), m_settings.output);
        statusBar()->showMessage(tr("Focus area set. Details inside it keep finer regions and thinner shapes."), 6000);
    });
    connect(m_previewPane, &PreviewPane::focusCleared, this, [this]() {
        m_settings.algorithm.focusX = 0.0;
        m_settings.algorithm.focusY = 0.0;
        m_settings.algorithm.focusWidth = 0.0;
        m_settings.algorithm.focusHeight = 0.0;
        m_previewController->setSettings(effectiveAlgorithm(), m_settings.output);
        statusBar()->showMessage(tr("Focus area cleared."), 4000);
    });

    applySettingsToControls();
    connectControls();
    m_previewController->setSettings(effectiveAlgorithm(), m_settings.output);

    if (!m_settings.ui.windowGeometry.isEmpty())
        restoreGeometry(m_settings.ui.windowGeometry);

    updateWindowTitle();
    updateActionStates();

    if (!loaded && !loadError.isEmpty())
        statusBar()->showMessage(loadError, 10000);
    else
        statusBar()->showMessage(tr("Drop an image onto the canvas or choose File \u2192 Open image\u2026"));
}

MainWindow::~MainWindow() = default;

bool MainWindow::openImage(const QString &path)
{
    if (m_busy)
        return false;
    return loadImageFile(path);
}

void MainWindow::buildUi()
{
    Ui::MainWindow ui;
    ui.setupUi(this);
    ui.centralLayout->setStretch(1, 1);
    ui.secondaryButtonsLayout->setStretch(0, 1);
    ui.secondaryButtonsLayout->setStretch(1, 1);

    m_sidePanel = ui.sidePanel;
    m_generateButton = ui.primaryButton;
    m_openButton = ui.openButton;
    m_restoreButton = ui.restoreButton;
    m_previewPane = ui.previewPane;

    m_openAction = ui.actionOpenImage;
    m_generateAction = ui.actionGenerateHtml;
    m_quitAction = ui.actionQuit;
    m_aboutAction = ui.actionAbout;

    m_segmentationMode = ui.segmentationMode;
    m_fidelity = ui.fidelityCombo;
    m_workingSizeLabel = ui.labelWorkingSize;
    m_workingSize = ui.workingSize;
    m_colorClusters = ui.colorClusters;
    m_colorSmoothing = ui.colorSmoothing;
    m_colorClustersLabel = ui.colorClustersLabel;
    m_colorSmoothingLabel = ui.colorSmoothingLabel;
    m_blurLabel = ui.blurLabel;
    m_blurSigma = ui.blurSigma;
    m_autoLevels = ui.autoLevels;
    m_contrastClip = ui.contrastClip;
    m_gamma = ui.gamma;
    m_shadeLevels = ui.shadeLevels;
    m_minRegion = ui.minRegion;
    m_boundaryTolerance = ui.boundaryTolerance;
    m_antialias = ui.antialias;
    m_paper = ui.paper;
    m_orientation = ui.orientation;
    m_lineWidth = ui.lineWidth;
    m_includeReference = ui.includeReference;
    m_openAfterGenerate = ui.openAfterGenerate;

    // uic does not emit userData values from Designer item properties, so attach the INI
    // values to the items populated in the .ui file.
    m_segmentationMode->setItemData(0, QStringLiteral("color"));
    m_segmentationMode->setItemData(1, QStringLiteral("tone"));
    m_fidelity->setItemData(0, QStringLiteral("draft"));
    m_fidelity->setItemData(1, QStringLiteral("default"));
    m_paper->setItemData(0, QStringLiteral("a4"));
    m_paper->setItemData(1, QStringLiteral("letter"));
    m_orientation->setItemData(0, QStringLiteral("auto"));
    m_orientation->setItemData(1, QStringLiteral("portrait"));
    m_orientation->setItemData(2, QStringLiteral("landscape"));

    ui.settingsPath->setText(tr("Settings file:\n%1").arg(QDir::toNativeSeparators(defaultSettingsPath())));
    m_previewPane->setToolTip(tr("Live preview. Drop an image file here or elsewhere on the window to load it."));
    statusBar()->setSizeGripEnabled(true);
}

void MainWindow::buildMenus()
{
    connect(m_openAction, &QAction::triggered, this, &MainWindow::openImageDialog);
    connect(m_generateAction, &QAction::triggered, this, &MainWindow::requestGenerate);
    connect(m_quitAction, &QAction::triggered, this, &QWidget::close);
    connect(m_aboutAction, &QAction::triggered, this, &MainWindow::showAbout);
}

void MainWindow::applyStyles()
{
    //Chore: Can we somehow embed this or reference it in a separate css file?
    setStyleSheet(QStringLiteral(R"(
        QMainWindow { background: #eeeeea; }
        QFrame#sidePanel { background: #fbfbf9; border: 1px solid #d7d9d5; border-radius: 12px; }
        QLabel#brandTitle { font-size: 18pt; font-weight: 650; color: #232725; }
        QLabel#brandSubtitle { color: #626864; line-height: 1.3; }
        QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; border: none; }
        QTabWidget::pane { border: none; background: transparent; }
        QTabWidget > QWidget > QWidget { background: transparent; }
        QTabBar::tab { background: transparent; color: #4e5651; padding: 6px 12px; border: none;
                        border-bottom: 2px solid transparent; }
        QTabBar::tab:selected { color: #2f6f5e; border-bottom: 2px solid #2f6f5e; font-weight: 600; }
        QTabBar::tab:hover { color: #232725; }
        QGroupBox { font-weight: 600; color: #2b302e; border: 1px solid #d7d9d5; border-radius: 8px;
                    margin-top: 9px; padding-top: 4px; background: #ffffff; }
        QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 4px; color: #2f6f5e; }
        QGroupBox QLabel, QGroupBox QCheckBox { font-weight: 400; color: #303532; }
        QSpinBox, QDoubleSpinBox, QComboBox { padding: 3px 5px; min-height: 22px; }
        QPushButton { padding: 6px 10px; }
        QPushButton#primaryButton { background: #2f6f5e; color: #ffffff; border: none; border-radius: 7px;
                                   font-weight: 650; font-size: 10.5pt; padding: 9px 14px; }
        QPushButton#primaryButton:hover { background: #285f50; }
        QPushButton#primaryButton:pressed { background: #204d41; }
        QPushButton#primaryButton:disabled { background: #adb9b4; color: #f2f5f4; }
        QLabel#settingsPath { color: #787d7a; font-size: 8pt; }
        QFrame#previewToolbar { background: #fbfbf9; border: 1px solid #d7d9d5; border-radius: 9px; }
        QPushButton#modeButton { background: transparent; color: #4e5651; border: none; border-radius: 6px;
                                 padding: 6px 14px; min-height: 22px; font-weight: 600; }
        QPushButton#modeButton:hover { background: #e6ebe7; }
        QPushButton#modeButton:checked { background: #2f6f5e; color: #ffffff; }
        QPushButton#modeButton:checked:hover { background: #285f50; }
        QPushButton#modeButton:disabled { color: #a8aeaa; }
        QPushButton#toolButton { background: transparent; color: #4e5651; border: 1px solid #cfd4d0;
                                 border-radius: 6px; padding: 5px 10px; min-height: 22px; }
        QPushButton#toolButton:hover { background: #eef1ee; }
        QPushButton#toolButton:disabled { color: #a8aeaa; border-color: #e1e4e1; }
        QLabel#previewStatus { color: #69706b; font-size: 9pt; padding-right: 4px; }
        QStatusBar { background: #eeeeea; color: #3d423f; }
    )"));
}

AlgorithmSettings MainWindow::effectiveAlgorithm() const
{
    return applyPreviewFidelity(m_settings.algorithm,
                                previewFidelityFromName(m_settings.ui.previewFidelity));
}

void MainWindow::updateFidelityUi()
{
    const bool draft = previewFidelityFromName(m_settings.ui.previewFidelity) == PreviewFidelity::Draft;
    if (m_workingSize) {
        m_workingSize->setEnabled(!draft);
        if (m_workingSizeLabel)
            m_workingSizeLabel->setEnabled(!draft);
    }
}

void MainWindow::applySettingsToControls()
{
    m_applyingControls = true;

    const int modeIndex = m_segmentationMode->findData(m_settings.algorithm.segmentationMode);
    m_segmentationMode->setCurrentIndex(modeIndex >= 0 ? modeIndex : 0);
    const int fidelityIndex = m_fidelity->findData(m_settings.ui.previewFidelity);
    m_fidelity->setCurrentIndex(fidelityIndex >= 0 ? fidelityIndex : 1);
    updateFidelityUi();
    m_workingSize->setValue(m_settings.algorithm.workingSize);
    m_colorClusters->setValue(m_settings.algorithm.colorClusters);
    m_colorSmoothing->setValue(m_settings.algorithm.colorSmoothingPx);
    m_blurSigma->setValue(m_settings.algorithm.blurSigma);
    applyModeUi();
    m_autoLevels->setChecked(m_settings.algorithm.autoLevels);
    m_contrastClip->setValue(m_settings.algorithm.contrastClipPercent);
    m_gamma->setValue(m_settings.algorithm.gamma);
    m_shadeLevels->setValue(m_settings.algorithm.shadeLevels);
    m_minRegion->setValue(m_settings.algorithm.minRegionPercent);
    m_boundaryTolerance->setValue(m_settings.algorithm.boundaryTolerancePx);
    m_antialias->setValue(m_settings.algorithm.antialiasPx);
    m_contrastClip->setEnabled(m_settings.algorithm.autoLevels);

    const int paperIndex = m_paper->findData(m_settings.output.paper);
    m_paper->setCurrentIndex(paperIndex >= 0 ? paperIndex : 0);
    const int orientationIndex = m_orientation->findData(m_settings.output.orientation);
    m_orientation->setCurrentIndex(orientationIndex >= 0 ? orientationIndex : 0);
    m_lineWidth->setValue(m_settings.output.lineWidthMm);
    m_includeReference->setChecked(m_settings.output.includeReference);
    m_openAfterGenerate->setChecked(m_settings.output.openAfterGenerate);

    m_applyingControls = false;
}

void MainWindow::applyModeUi()
{
    const bool colorMode = m_segmentationMode->currentData().toString() == QLatin1String("color");
    m_colorClustersLabel->setVisible(colorMode);
    m_colorClusters->setVisible(colorMode);
    m_colorSmoothingLabel->setVisible(colorMode);
    m_colorSmoothing->setVisible(colorMode);
    m_blurLabel->setVisible(!colorMode);
    m_blurSigma->setVisible(!colorMode);
    if (m_previewPane)
        m_previewPane->setFocusEditingEnabled(colorMode && !m_sourceImage.isNull());
}

void MainWindow::connectControls()
{
    const auto onChanged = [this]() {
        if (m_applyingControls)
            return;
        syncSettingsFromControls();
        m_previewController->setSettings(effectiveAlgorithm(), m_settings.output);
        onUserSettingsChanged();
    };

    connect(m_segmentationMode, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this, onChanged](int) {
                applyModeUi();
                onChanged();
            });
    connect(m_fidelity, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_applyingControls)
            return;
        const PreviewFidelity fidelity = previewFidelityFromName(m_fidelity->currentData().toString());
        m_settings.ui.previewFidelity = previewFidelityName(fidelity);
        updateFidelityUi();
        m_previewController->setSettings(effectiveAlgorithm(), m_settings.output);
        scheduleSave();
        statusBar()->showMessage(
            fidelity == PreviewFidelity::Draft
                ? tr("Draft fidelity: preview and export are capped at 900 px.")
                : tr("Default Fidelity: using the selected working size."),
            5000);
    });
    connect(m_workingSize, qOverload<int>(&QSpinBox::valueChanged), this,
            [onChanged](int) { onChanged(); });
    connect(m_colorClusters, qOverload<int>(&QSpinBox::valueChanged), this,
            [onChanged](int) { onChanged(); });
    connect(m_colorSmoothing, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
            [onChanged](double) { onChanged(); });
    connect(m_blurSigma, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
            [onChanged](double) { onChanged(); });
    connect(m_autoLevels, &QCheckBox::toggled, this, [this, onChanged](bool checked) {
        m_contrastClip->setEnabled(checked);
        onChanged();
    });
    connect(m_contrastClip, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
            [onChanged](double) { onChanged(); });
    connect(m_gamma, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
            [onChanged](double) { onChanged(); });
    connect(m_shadeLevels, qOverload<int>(&QSpinBox::valueChanged), this,
            [onChanged](int) { onChanged(); });
    connect(m_minRegion, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
            [onChanged](double) { onChanged(); });
    connect(m_boundaryTolerance, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
            [onChanged](double) { onChanged(); });
    connect(m_antialias, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
            [onChanged](double) { onChanged(); });
    connect(m_paper, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [onChanged](int) { onChanged(); });
    connect(m_orientation, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [onChanged](int) { onChanged(); });
    connect(m_lineWidth, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
            [onChanged](double) { onChanged(); });
    connect(m_includeReference, &QCheckBox::toggled, this, [onChanged](bool) { onChanged(); });
    connect(m_openAfterGenerate, &QCheckBox::toggled, this, [onChanged](bool) { onChanged(); });

    connect(m_generateButton, &QPushButton::clicked, this, &MainWindow::requestGenerate);
    connect(m_openButton, &QPushButton::clicked, this, &MainWindow::openImageDialog);
    connect(m_restoreButton, &QPushButton::clicked, this, &MainWindow::restoreDefaults);
}

void MainWindow::syncSettingsFromControls()
{
    m_settings.algorithm.segmentationMode = m_segmentationMode->currentData().toString();
    m_settings.algorithm.workingSize = m_workingSize->value();
    m_settings.algorithm.colorClusters = m_colorClusters->value();
    m_settings.algorithm.colorSmoothingPx = m_colorSmoothing->value();
    m_settings.algorithm.blurSigma = m_blurSigma->value();
    m_settings.algorithm.autoLevels = m_autoLevels->isChecked();
    m_settings.algorithm.contrastClipPercent = m_contrastClip->value();
    m_settings.algorithm.gamma = m_gamma->value();
    m_settings.algorithm.shadeLevels = m_shadeLevels->value();
    m_settings.algorithm.minRegionPercent = m_minRegion->value();
    m_settings.algorithm.boundaryTolerancePx = m_boundaryTolerance->value();
    m_settings.algorithm.antialiasPx = m_antialias->value();

    m_settings.output.paper = m_paper->currentData().toString();
    m_settings.output.orientation = m_orientation->currentData().toString();
    m_settings.output.lineWidthMm = m_lineWidth->value();
    m_settings.output.includeReference = m_includeReference->isChecked();
    m_settings.output.openAfterGenerate = m_openAfterGenerate->isChecked();
    validate(m_settings.algorithm);
    validate(m_settings.output);
}

void MainWindow::onUserSettingsChanged()
{
    scheduleSave();
}

void MainWindow::scheduleSave()
{
    m_saveTimer->start();
}

void MainWindow::saveSettingsNow()
{
    if (m_saveTimer)
        m_saveTimer->stop();
    m_settings.ui.windowGeometry = saveGeometry();
    QString error;
    if (!saveAppSettings(defaultSettingsPath(), m_settings, &error)) {
        statusBar()->showMessage(error, 8000);
    }
}

void MainWindow::updateActionStates()
{
    const bool hasImage = !m_sourceImage.isNull();
    const bool canGenerate = hasImage && !m_busy;
    if (m_generateButton)
        m_generateButton->setEnabled(canGenerate);
    if (m_generateAction)
        m_generateAction->setEnabled(canGenerate);
    if (m_openAction)
        m_openAction->setEnabled(!m_busy);
}

void MainWindow::updateWindowTitle()
{
    if (m_sourcePath.isEmpty()) {
        setWindowTitle(tr("Paint by Pencil"));
    } else {
        setWindowTitle(tr("Paint by Pencil \u2014 %1").arg(QFileInfo(m_sourcePath).fileName()));
    }
}

void MainWindow::setBusy(bool busy)
{
    m_busy = busy;
    if (m_sidePanel)
        m_sidePanel->setEnabled(!busy);
    if (m_previewPane)
        m_previewPane->setEnabled(!busy);
    if (m_quitAction)
        m_quitAction->setEnabled(true);
    updateActionStates();
    if (busy) {
        QApplication::setOverrideCursor(Qt::BusyCursor);
    } else if (QApplication::overrideCursor()) {
        QApplication::restoreOverrideCursor();
    }
}

void MainWindow::openImageDialog()
{
    if (m_busy)
        return;
    QString directory = m_settings.ui.lastInputDir;
    if (directory.isEmpty() || !QDir(directory).exists())
        directory = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (directory.isEmpty() || !QDir(directory).exists())
        directory = QDir::homePath();
    const QString path = QFileDialog::getOpenFileName(this, tr("Open image"), directory, imageFileFilter());
    if (!path.isEmpty())
        loadImageFile(path);
}

bool MainWindow::loadImageFile(const QString &path)
{
    const QFileInfo info(path);
    // Decoding at up to the maximum working size avoids keeping huge full-resolution
    // buffers in memory and prevents Qt's allocation limit from rejecting large photos.
    LoadedImage loaded = loadImageBounded(info.absoluteFilePath(), kMaxWorkingSize);
    if (loaded.image.isNull()) {
        const QString detail = loaded.error.isEmpty() ? tr("Unsupported or unreadable image file.")
                                                      : loaded.error;
        QMessageBox::warning(this, tr("Cannot open image"),
                             tr("\"%1\" could not be loaded as an image.\n\n%2").arg(info.fileName(), detail));
        statusBar()->showMessage(tr("Could not load %1").arg(info.fileName()), 6000);
        return false;
    }
    const QImage &image = loaded.image;
    const QSize reportedSize = loaded.originalSize.isValid() ? loaded.originalSize : image.size();

    m_sourceImage = image;
    m_sourcePath = info.absoluteFilePath();

    // The focus rectangle is image-specific, so a newly loaded image starts without one.
    m_settings.algorithm.focusX = 0.0;
    m_settings.algorithm.focusY = 0.0;
    m_settings.algorithm.focusWidth = 0.0;
    m_settings.algorithm.focusHeight = 0.0;

    QImage preview = image;
    const int longest = std::max(preview.width(), preview.height());
    if (longest > kPreviewLimit) {
        const double factor = static_cast<double>(kPreviewLimit) / static_cast<double>(longest);
        preview = preview.scaled(std::max(1, static_cast<int>(preview.width() * factor)),
                                 std::max(1, static_cast<int>(preview.height() * factor)),
                                 Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    m_previewPane->setSourceImage(preview, info.fileName());
    applyModeUi(); // enables the focus tool for Color shapes now that an image is loaded
    m_previewController->setSettings(effectiveAlgorithm(), m_settings.output);
    m_previewController->setSource(image);

    m_settings.ui.lastInputDir = info.absolutePath();
    scheduleSave();
    updateWindowTitle();
    updateActionStates();

    statusBar()->showMessage(tr("Loaded %1 (%2 \u00d7 %3). The preview updates as you adjust settings.")
                                 .arg(info.fileName())
                                 .arg(reportedSize.width())
                                 .arg(reportedSize.height()),
                             8000);
    return true;
}

QString MainWindow::defaultOutputPath() const
{
    const auto usableDirectory = [](const QString &candidate) {
        const QFileInfo info(candidate);
        return !candidate.isEmpty() && info.isDir() && info.isWritable();
    };

    QString directory = m_settings.ui.lastOutputDir;
    if (!usableDirectory(directory)) {
        const QString sourceDirectory = QFileInfo(m_sourcePath).absolutePath();
        if (usableDirectory(sourceDirectory)) {
            directory = sourceDirectory;
        } else {
            directory = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
            if (!usableDirectory(directory))
                directory = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
            if (!usableDirectory(directory))
                directory = QDir::homePath();
        }
    }
    QString base = QFileInfo(m_sourcePath).completeBaseName();
    if (base.isEmpty())
        base = QStringLiteral("worksheet");
    return QDir(directory).filePath(base + QStringLiteral("-paint-by-pencil.html"));
}

void MainWindow::requestGenerate()
{
    if (m_busy || m_sourceImage.isNull())
        return;

    QString path = QFileDialog::getSaveFileName(this, tr("Save HTML worksheet"), defaultOutputPath(),
                                                tr("HTML document (*.html);;All files (*)"));
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty())
        path += QStringLiteral(".html");

    m_pendingOutputPath = QFileInfo(path).absoluteFilePath();
    m_settings.ui.lastOutputDir = QFileInfo(path).absolutePath();
    scheduleSave();

    const QString title = QFileInfo(m_sourcePath).fileName();
    const AlgorithmSettings activeAlgorithm = effectiveAlgorithm();
    const QString details = settingsDetails(activeAlgorithm, m_settings.output);

    setBusy(true);
    statusBar()->showMessage(tr("Generating worksheet\u2026"));
    m_previewController->setSettings(effectiveAlgorithm(), m_settings.output);
    if (!m_previewController->requestExport(title, details)) {
        m_pendingOutputPath.clear();
        setBusy(false);
        statusBar()->showMessage(tr("Export could not be started"), 8000);
        QMessageBox::warning(this, tr("Could not generate worksheet"),
                             tr("The export could not be started because no source image is ready."));
    }
}

void MainWindow::onExportFinished(const GenerationResult &result)
{
    const QString outputPath = m_pendingOutputPath;
    m_pendingOutputPath.clear();

    setBusy(false);

    if (!result.error.isEmpty()) {
        statusBar()->showMessage(tr("Generation failed"), 8000);
        QMessageBox::warning(this, tr("Could not generate worksheet"), result.error);
        return;
    }

    QSaveFile file(outputPath);
    if (!file.open(QIODevice::WriteOnly)) {
        const QString message = tr("Could not open the output file for writing:\n%1\n\n%2")
                                    .arg(QDir::toNativeSeparators(outputPath), file.errorString());
        statusBar()->showMessage(tr("Could not save %1").arg(QFileInfo(outputPath).fileName()), 8000);
        QMessageBox::warning(this, tr("Could not save worksheet"), message);
        return;
    }
    const qint64 written = file.write(result.html);
    if (written != static_cast<qint64>(result.html.size()) || !file.commit()) {
        const QString message = tr("Could not finish writing the output file:\n%1\n\n%2")
                                    .arg(QDir::toNativeSeparators(outputPath), file.errorString());
        statusBar()->showMessage(tr("Could not save %1").arg(QFileInfo(outputPath).fileName()), 8000);
        QMessageBox::warning(this, tr("Could not save worksheet"), message);
        return;
    }

    QString note = tr("Saved %1 \u2014 %2 regions, %3 numbered")
                       .arg(QDir::toNativeSeparators(outputPath))
                       .arg(result.stats.regionCount)
                       .arg(result.stats.labeledRegions);
    if (result.stats.omittedLabels > 0)
        note += tr(", %1 too small to number").arg(result.stats.omittedLabels);

    if (m_settings.output.openAfterGenerate) {
        const bool opened = QDesktopServices::openUrl(QUrl::fromLocalFile(outputPath));
        if (opened)
            note += tr(" \u2014 opening in browser");
        else
            note += tr(" \u2014 could not launch a browser");
    }
    statusBar()->showMessage(note, 15000);
}

void MainWindow::restoreDefaults()
{
    if (m_busy)
        return;
    m_settings.algorithm = AlgorithmSettings{};
    m_settings.output = OutputSettings{};
    m_settings.ui.previewFidelity = QStringLiteral("default");
    m_previewPane->setFocusEditingEnabled(false);
    m_previewPane->setFocusRect(QRectF());
    applySettingsToControls();
    m_previewController->setSettings(effectiveAlgorithm(), m_settings.output);
    scheduleSave();
    statusBar()->showMessage(tr("Segmentation and output settings restored to defaults."), 6000);
}

void MainWindow::showAbout()
{
    QMessageBox::about(
        this, tr("About Paint by Pencil"),
        tr("<h3>Paint by Pencil</h3>"
           "<p>Turn an image into a numbered, printable worksheet and shade each region with pencil.</p>"
           "<p>Regions come from greyscale tone bands, are merged by area, and are drawn as shared vector "
           "boundaries. The worksheet and tone reference are previewed live as settings change; the exported "
           "HTML is self-contained with print styling for A4 or Letter paper.</p>"
           "<p>Built with Qt %1 and C++23.</p>")
            .arg(QString::fromLatin1(qVersion())));
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_saveTimer)
        m_saveTimer->stop();
    if (m_previewController)
        m_previewController->stopAndWait();
    saveSettingsNow();
    event->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (!m_busy && !localFilePathFromMime(event->mimeData()).isEmpty())
        event->acceptProposedAction();
    else
        event->ignore();
}

void MainWindow::dragMoveEvent(QDragMoveEvent *event)
{
    if (!m_busy && !localFilePathFromMime(event->mimeData()).isEmpty())
        event->acceptProposedAction();
    else
        event->ignore();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    const QString path = localFilePathFromMime(event->mimeData());
    if (m_busy || path.isEmpty()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    loadImageFile(path);
}

} // namespace pencil
