#include "app/MainWindow.h"

#include "app/PreviewPane.h"
#include "core/Validation.h"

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
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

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
                       "min region %6% \u00b7 boundary %7 px \u00b7 %8 %9")
        .arg(alg.workingSize)
        .arg(shape)
        .arg(alg.shadeLevels)
        .arg(alg.gamma, 0, 'f', 2)
        .arg(clip)
        .arg(alg.minRegionPercent, 0, 'f', 2)
        .arg(alg.boundaryTolerancePx, 0, 'f', 1)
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
    setWindowTitle(tr("Paint by Pencil"));
    resize(1180, 780);
    setMinimumSize(960, 640);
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
        m_previewController->setSettings(m_settings.algorithm, m_settings.output);
        statusBar()->showMessage(tr("Focus area set. Details inside it keep finer regions and thinner shapes."), 6000);
    });
    connect(m_previewPane, &PreviewPane::focusCleared, this, [this]() {
        m_settings.algorithm.focusX = 0.0;
        m_settings.algorithm.focusY = 0.0;
        m_settings.algorithm.focusWidth = 0.0;
        m_settings.algorithm.focusHeight = 0.0;
        m_previewController->setSettings(m_settings.algorithm, m_settings.output);
        statusBar()->showMessage(tr("Focus area cleared."), 4000);
    });

    applySettingsToControls();
    connectControls();
    m_previewController->setSettings(m_settings.algorithm, m_settings.output);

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

