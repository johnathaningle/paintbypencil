#pragma once

#include "core/Pipeline.h"

#include <QFutureWatcher>
#include <QImage>
#include <QObject>
#include <QString>
#include <QTimer>

#include <memory>
#include <optional>

namespace pencil {

// Coordinates the single background worker used for live previews and exports.
//
// Preview updates use a fast draft pass followed by a full-resolution refined pass. Only the
// latest request is allowed to update the UI; stale results are discarded. Export always runs
// at full resolution and takes priority over preview work.
class PreviewController : public QObject
{
    Q_OBJECT

public:
    struct Timings {
        int draftDelayMs = 100;
        int refineDelayMs = 420;
        int draftWorkingSize = 900;
    };

    explicit PreviewController(QObject *parent = nullptr);
    PreviewController(QObject *parent, Timings timings);
    ~PreviewController() override;

    void setSource(const QImage &image);
    void clearSource();
    void setSettings(const AlgorithmSettings &algorithm, const OutputSettings &output);

    // When disabled, preview jobs run once at the requested working size instead of first
    // emitting a reduced-resolution draft pass. The app's fidelity combo uses this so Draft
    // vs Default Fidelity is an explicit single-pass choice.
    void setDraftPreviewEnabled(bool enabled);
    [[nodiscard]] bool draftPreviewEnabled() const { return m_draftPreviewEnabled; }

    // Queue an HTML export for the current source/settings. Emits exportFinished() when done.
    // Returns false if there is no source or another export is already active.
    bool requestExport(const QString &title, const QString &detailsText = QString());

    // Cancel pending preview work and wait for an in-flight job. Used when closing.
    void stopAndWait();

    [[nodiscard]] bool isPreviewBusy() const { return m_busyState; }
    [[nodiscard]] bool isExportActive() const { return m_exportActive; }

signals:
    void previewCleared();
    void previewUpdated(std::shared_ptr<const SheetScene> scene, bool refined);
    void previewFailed(const QString &message);
    void previewBusyChanged(bool busy);
    void exportFinished(const GenerationResult &result);

private:
    enum class JobKind {
        PreviewDraft,
        PreviewRefined,
        Export,
    };

    struct JobRequest {
        JobKind kind = JobKind::PreviewDraft;
        quint64 requestId = 0;
        quint64 sourceSerial = 0;
        QImage source;
        AlgorithmSettings algorithm;
        OutputSettings output;
        QString title;
        QString details;
    };

    struct WorkerResult {
        JobKind kind = JobKind::PreviewDraft;
        std::shared_ptr<const VectorDocument> document;
        SheetLayout layout;
        GenerationResult generation;
        QString error;
    };

    struct CachedDocument {
        std::shared_ptr<const VectorDocument> document;
        // Effective settings that produced the cached document geometry and shades.
        AlgorithmSettings effectiveAlgorithm;
        quint64 sourceSerial = 0;
    };

    struct ExportRequest {
        QImage source;
        AlgorithmSettings algorithm;
        OutputSettings output;
        QString title;
        QString details;
    };

    void onDraftTimeout();
    void onRefineTimeout();
    void onWorkerFinished();
    void pump();
    void startJob(JobKind kind);
    void resumeAfterExport();
    bool applyCachedPreview();
    void publishPreview(std::shared_ptr<const SheetScene> scene, bool refined);
    void wantDraft();
    void cancelPreviewSchedule();
    void refreshBusy();

    [[nodiscard]] bool previewBusyNow() const;
    [[nodiscard]] bool cacheMatchesCurrentShapes() const;
    [[nodiscard]] bool cacheIsExactForCurrent() const;
    [[nodiscard]] int effectiveLongest(int configuredWorkingSize) const;
    [[nodiscard]] AlgorithmSettings draftAlgorithm(const AlgorithmSettings &algorithm) const;
    static bool sameAlgorithm(const AlgorithmSettings &a, const AlgorithmSettings &b);
    static bool sameToneShapeAlgorithm(const AlgorithmSettings &a, const AlgorithmSettings &b);
    static bool sameColorShapeSettings(const AlgorithmSettings &a, const AlgorithmSettings &b);
    static bool sameLayoutSettings(const OutputSettings &a, const OutputSettings &b);

    int m_draftDelayMs = 100;
    int m_refineDelayMs = 420;
    int m_draftWorkingSize = 900;

    QImage m_source;
    AlgorithmSettings m_algorithm;
    OutputSettings m_output;
    quint64 m_sourceSerial = 0;
    quint64 m_requestSerial = 0;

    std::optional<CachedDocument> m_cache;
    std::optional<ExportRequest> m_pendingExport;
    std::shared_ptr<const VectorDocument> m_displayedDocument;
    bool m_hasDisplayedPreview = false;

    QTimer *m_draftTimer = nullptr;
    QTimer *m_refineTimer = nullptr;
    bool m_draftDue = false;
    bool m_refineDue = false;

    bool m_draftPreviewEnabled = true;
    bool m_jobRunning = false;
    JobRequest m_runningJob;
    bool m_exportActive = false;
    bool m_shuttingDown = false;
    bool m_busyState = false;
    QFutureWatcher<WorkerResult> m_watcher;
};

} // namespace pencil
