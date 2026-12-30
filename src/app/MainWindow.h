#pragma once

#include "app/AppSettings.h"
#include "app/PreviewController.h"
#include "app/PreviewFidelity.h"

#include <QImage>
#include <QMainWindow>

class QAction;
class QCheckBox;
class QCloseEvent;
class QComboBox;
class QDoubleSpinBox;
class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;
class QFrame;
class QLabel;
class QPushButton;
class QSpinBox;
class QTimer;

namespace pencil {

class PreviewPane;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    // Load a source image directly, as when a path is supplied on the command line.
    bool openImage(const QString &path);

protected:
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void buildUi();
    void buildMenus();
    void applyStyles();
    void applySettingsToControls();
    void applyModeUi();
    void updateFidelityUi();
    void connectControls();
    void syncSettingsFromControls();
    void onUserSettingsChanged();
    void scheduleSave();
    void saveSettingsNow();
    void updateActionStates();
    void updateWindowTitle();
    void setBusy(bool busy);

    void openImageDialog();
    bool loadImageFile(const QString &path);
    void requestGenerate();
    void onExportFinished(const GenerationResult &result);
    void restoreDefaults();
    void showAbout();

    [[nodiscard]] QString defaultOutputPath() const;
    [[nodiscard]] AlgorithmSettings effectiveAlgorithm() const;

    AppSettings m_settings;
    QImage m_sourceImage;
    QString m_sourcePath;
    QString m_pendingOutputPath;
    bool m_busy = false;
    bool m_applyingControls = false;

    QTimer *m_saveTimer = nullptr;
    PreviewController *m_previewController = nullptr;
    PreviewPane *m_previewPane = nullptr;
    QFrame *m_sidePanel = nullptr;
    QPushButton *m_generateButton = nullptr;
    QPushButton *m_openButton = nullptr;
    QPushButton *m_restoreButton = nullptr;
    QAction *m_openAction = nullptr;
    QAction *m_generateAction = nullptr;
    QAction *m_quitAction = nullptr;
    QAction *m_aboutAction = nullptr;

    QComboBox *m_segmentationMode = nullptr;
    QComboBox *m_fidelity = nullptr;
    QLabel *m_workingSizeLabel = nullptr;
    QSpinBox *m_workingSize = nullptr;
    QSpinBox *m_colorClusters = nullptr;
    QDoubleSpinBox *m_colorSmoothing = nullptr;
    QLabel *m_colorClustersLabel = nullptr;
    QLabel *m_colorSmoothingLabel = nullptr;
    QLabel *m_blurLabel = nullptr;
    QDoubleSpinBox *m_blurSigma = nullptr;
    QCheckBox *m_autoLevels = nullptr;
    QDoubleSpinBox *m_contrastClip = nullptr;
    QDoubleSpinBox *m_gamma = nullptr;
    QSpinBox *m_shadeLevels = nullptr;
    QDoubleSpinBox *m_minRegion = nullptr;
    QDoubleSpinBox *m_boundaryTolerance = nullptr;
    QDoubleSpinBox *m_antialias = nullptr;
    QComboBox *m_paper = nullptr;
    QComboBox *m_orientation = nullptr;
    QDoubleSpinBox *m_lineWidth = nullptr;
    QCheckBox *m_includeReference = nullptr;
    QCheckBox *m_openAfterGenerate = nullptr;
};

} // namespace pencil
