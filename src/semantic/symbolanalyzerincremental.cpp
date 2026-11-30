#include "symbolanalyzer.h"
#include <zeroslack/semantic/signaltraceservice.h>
#include <zeroslack/semantic/semanticworkspacecache.h>

#include "incrementalsemanticanalysisworker.h"
#include "semanticindexsnapshot.h"
#include "relationshipanalysisworker.h"

#include <QtConcurrent/QtConcurrent>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMetaMethod>
#include <QPromise>
#include <utility>

namespace {
QString normalizedIncrementalBandFileName(const QString& fileName)
{
    if (fileName.isEmpty())
        return QString();
    QString normalized = QDir::cleanPath(
        QDir::fromNativeSeparators(QFileInfo(fileName).absoluteFilePath()));
#ifdef Q_OS_WIN
    normalized = normalized.toCaseFolded();
#endif
    return normalized;
}

SemanticAnalysisBandReport preparedBandReport(
    const std::shared_ptr<const SemanticIndexSnapshot>& snapshot,
    const QHash<QString, SemanticAnalysisBandMetadata>& bands)
{
    if (!snapshot)
        return {};
    QList<SemanticSymbolRecord> fileRepresentatives;
    for (const QString& file : snapshot->symbolFiles()) {
        if (snapshot->symbolRecordCount(file) == 0)
            continue;
        SemanticSymbolRecord representative;
        representative.location.fileName = file;
        representative.analysisBand = bands.value(normalizedIncrementalBandFileName(file));
        fileRepresentatives.append(std::move(representative));
    }
    auto report = semanticAnalysisBandReportForRecords(fileRepresentatives);
    report.totalSymbolCount = snapshot->symbolRecordCount();
    for (auto& band : report.bands) {
        band.symbolCount = 0;
        for (const QString& file : band.files)
            band.symbolCount += snapshot->symbolRecordCount(file);
    }
    return report;
}
}

bool SymbolAnalyzer::previewMatchesProject(const ProjectSnapshot& project) const
{
    if (shutdownStarted) return false;
    const SemanticAnalysisRequest* request = nullptr;
    if (workspaceAnalysisRequest && workspaceAnalysisCancelFlag
        && !workspaceAnalysisCancelFlag->load(std::memory_order_relaxed))
        request = &*workspaceAnalysisRequest;
    else if (pendingWorkspacePublication && isWorkspacePublicationCurrent(*pendingWorkspacePublication))
        request = &pendingWorkspacePublication->request;
    return request && request->project.semanticIdentity() == project.semanticIdentity()
        && SemanticIndex::getInstance()->snapshotRevision() == request->expectedSnapshotRevision;
}

SemanticSnapshotToken SymbolAnalyzer::workspaceDesignSnapshot(const ProjectSnapshot& project) const
{
    if (!designPreview || !previewMatchesProject(project)) return {};
    return {designPreview, SemanticIndex::getInstance()->snapshotRevision()};
}

std::shared_ptr<WorkspaceSignalTracePreview> SymbolAnalyzer::workspaceTracePreview(const ProjectSnapshot& project) const
{
    return tracePreview && previewMatchesProject(project) ? tracePreview : nullptr;
}

void SymbolAnalyzer::clearDesignPreview()
{
    if (tracePreview) {
        tracePreview->invalidate();
        tracePreview.reset();
        if (!shutdownStarted) emit workspaceSignalTraceChanged();
    }
    if (!designPreview) return;
    designPreview.reset();
    if (!shutdownStarted) emit workspaceDesignChanged();
}

void SymbolAnalyzer::invalidateDesignSource(const QString& fileName)
{
    if (!designPreview && !tracePreview && (!workspaceAnalysisRequest || workspaceAnalysisRequest->reason != SemanticAnalysisReason::WorkspaceOpen))
        return;
    const auto key = SemanticInputCapture::pathKey(fileName);
    changedDesignSources.insert(key);
    if ((designPreview && designPreview->fileContentsView().contains(key)) || (tracePreview && tracePreview->containsSource(key)))
        clearDesignPreview();
}

void SymbolAnalyzer::checkSemanticInputsAsync(const ProjectSnapshot& project)
{
    if (shutdownStarted || !project.isOpen())
        return;
    pendingSemanticInputCheck = project;
    launchPendingSemanticInputCheck();
}

void SymbolAnalyzer::cancelSemanticInputCheck()
{
    pendingSemanticInputCheck.reset();
    if (semanticInputCheckCancelFlag)
        semanticInputCheckCancelFlag->store(true, std::memory_order_relaxed);
}