QWidget *MainWindow::buildSettingsPanel()
{
    m_sidePanel = new QFrame(this);
    m_sidePanel->setObjectName(QStringLiteral("sidePanel"));
    m_sidePanel->setFixedWidth(374);

    auto *sideLayout = new QVBoxLayout(m_sidePanel);
    sideLayout->setContentsMargins(16, 16, 16, 14);
    sideLayout->setSpacing(10);

    auto *brandTitle = new QLabel(tr("Paint by Pencil"), m_sidePanel);
    brandTitle->setObjectName(QStringLiteral("brandTitle"));
    sideLayout->addWidget(brandTitle);

    auto *brandSubtitle = new QLabel(
        tr("Turn a photo into a numbered worksheet and shade each region with pencil."), m_sidePanel);
    brandSubtitle->setObjectName(QStringLiteral("brandSubtitle"));
    brandSubtitle->setWordWrap(true);
    sideLayout->addWidget(brandSubtitle);

    auto *scroll = new QScrollArea(m_sidePanel);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

    auto *content = new QWidget(scroll);
    content->setObjectName(QStringLiteral("settingsContent"));
    auto *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(0, 4, 4, 4);
    contentLayout->setSpacing(10);

    const auto makeForm = [&](const QString &title) {
        auto *group = new QGroupBox(title, content);
        auto *form = new QFormLayout(group);
        form->setContentsMargins(10, 12, 10, 10);
        form->setHorizontalSpacing(10);
        form->setVerticalSpacing(8);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        contentLayout->addWidget(group);
        return form;
    };

    // Segmentation.
    QFormLayout *segForm = makeForm(tr("Segmentation"));

    m_segmentationMode = new QComboBox(content);
    m_segmentationMode->addItem(tr("Color shapes (recommended)"), QStringLiteral("color"));
    m_segmentationMode->addItem(tr("Tone bands (legacy)"), QStringLiteral("tone"));
    m_segmentationMode->setToolTip(tr("Color shapes segments by color and lightness together, then assigns pencil "
                                      "shades from region lightness. Tone bands uses the original lightness-only "
                                      "banding."));
    segForm->addRow(tr("Mode"), m_segmentationMode);

    m_workingSize = new QSpinBox(content);
    m_workingSize->setRange(kMinWorkingSize, kMaxWorkingSize);
    m_workingSize->setSingleStep(100);
    m_workingSize->setSuffix(tr(" px"));
    m_workingSize->setToolTip(tr("Longest side of the image used for segmentation. Higher values preserve finer "
                                 "detail and take longer to process."));
    segForm->addRow(tr("Working size"), m_workingSize);

    m_colorClustersLabel = new QLabel(tr("Color detail"), content);
    m_colorClusters = new QSpinBox(content);
    m_colorClusters->setRange(kMinColorClusters, kMaxColorClusters);
    m_colorClusters->setToolTip(tr("Number of color groups used to find shape boundaries. Higher values preserve "
                                   "more colors and small details but create more regions to shade. A detected "
                                   "detailed skin or face area also gets its own local color groups."));
    segForm->addRow(m_colorClustersLabel, m_colorClusters);

    m_colorSmoothingLabel = new QLabel(tr("Edge smoothing"), content);
    m_colorSmoothing = new QDoubleSpinBox(content);
    m_colorSmoothing->setRange(kMinColorSmoothingPx, kMaxColorSmoothingPx);
    m_colorSmoothing->setSingleStep(0.5);
    m_colorSmoothing->setDecimals(1);
    m_colorSmoothing->setSuffix(tr(" px"));
    m_colorSmoothing->setToolTip(tr("Edge-preserving smoothness for color shapes. Reduces grain and tiny fragments "
                                    "while keeping color boundaries; 0 disables it."));
    segForm->addRow(m_colorSmoothingLabel, m_colorSmoothing);

    m_blurLabel = new QLabel(tr("Pre-blur"), content);
    m_blurSigma = new QDoubleSpinBox(content);
    m_blurSigma->setRange(kMinBlurSigma, kMaxBlurSigma);
    m_blurSigma->setSingleStep(0.1);
    m_blurSigma->setDecimals(1);
    m_blurSigma->setSuffix(tr(" px"));
    m_blurSigma->setToolTip(tr("Gaussian blur before tone separation in Tone bands mode. Reduces grain and tiny "
                               "regions; 0 disables it."));
    segForm->addRow(m_blurLabel, m_blurSigma);

    // Shade and tone.
    QFormLayout *toneForm = makeForm(tr("Shade and tone"));

    m_autoLevels = new QCheckBox(tr("Stretch tones automatically"), content);
    m_autoLevels->setToolTip(tr("Stretch the darkest and lightest useful tones to full black and white before "
                                "assigning shade levels."));
    toneForm->addRow(m_autoLevels);

    m_contrastClip = new QDoubleSpinBox(content);
    m_contrastClip->setRange(kMinContrastClipPercent, kMaxContrastClipPercent);
    m_contrastClip->setSingleStep(0.1);
    m_contrastClip->setDecimals(1);
    m_contrastClip->setSuffix(tr(" %"));
    m_contrastClip->setToolTip(tr("Percentage of darkest and lightest tones ignored at each end when stretching "
                                  "contrast."));
    toneForm->addRow(tr("Contrast clip"), m_contrastClip);

    m_gamma = new QDoubleSpinBox(content);
    m_gamma->setRange(kMinGamma, kMaxGamma);
    m_gamma->setSingleStep(0.05);
    m_gamma->setDecimals(2);
    m_gamma->setToolTip(tr("Midtone adjustment. Values above 1 lighten midtones; values below 1 darken them."));
    toneForm->addRow(tr("Gamma"), m_gamma);

    m_shadeLevels = new QSpinBox(content);
    m_shadeLevels->setRange(kMinShadeLevels, kMaxShadeLevels);
    m_shadeLevels->setToolTip(tr("Number of pencil shades, labelled 1 to N. Level 1 is bare paper; each other level "
                                 "maps to a suggested pencil grade. In Color shapes mode, changing this only "
                                 "reassigns tones and does not redraw segment boundaries."));
    toneForm->addRow(tr("Shade levels"), m_shadeLevels);

    // Segments.
    QFormLayout *segmentForm = makeForm(tr("Segments"));

    m_minRegion = new QDoubleSpinBox(content);
    m_minRegion->setRange(kMinRegionPercent, kMaxRegionPercent);
    m_minRegion->setSingleStep(0.01);
    m_minRegion->setDecimals(2);
    m_minRegion->setSuffix(tr(" %"));
    m_minRegion->setToolTip(tr("Regions smaller than this share of the page are merged into the adjacent region with "
                               "the closest mean tone (Tone bands) or closest mean color (Color shapes). Larger "
                               "values give simpler sheets with more legible numbers."));
    segmentForm->addRow(tr("Min region area"), m_minRegion);

    m_boundaryTolerance = new QDoubleSpinBox(content);
    m_boundaryTolerance->setRange(kMinBoundaryTolerancePx, kMaxBoundaryTolerancePx);
    m_boundaryTolerance->setSingleStep(0.1);
    m_boundaryTolerance->setDecimals(1);
    m_boundaryTolerance->setSuffix(tr(" px"));
    m_boundaryTolerance->setToolTip(tr("Maximum boundary straightening distance in working pixels. If straightening "
                                       "would cross another boundary, a smaller tolerance is used automatically."));
    segmentForm->addRow(tr("Boundary smoothing"), m_boundaryTolerance);

    // Output.
    QFormLayout *outputForm = makeForm(tr("Output"));

    m_paper = new QComboBox(content);
    m_paper->addItem(tr("A4"), QStringLiteral("a4"));
    m_paper->addItem(tr("Letter"), QStringLiteral("letter"));
    m_paper->setToolTip(tr("Paper size used for the worksheet's print layout."));
    outputForm->addRow(tr("Paper"), m_paper);

    m_orientation = new QComboBox(content);
    m_orientation->addItem(tr("Auto (match image)"), QStringLiteral("auto"));
    m_orientation->addItem(tr("Portrait"), QStringLiteral("portrait"));
    m_orientation->addItem(tr("Landscape"), QStringLiteral("landscape"));
    m_orientation->setToolTip(tr("Page orientation. Auto uses landscape when the working image is wider than it is "
                                 "tall."));
    outputForm->addRow(tr("Orientation"), m_orientation);

    m_lineWidth = new QDoubleSpinBox(content);
    m_lineWidth->setRange(kMinLineWidthMm, kMaxLineWidthMm);
    m_lineWidth->setSingleStep(0.05);
    m_lineWidth->setDecimals(2);
    m_lineWidth->setSuffix(tr(" mm"));
    m_lineWidth->setToolTip(tr("Printed outline thickness. 0.25 mm is a fine pen line; thicker lines are easier to "
                               "see but compete with pencil shading."));
    outputForm->addRow(tr("Outline width"), m_lineWidth);

    m_includeReference = new QCheckBox(tr("Include shaded reference page"), content);
    m_includeReference->setToolTip(tr("Add a second printed page showing the regions filled with their target "
                                      "greys."));
    outputForm->addRow(m_includeReference);

    m_openAfterGenerate = new QCheckBox(tr("Open in browser after generating"), content);
    m_openAfterGenerate->setToolTip(tr("Open the saved HTML document in the default browser after it is written."));
    outputForm->addRow(m_openAfterGenerate);

    contentLayout->addStretch(1);
    scroll->setWidget(content);
    sideLayout->addWidget(scroll, 1);

    m_generateButton = new QPushButton(tr("Generate HTML\u2026"), m_sidePanel);
    m_generateButton->setObjectName(QStringLiteral("primaryButton"));
    m_generateButton->setMinimumHeight(38);
    m_generateButton->setToolTip(tr("Choose where to save the self-contained HTML worksheet (Ctrl+G)."));
    sideLayout->addWidget(m_generateButton);

    auto *secondaryRow = new QHBoxLayout;
    secondaryRow->setSpacing(8);
    m_openButton = new QPushButton(tr("Open image\u2026"), m_sidePanel);
    m_openButton->setToolTip(tr("Choose an image file to use as the source (Ctrl+O)."));
    m_restoreButton = new QPushButton(tr("Restore defaults"), m_sidePanel);
    m_restoreButton->setToolTip(tr("Reset segmentation and output settings to their defaults. Saved folders and "
                                   "window size are kept."));
    secondaryRow->addWidget(m_openButton, 1);
    secondaryRow->addWidget(m_restoreButton, 1);
    sideLayout->addLayout(secondaryRow);

    auto *pathLabel = new QLabel(tr("Settings file:\n%1").arg(QDir::toNativeSeparators(defaultSettingsPath())),
                                 m_sidePanel);
    pathLabel->setObjectName(QStringLiteral("settingsPath"));
    pathLabel->setWordWrap(true);
    pathLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    sideLayout->addWidget(pathLabel);

    return m_sidePanel;
}

