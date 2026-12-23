#include "app/PreviewController.h"

#include "core/Validation.h"

#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <exception>

namespace pencil {

PreviewController::PreviewController(QObject *parent)
    : PreviewController(parent, Timings{})
{
}

PreviewController::PreviewController(QObject *parent, Timings timings)
    : QObject(parent)
    , m_draftDelayMs(std::max(0, timings.draftDelayMs))
    , m_refineDelayMs(std::max(0, timings.refineDelayMs))
    , m_draftWorkingSize(std::clamp(timings.draftWorkingSize, kMinWorkingSize, kMaxWorkingSize))
{
    m_draftTimer = new QTimer(this);
    m_draftTimer->setSingleShot(true);
    m_draftTimer->setInterval(m_draftDelayMs);
    connect(m_draftTimer, &QTimer::timeout, this, &PreviewController::onDraftTimeout);

    m_refineTimer = new QTimer(this);
    m_refineTimer->setSingleShot(true);
    m_refineTimer->setInterval(m_refineDelayMs);
    connect(m_refineTimer, &QTimer::timeout, this, &PreviewController::onRefineTimeout);

    connect(&m_watcher, &QFutureWatcher<WorkerResult>::finished, this, &PreviewController::onWorkerFinished);
}

PreviewController::~PreviewController()
{
    stopAndWait();
}

bool PreviewController::sameAlgorithm(const AlgorithmSettings &a, const AlgorithmSettings &b)
{
    return a.workingSize == b.workingSize && a.blurSigma == b.blurSigma && a.autoLevels == b.autoLevels
           && a.contrastClipPercent == b.contrastClipPercent && a.gamma == b.gamma
           && a.shadeLevels == b.shadeLevels && a.minRegionPercent == b.minRegionPercent
           && a.boundaryTolerancePx == b.boundaryTolerancePx;
}

bool PreviewController::sameLayoutSettings(const OutputSettings &a, const OutputSettings &b)
{
    return a.paper == b.paper && a.orientation == b.orientation && a.lineWidthMm == b.lineWidthMm;
}

AlgorithmSettings PreviewController::draftAlgorithm(const AlgorithmSettings &algorithm) const
{
    AlgorithmSettings draft = algorithm;
    draft.workingSize = std::min(algorithm.workingSize, m_draftWorkingSize);
    return draft;
}

void PreviewController::setSettings(const AlgorithmSettings &algorithm, const OutputSettings &output)
{
    AlgorithmSettings alg = algorithm;
    OutputSettings out = output;
    validate(alg);
    validate(out);

    const bool algorithmChanged = !sameAlgorithm(alg, m_algorithm);
    const bool layoutChanged = !sameLayoutSettings(out, m_output);
    m_algorithm = alg;
    m_output = out;

    if (m_shuttingDown || m_source.isNull() || m_exportActive || (!algorithmChanged && !layoutChanged))
        return;

    ++m_requestSerial;
    cancelPreviewSchedule();

    if (!algorithmChanged && layoutChanged && cacheMatchesCurrentAlgorithm()) {
        emitCachedPreview();
        refreshBusy();
        return;
    }
    wantDraft();
}

void PreviewController::setSource(const QImage &image)
{
    if (m_shuttingDown || m_exportActive)
        return;

    ++m_sourceSerial;
    ++m_requestSerial;
    cancelPreviewSchedule();
    m_cache.reset();
    m_source = image;

    emit previewCleared();
    if (m_source.isNull())
        refreshBusy();
    else
        wantDraft();
}

void PreviewController::clearSource()
{
    if (m_shuttingDown || m_exportActive)
        return;

    ++m_sourceSerial;
    ++m_requestSerial;
    cancelPreviewSchedule();
    m_cache.reset();
    m_source = QImage();
    emit previewCleared();
    refreshBusy();
}

void PreviewController::cancelPreviewSchedule()
{
    m_draftTimer->stop();
    m_refineTimer->stop();
    m_draftDue = false;
    m_refineDue = false;
}

void PreviewController::wantDraft()
{
    m_draftTimer->stop();
    m_refineTimer->stop();
    m_draftDue = false;
    m_refineDue = false;
    m_draftTimer->start(m_draftDelayMs);
    refreshBusy();
}

bool PreviewController::cacheMatchesCurrentAlgorithm() const
{
    if (!m_cache || m_cache->sourceSerial != m_sourceSerial)
        return false;
    return sameAlgorithm(m_cache->effectiveAlgorithm, m_algorithm)
           || sameAlgorithm(m_cache->effectiveAlgorithm, draftAlgorithm(m_algorithm));
}

void PreviewController::emitCachedPreview()
{
    if (!m_cache)
        return;

    auto scene = std::make_shared<SheetScene>();
    scene->document = m_cache->document;
    scene->layout = layoutSheet(*m_cache->document, m_output);
    emit previewUpdated(std::move(scene), m_cache->exact);

    if (m_cache->exact) {
        m_refineTimer->stop();
        m_refineDue = false;
    } else {
        m_refineTimer->stop();
        m_refineDue = false;
        m_refineTimer->start(m_refineDelayMs);
    }
}

void PreviewController::onDraftTimeout()
{
    if (m_shuttingDown)
        return;
    m_draftDue = true;
    pump();
    refreshBusy();
}

void PreviewController::onRefineTimeout()
{
    if (m_shuttingDown)
        return;
    m_refineDue = true;
    pump();
    refreshBusy();
}

void PreviewController::pump()
{
    if (m_shuttingDown)
        return;
    if (m_jobRunning) {
        refreshBusy();
        return;
    }
    if (m_pendingExport) {
        startJob(JobKind::Export);
        refreshBusy();
        return;
    }
    if (m_exportActive || m_source.isNull()) {
        refreshBusy();
        return;
    }

    if (m_draftDue) {
        m_draftDue = false;
        m_refineTimer->stop();
        m_refineDue = false;
        if (cacheMatchesCurrentAlgorithm() && m_cache->exact) {
            emitCachedPreview();
            refreshBusy();
            return;
        }
        startJob(JobKind::PreviewDraft);
        refreshBusy();
        return;
    }

    if (m_refineDue) {
        m_refineDue = false;
        if (cacheMatchesCurrentAlgorithm() && m_cache->exact) {
            emitCachedPreview();
            refreshBusy();
            return;
        }
        startJob(JobKind::PreviewRefined);
        refreshBusy();
        return;
    }
    refreshBusy();
}

void PreviewController::startJob(JobKind kind)
{
    if (m_jobRunning || m_shuttingDown)
        return;

    JobRequest request;
    request.kind = kind;

    if (kind == JobKind::Export) {
        if (!m_pendingExport)
            return;
        request.source = m_pendingExport->source;
        request.algorithm = m_pendingExport->algorithm;
        request.output = m_pendingExport->output;
        request.title = m_pendingExport->title;
        request.details = m_pendingExport->details;
        request.exact = true;
        m_pendingExport.reset();
    } else {
        if (m_source.isNull())
            return;
        request.requestId = m_requestSerial;
        request.sourceSerial = m_sourceSerial;
        request.source = m_source;
        request.output = m_output;
        if (kind == JobKind::PreviewDraft) {
            request.algorithm = draftAlgorithm(m_algorithm);
            // A draft is already exact when the working size is at or below the cap, or when
            // the source is small enough that neither pass is limited by the selected size.
            const int sourceLongest = std::max(request.source.width(), request.source.height());
            const auto effectiveLongest = [sourceLongest](int configuredWorkingSize) {
                const int limit = std::clamp(configuredWorkingSize, kMinWorkingSize, kMaxWorkingSize);
                return std::min(limit, sourceLongest);
            };
            AlgorithmSettings sameExceptWorkingSize = request.algorithm;
            sameExceptWorkingSize.workingSize = m_algorithm.workingSize;
            request.exact = sameAlgorithm(sameExceptWorkingSize, m_algorithm)
                            && effectiveLongest(request.algorithm.workingSize)
                                   == effectiveLongest(m_algorithm.workingSize);
        } else {
            request.algorithm = m_algorithm;
            request.exact = true;
        }
    }

    m_runningJob = request;
    m_jobRunning = true;

    m_watcher.setFuture(QtConcurrent::run([request]() -> WorkerResult {
        WorkerResult result;
        result.kind = request.kind;
        try {
            if (request.kind == JobKind::Export) {
                result.generation = generateWorksheet(request.source, request.algorithm, request.output, request.title,
                                                      request.details);
                result.error = result.generation.error;
            } else {
                PreviewResult preview = generatePreview(request.source, request.algorithm, request.output);
                result.document = std::move(preview.document);
                result.layout = std::move(preview.layout);
                result.error = std::move(preview.error);
            }
        } catch (const std::exception &exception) {
            result.error = QStringLiteral("Unexpected error: %1").arg(QString::fromUtf8(exception.what()));
            if (result.kind == JobKind::Export)
                result.generation.error = result.error;
        } catch (...) {
            result.error = QStringLiteral("Unexpected unknown error while processing the image.");
            if (result.kind == JobKind::Export)
                result.generation.error = result.error;
        }
        return result;
    }));
}

void PreviewController::onWorkerFinished()
{
    if (m_shuttingDown) {
        m_jobRunning = false;
        return;
    }
    if (!m_jobRunning)
        return;

    const WorkerResult result = m_watcher.result();
    const JobRequest job = m_runningJob;
    m_jobRunning = false;
    m_runningJob = JobRequest{};

    if (job.kind == JobKind::Export) {
        m_exportActive = false;
        m_pendingExport.reset();
        emit exportFinished(result.generation);
        resumeAfterExport();
        refreshBusy();
        return;
    }

    const bool current = job.requestId == m_requestSerial && job.sourceSerial == m_sourceSerial && !m_exportActive;
    if (current) {
        if (result.error.isEmpty() && result.document) {
            CachedDocument cache;
            cache.document = result.document;
            cache.effectiveAlgorithm = job.algorithm;
            cache.sourceSerial = job.sourceSerial;
            cache.exact = job.kind == JobKind::PreviewRefined || job.exact;
            m_cache = std::move(cache);

            auto scene = std::make_shared<SheetScene>();
            scene->document = result.document;
            scene->layout = result.layout;
            emit previewUpdated(std::move(scene), m_cache->exact);

            m_refineTimer->stop();
            m_refineDue = false;
            if (!m_cache->exact)
                m_refineTimer->start(m_refineDelayMs);
        } else if (!result.error.isEmpty()) {
            emit previewFailed(result.error);
        }
    }

    pump();
    refreshBusy();
}

bool PreviewController::requestExport(const QString &title, const QString &detailsText)
{
    if (m_shuttingDown || m_source.isNull() || m_exportActive)
        return false;

    ++m_requestSerial;
    cancelPreviewSchedule();

    ExportRequest request;
    request.source = m_source;
    request.algorithm = m_algorithm;
    request.output = m_output;
    request.title = title;
    request.details = detailsText;
    m_pendingExport = std::move(request);

    m_exportActive = true;
    refreshBusy();
    pump();
    return true;
}

void PreviewController::resumeAfterExport()
{
    if (m_shuttingDown || m_source.isNull())
        return;

    if (cacheMatchesCurrentAlgorithm()) {
        emitCachedPreview();
        return;
    }
    wantDraft();
}

bool PreviewController::previewBusyNow() const
{
    if (m_shuttingDown || m_exportActive || m_source.isNull())
        return false;
    if (m_jobRunning && m_runningJob.kind != JobKind::Export)
        return true;
    return m_draftTimer->isActive() || m_refineTimer->isActive() || m_draftDue || m_refineDue;
}

void PreviewController::refreshBusy()
{
    const bool busy = previewBusyNow();
    if (busy == m_busyState)
        return;
    m_busyState = busy;
    emit previewBusyChanged(busy);
}

void PreviewController::stopAndWait()
{
    if (m_shuttingDown) {
        if (m_jobRunning && m_watcher.isRunning())
            m_watcher.waitForFinished();
        return;
    }

    m_shuttingDown = true;
    cancelPreviewSchedule();
    ++m_requestSerial;
    m_pendingExport.reset();
    if (m_jobRunning && m_watcher.isRunning())
        m_watcher.waitForFinished();

    m_jobRunning = false;
    m_runningJob = JobRequest{};
    m_exportActive = false;
    refreshBusy();
}

} // namespace pencil