void SymbolAnalyzer::launchPendingSemanticInputCheck()
{
    if (shutdownStarted || !pendingSemanticInputCheck || semanticInputCheckWatcher
        || hasWorkspaceAnalysisInFlight())
        return;
    const auto project = *std::exchange(pendingSemanticInputCheck, std::nullopt);
    const auto state = activeWorkspaceState;
    if (!state || !state->input
        || state->input->projectIdentity != project.semanticIdentity()) {
        emit semanticInputsChecked(project, true);
        return;
    }
    const auto input = state->input;
    const auto epoch = workspaceEpoch;
    const auto generation = workspaceAnalysisGeneration;
    const std::weak_ptr<const PublishedWorkspaceSemanticState> baseline = state;
    const auto cancellation = std::make_shared<std::atomic_bool>(false);
    semanticInputCheckCancelFlag = cancellation;
    const auto gate = workspaceWorkerStartGateForTesting;
    auto* watcher = new QFutureWatcher<bool>(this);
    semanticInputCheckWatcher = watcher;
    connect(watcher, &QFutureWatcher<bool>::finished, this,
        [this, watcher, project, baseline, cancellation, epoch, generation] {
            const bool unchanged = watcher->result();
            semanticInputCheckWatcher = nullptr;
            watcher->deleteLater();
            if (semanticInputCheckCancelFlag == cancellation)
                semanticInputCheckCancelFlag.reset();
            if (!shutdownStarted && !cancellation->load(std::memory_order_relaxed)
                && epoch == workspaceEpoch) {
                if (hasWorkspaceAnalysisInFlight() || generation != workspaceAnalysisGeneration
                    || baseline.lock() != activeWorkspaceState) {
                    if (!pendingSemanticInputCheck
                        && overlayProject.semanticIdentity() == project.semanticIdentity())
                        pendingSemanticInputCheck = project;
                } else {
                    emit semanticInputsChecked(project, !unchanged);
                }
            }
            launchPendingSemanticInputCheck();
        });
    watcher->setFuture(QtConcurrent::run(&semanticAnalysisThreadPool,
        [input, project, cancellation, gate] {
            const auto cancelled = [&] { return cancellation->load(std::memory_order_relaxed); };
            if (gate) gate(cancelled);
            SemanticAnalysisRequest request;
            request.project = project;
            request.documentRevisions = input->documentRevisions;
            for (auto it = input->sources.cbegin(); it != input->sources.cend(); ++it)
                if (it->overridden) request.sourceOverrides.insert(it.key(), it->text);
            SemanticInputCapture current(request);
            return current.capture(input->sources.keys(), cancelled)
                && current.input().equivalentTo(*input)
                && current.stillMatchesDisk(cancelled);
        }));
}