void MainWindow::buildUi()
{
    auto *central = new QWidget(this);
    auto *layout = new QHBoxLayout(central);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(12);

    layout->addWidget(buildSettingsPanel());

    m_previewPane = new PreviewPane(central);
    m_previewPane->setToolTip(tr("Live preview. Drop an image file here or elsewhere on the window to load it."));
    layout->addWidget(m_previewPane, 1);

    setCentralWidget(central);
    statusBar()->setSizeGripEnabled(true);
}

void MainWindow::buildMenus()
{
    QMenu *fileMenu = menuBar()->addMenu(tr("&File"));

    m_openAction = fileMenu->addAction(tr("&Open image\u2026"));
    m_openAction->setShortcut(QKeySequence::Open);
    connect(m_openAction, &QAction::triggered, this, &MainWindow::openImageDialog);

    m_generateAction = fileMenu->addAction(tr("&Generate HTML\u2026"));
    m_generateAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+G")));
    connect(m_generateAction, &QAction::triggered, this, &MainWindow::requestGenerate);

    fileMenu->addSeparator();

    m_quitAction = fileMenu->addAction(tr("&Quit"));
    m_quitAction->setShortcut(QKeySequence::Quit);
    connect(m_quitAction, &QAction::triggered, this, &QWidget::close);

    QMenu *helpMenu = menuBar()->addMenu(tr("&Help"));
    m_aboutAction = helpMenu->addAction(tr("&About Paint by Pencil"));
    connect(m_aboutAction, &QAction::triggered, this, &MainWindow::showAbout);
}

void MainWindow::applyStyles()
{
    setStyleSheet(QStringLiteral(R"(
        QMainWindow { background: #eeeeea; }
        QFrame#sidePanel { background: #fbfbf9; border: 1px solid #d7d9d5; border-radius: 12px; }
        QLabel#brandTitle { font-size: 18pt; font-weight: 650; color: #232725; }
        QLabel#brandSubtitle { color: #626864; line-height: 1.3; }
        QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; border: none; }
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

void MainWindow::applySettingsToControls()
{
    m_applyingControls = true;

    const int modeIndex = m_segmentationMode->findData(m_settings.algorithm.segmentationMode);
    m_segmentationMode->setCurrentIndex(modeIndex >= 0 ? modeIndex : 0);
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
        m_previewController->setSettings(m_settings.algorithm, m_settings.output);
        onUserSettingsChanged();
    };

    connect(m_segmentationMode, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this, onChanged](int) {
                applyModeUi();
                onChanged();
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
    QImageReader reader(info.absoluteFilePath());
    reader.setAutoTransform(true);
    const QImage image = reader.read();
    if (image.isNull()) {
        const QString detail = reader.errorString().isEmpty() ? tr("Unsupported or unreadable image file.")
                                                              : reader.errorString();
        QMessageBox::warning(this, tr("Cannot open image"),
                             tr("\"%1\" could not be loaded as an image.\n\n%2").arg(info.fileName(), detail));
        statusBar()->showMessage(tr("Could not load %1").arg(info.fileName()), 6000);
        return false;
    }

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
    m_previewController->setSettings(m_settings.algorithm, m_settings.output);
    m_previewController->setSource(image);

    m_settings.ui.lastInputDir = info.absolutePath();
    scheduleSave();
    updateWindowTitle();
    updateActionStates();

    statusBar()->showMessage(tr("Loaded %1 (%2 \u00d7 %3). The preview updates as you adjust settings.")
                                 .arg(info.fileName())
                                 .arg(image.width())
                                 .arg(image.height()),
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
    const QString details = settingsDetails(m_settings.algorithm, m_settings.output);

    setBusy(true);
    statusBar()->showMessage(tr("Generating worksheet\u2026"));
    m_previewController->setSettings(m_settings.algorithm, m_settings.output);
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
    m_previewPane->setFocusEditingEnabled(false);
    m_previewPane->setFocusRect(QRectF());
    applySettingsToControls();
    m_previewController->setSettings(m_settings.algorithm, m_settings.output);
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