void SymbolAnalyzer::startSemanticAnalysisAsync(
    const SemanticAnalysisRequest& originalRequest,
    std::function<bool()> externalCancellation)
{
    if (shutdownStarted
        || !originalRequest.isValid()
        || !originalRequest.runtimePolicy.normalized().enabled) {
        if (originalRequest.isValid())
            emit semanticAnalysisDropped(originalRequest, SemanticAnalysisRequestDisposition::Cancelled);
        return;
    }

    // The controller serializes requests. A legacy overlap is expired without
    // joining on the GUI thread; generation checks reject its result.
    if (hasWorkspaceAnalysisInFlight()) {
        const auto superseded = pendingCompatibilityRequest;
        pendingCompatibilityRequest = originalRequest;
        pendingCompatibilityCancellation = std::move(externalCancellation);
        expireWorkspaceAnalysis();
        if (superseded)
            emit semanticAnalysisDropped(*superseded, SemanticAnalysisRequestDisposition::Superseded);
        return;
    }

    pendingCompatibilityRequest.reset();
    pendingCompatibilityCancellation = {};
    SemanticAnalysisRequest request = originalRequest;
    const std::uint64_t deliveryGeneration = ++workspaceAnalysisGeneration;
    changedDesignSources.clear();
    const std::uint64_t epoch = workspaceEpoch;
    const auto cancellation = std::make_shared<std::atomic_bool>(false);
    workspaceAnalysisCancelFlag = cancellation;
    if (request.project.isOpen()) {
        overlayProject = request.project;
    }

    const QString workspaceKey = SemanticInputCapture::pathKey(request.project.workspaceRoot);
    const QString scopeKey = request.project.isOpen() ? workspaceKey
        : QStringLiteral("document:") + SemanticInputCapture::pathKey(request.triggerFile);
    auto retained = !request.project.isOpen() ? retainedWorkspaces.value(scopeKey)
        : request.reason == SemanticAnalysisReason::WorkspaceOpen
            ? retainedWorkspaces.value(workspaceKey) : activeWorkspaceState;
    const auto basePublication = SemanticIndex::getInstance()->snapshotToken();
    const auto visibleSnapshot = basePublication.snapshot;
    if (retained && retained->scopeKey != scopeKey)
        retained.reset();
    const auto baseSnapshot = retained && request.reason == SemanticAnalysisReason::WorkspaceOpen
        ? retained->snapshot : visibleSnapshot;
    if (!retained && baseSnapshot) {
        auto initial = std::make_shared<PublishedWorkspaceSemanticState>();
        initial->scopeKey = scopeKey;
        initial->snapshot = baseSnapshot;
        initial->facts = EffectiveValueService::getInstance()->capturePublishedFacts();
        retained = std::move(initial);
    }
    const std::uint64_t expectedSnapshotRevision =
        request.expectedSnapshotRevision > 0
            ? request.expectedSnapshotRevision
            : SemanticIndex::getInstance()->snapshotRevision();
    request.expectedSnapshotRevision = expectedSnapshotRevision;
    const SemanticDependencyGraph graph = retained ? retained->dependencyGraph : SemanticDependencyGraph{};
    const QHash<QString, SemanticAnalysisBandMetadata> fileAnalysisBands =
        workspaceFileAnalysisBands;
    const WorkspaceWorkerStartGateForTesting workerStartGate =
        workspaceWorkerStartGateForTesting;
    const QString workspacePath = request.project.workspaceRoot.isEmpty()
        ? request.triggerFile
        : request.project.workspaceRoot;

    std::function<void(std::shared_ptr<const SemanticIndexSnapshot>)> designReady;
    WorkspaceSignalTraceCallbacks trace;
    if (request.project.isOpen() && request.reason == SemanticAnalysisReason::WorkspaceOpen) {
        auto currentPreview = [this, cancellation, externalCancellation, epoch, deliveryGeneration, basePublication]
            (const SemanticIndexSnapshot& snapshot) {
            if (shutdownStarted || epoch != workspaceEpoch || deliveryGeneration != workspaceAnalysisGeneration
                || workspaceAnalysisCancelFlag != cancellation || cancellation->load(std::memory_order_relaxed)
                || (externalCancellation && externalCancellation()) || !workspaceAnalysisRequest
                || workspaceAnalysisRequest->expectedSnapshotRevision != basePublication.revision)
                return false;
            const auto current = SemanticIndex::getInstance()->snapshotToken();
            if (current.snapshot != basePublication.snapshot || current.revision != basePublication.revision) return false;
            for (const auto& file : std::as_const(changedDesignSources))
                if (snapshot.fileContentsView().contains(file)) return false;
            return true;
        };
        // The destructor joins the owned worker. Queued calls are removed when its QObject is destroyed.
        if (isSignalConnected(QMetaMethod::fromSignal(&SymbolAnalyzer::workspaceDesignChanged))) {
            designReady = [this, currentPreview](std::shared_ptr<const SemanticIndexSnapshot> snapshot) {
                QMetaObject::invokeMethod(this, [this, currentPreview, snapshot = std::move(snapshot)] {
                    if (!currentPreview(*snapshot)) return;
                    designPreview = snapshot;
                    emit workspaceDesignChanged();
                }, Qt::QueuedConnection);
            };
        }
        if ((!retained || !retained->input)
            && isSignalConnected(QMetaMethod::fromSignal(&SymbolAnalyzer::workspaceSignalTraceChanged))) {
            trace.requests = tracePreview = std::make_shared<WorkspaceSignalTracePreview>();
            trace.ready = [this, currentPreview, inbox = trace.requests, revision = basePublication.revision]
                (const SignalTraceSelection& selected, std::shared_ptr<const SemanticIndexSnapshot> snapshot) {
                QMetaObject::invokeMethod(this, [this, currentPreview, inbox, revision, selected, snapshot = std::move(snapshot)] {
                    if (tracePreview == inbox && currentPreview(*snapshot) && inbox->publish(selected, {snapshot, revision}))
                        emit workspaceSignalTraceChanged();
                }, Qt::QueuedConnection);
            };
        }
    }
    const bool reportFileCount = request.project.isOpen()
        && isSignalConnected(QMetaMethod::fromSignal(&SymbolAnalyzer::workspaceIndexFileProgress));
    QFuture<WorkspaceAnalysisResult> future = QtConcurrent::run(
        &semanticAnalysisThreadPool,
        [request,
         baseSnapshot,
         retained,
         graph,
         fileAnalysisBands,
         cancellation,
         externalCancellation,
         workerStartGate,
         designReady,
         trace,
         reportFileCount,
         basePublication,
         deliveryGeneration,
         scopeKey,
         epoch](QPromise<WorkspaceAnalysisResult>& promise) {
            auto cancelled = [&]() {
                return cancellation->load(std::memory_order_relaxed)
                    || (externalCancellation && externalCancellation());
            };
            if (workerStartGate)
                workerStartGate(cancelled);
            auto restored = request.reason == SemanticAnalysisReason::WorkspaceOpen
                    && (!retained || !retained->input)
                ? SemanticWorkspaceCache::restore(request,fileAnalysisBands,cancelled)
                : std::optional<WorkspaceAnalysisResult>{};
            std::function<void(int, int)> fileProgress;
            if (reportFileCount) {
                fileProgress = [&promise](int processed, int total) {
                    if (processed == 0) promise.setProgressRange(0, total);
                    promise.setProgressValue(processed);
                };
            }
            WorkspaceAnalysisResult result = restored ? std::move(*restored)
                : IncrementalSemanticAnalysisWorker::analyze(
                    request, baseSnapshot, graph, cancelled, retained ? retained->input : nullptr,
                    retained, designReady, trace, fileProgress);
            result.basePublication = basePublication;
            result.deliveryGeneration = deliveryGeneration;
            result.workspaceEpoch = epoch;
            result.publicationProjectIdentity = request.project.semanticIdentity();
            result.publicationCancelled = [cancellation, externalCancellation] {
                return cancellation->load(std::memory_order_relaxed)
                    || (externalCancellation && externalCancellation());
            };
            if (!result.persistentCacheHit) result.fileAnalysisBands = fileAnalysisBands;
            if (result.preparedSnapshot && !result.preparedEffectiveFactsState) {
                result.preparedEffectiveFactsState =
                    EffectiveValueService::prepareDocumentFactsState(
                        std::move(result.effectiveFactsByFile),
                        result.preparedSnapshot->fileContentsView(),
                        result.effectiveContentFingerprintsByFile,
                        result.documentRevisionsByFile,
                        result.analysisRevision);
            }
            if (result.preparedSnapshot && !result.cancelled && result.error.isEmpty()) {
                prepareWorkspaceDiagnostics(&result, request.runtimePolicy.normalized().maxDiagnostics);
                auto state = std::make_shared<PublishedWorkspaceSemanticState>();
                state->scopeKey = scopeKey;
                state->project = request.project;
                state->policy = request.runtimePolicy.normalized();
                state->input = result.input;
                state->snapshot = result.preparedSnapshot;
                state->dependencyGraph = result.dependencyGraph;
                state->analysisRevision = result.analysisRevision;
                state->facts = EffectiveValueService::mergedFactsState(
                    !result.incrementalPlan.authoritativeWorkspaceReplace && retained ? retained->facts : nullptr,
                    result.preparedEffectiveFactsState);
                state->logicalBytes = result.preparedSnapshot->logicalBytes()
                    + (result.input ? result.input->logicalBytes() : 0)
                    + EffectiveValueService::logicalFactsBytes(state->facts)
                    + result.dependencyGraph.logicalBytes();
                result.publishedState = std::move(state);
                // Diagnostics selection may have created a new immutable envelope.
                if (result.preparedRelationshipState)
                    result.preparedRelationshipState->snapshot = result.preparedSnapshot;
            }
            result.preparedAnalysisBandReport = preparedBandReport(
                result.preparedSnapshot, result.fileAnalysisBands);
            if (request.relationshipProjectionRequested && result.preparedSnapshot && !result.cancelled) {
                ProjectSnapshot projectionProject = request.project;
                if (!request.triggerFile.isEmpty()
                    && !projectionProject.systemVerilogFiles.contains(request.triggerFile, Qt::CaseInsensitive))
                    projectionProject.systemVerilogFiles.append(request.triggerFile);
                result.relationshipProjection = std::make_shared<WorkspaceRelationshipAnalysisResult>(
                    RelationshipAnalysisWorker::analyzeWorkspace(nullptr, projectionProject,
                        {result.preparedSnapshot, 0}, request.generation, request.project.semanticIdentity(), cancelled));
                result.cancelled |= result.relationshipProjection->cancelled;
            }
            promise.addResult(std::move(result));
        });

    auto* watcher = new QFutureWatcher<WorkspaceAnalysisResult>(this);
    workspaceAnalysisWatcher = watcher;
    if (reportFileCount) {
        auto publishCount = [this, watcher, cancellation, externalCancellation, deliveryGeneration, epoch] {
            if (workspaceAnalysisWatcher == watcher && deliveryGeneration == workspaceAnalysisGeneration
                && epoch == workspaceEpoch && !shutdownStarted && !cancellation->load(std::memory_order_relaxed)
                && (!externalCancellation || !externalCancellation()) && watcher->progressMaximum() > 0)
                emit workspaceIndexFileProgress(watcher->progressValue(), watcher->progressMaximum());
        };
        connect(watcher, &QFutureWatcherBase::progressRangeChanged, this, publishCount);
        connect(watcher, &QFutureWatcherBase::progressValueChanged, this, publishCount);
    }
    workspaceAnalysisRequest = request;
    if (trace.requests) emit workspaceSignalTraceChanged();
    connect(watcher,
            &QFutureWatcher<WorkspaceAnalysisResult>::finished,
            this,
            [this,
             watcher,
             request,
             cancellation,
             deliveryGeneration,
             epoch,
             workspacePath]() {
                const bool watcherCancelled = watcher->isCanceled();
                WorkspaceAnalysisResult result;
                if (!watcherCancelled)
                    // Transfer the single result out of the future. The
                    // publication retirement pool owns its eventual disposal.
                    result = watcher->future().takeResult();
                if (workspaceAnalysisWatcher == watcher) {
                    workspaceAnalysisWatcher = nullptr;
                    workspaceAnalysisRequest.reset();
                    if (!shutdownStarted && deliveryGeneration == workspaceAnalysisGeneration
                        && epoch == workspaceEpoch)
                        emit workspaceIndexFileProgress(0, 0);
                }
                watcher->deleteLater();
                if (workspaceAnalysisCancelFlag == cancellation)
                    workspaceAnalysisCancelFlag.reset();

                if (watcherCancelled
                    || cancellation->load(std::memory_order_relaxed)
                    || result.cancelled
                    || deliveryGeneration != workspaceAnalysisGeneration
                    || epoch != workspaceEpoch
                    || result.request.generation != request.generation
                    || !isWorkspacePublicationCurrent(result)) {
                    retireWorkspaceResult(std::move(result));
                    emit semanticAnalysisDropped(request, SemanticAnalysisRequestDisposition::Expired);
                    emit workspaceAnalysisExpired();
                    return;
                }

                if (result.disposition) {
                    const auto droppedRequest = result.request;
                    const auto disposition = *result.disposition;
                    retireWorkspaceResult(std::move(result));
                    emit semanticAnalysisDropped(droppedRequest, disposition);
                    return;
                }

                if (!result.error.isEmpty() || !result.preparedSnapshot) {
                    const QString error = result.error.isEmpty()
                        ? QStringLiteral("Semantic worker produced no snapshot")
                        : result.error;
                    const auto failedRequest = result.request;
                    retireWorkspaceResult(std::move(result));
                    emit semanticAnalysisFailed(failedRequest, error);
                    return;
                }

                const IncrementalAnalysisPlan plan = result.incrementalPlan;
                SemanticAnalysisTelemetry telemetry;
                telemetry.generation = result.request.generation;
                telemetry.stage = SemanticAnalysisStage::Worker;
                telemetry.reason = result.request.reason;
                telemetry.impact = result.incrementalPlan.impact;
                telemetry.files = result.incrementalPlan.compilationFiles;
                telemetry.changedFiles = result.incrementalPlan.changedFiles;
                telemetry.workerMs = result.workerElapsedMs;
                telemetry.slangInvoked = result.slangInvoked;
                telemetry.detail = QStringLiteral(
                    "symbols=%1 diagnostics=%2 slang=%3 relationships=%4ms relationshipState=%5ms; %6")
                    .arg(result.totalSymbols)
                    .arg(result.diagnostics.size())
                    .arg(result.slangInvoked ? QStringLiteral("yes")
                                             : QStringLiteral("no"))
                    .arg(result.relationshipExtractionMs
                         + result.relationshipBuildMs)
                    .arg(result.relationshipStateBuildMs)
                    .arg(result.incrementalPlan.compilationContextReason);
                const int affectedFiles =
                    result.incrementalPlan.affectedFiles.size();
                if (!startWorkspacePublication(std::move(result), affectedFiles, workspacePath))
                    return;
                if (!request.compatibilityRequest)
                    emit semanticAnalysisPlanPrepared(plan);
                if (pendingWorkspacePublication
                    && isWorkspacePublicationCurrent(*pendingWorkspacePublication))
                    emit semanticAnalysisTelemetry(telemetry);
            });
    watcher->setFuture(future);
    // The real slot and cancellation owner exist before synchronous observers
    // can submit another request or start shutdown.
    emit analysisStarted(workspacePath);
}
