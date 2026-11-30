#include "analysisscheduler.h"

#include "relationshipresultpublisher.h"
#include "symbolanalyzer.h"
#include "semanticindex.h"

#include <QSet>

#include <utility>

AnalysisScheduler::AnalysisScheduler(QObject* parent)
    : QObject(parent)
{
    qRegisterMetaType<SemanticAnalysisRuntimePolicy>(
        "SemanticAnalysisRuntimePolicy");
    setupRelationshipAnalysis();
    setupWorkspaceSymbolAnalysis();
    setupDiagnosticsRefreshAndWorkspaceRequests();
}

AnalysisScheduler::~AnalysisScheduler()
{
    shutdown();
}

void AnalysisScheduler::shutdown()
{
    if (shuttingDown)
        return;
    shuttingDown = true;

    if (documentModel)
        disconnect(documentModel, nullptr, this, nullptr);
    documentModel = nullptr;
    if (projectModel)
        disconnect(projectModel, nullptr, this, nullptr);
    projectModel = nullptr;
    for (QTimer* timer : std::as_const(externalFileTimers)) {
        if (timer)
            timer->stop();
    }
    externalFileTimers.clear();
    for (const QString& fileName : editIdleTimers.keys())
        cancelEditIdleSemanticRefresh(fileName);
    SymbolAnalyzer* analyzer = symbolAnalyzer.data();
    if (workspaceSymbolAnalysis) {
        workspaceSymbolAnalysis->setDocumentModel(nullptr);
        workspaceSymbolAnalysis->setProjectModel(nullptr);
        workspaceSymbolAnalysis->setCancelProvider({});
        workspaceSymbolAnalysis->setCurrentFileProvider({});
    }

    // Phase one is deliberately non-blocking. Every worker family must see
    // cancellation before shutdown joins any future: with a saturated global
    // QThreadPool, one gated task can otherwise keep another task queued and
    // make the first wait permanent.
    cancelWorkspaceAnalysis();
    if (analyzer)
        analyzer->requestCancelAllAnalyses();
    if (relationshipAnalysis)
        relationshipAnalysis->requestCancelAllAnalyses();

    // Detach every controller before the terminal analyzer wait. Queued
    // controller callbacks can no longer start a replacement publication.
    if (workspaceSymbolAnalysis)
        workspaceSymbolAnalysis->setSymbolAnalyzer(nullptr);

    // Phase two joins only after cancellation has been broadcast globally.
    if (relationshipAnalysis)
        relationshipAnalysis->waitForAllAnalyses();
    if (analyzer)
        analyzer->shutdown();

    if (relationshipAnalysis) {
        relationshipAnalysis->setRelationshipBuilder(nullptr);
        relationshipAnalysis->setSymbolAnalyzer(nullptr);
    }
    if (relationshipResultPublisher)
        relationshipResultPublisher->setRelationshipEngine(nullptr);
    symbolAnalyzer = nullptr;
}

void AnalysisScheduler::setProjectModel(ProjectModel* model)
{
    if (shuttingDown || projectModel == model)
        return;
    for (const QString& fileName : editIdleTimers.keys())
        cancelEditIdleSemanticRefresh(fileName);
    if (projectModel)
        disconnect(projectModel, nullptr, this, nullptr);
    projectModel = model;
    if (workspaceSymbolAnalysis)
        workspaceSymbolAnalysis->setProjectModel(model);
    if (!projectModel)
        return;
    connect(projectModel,
            &ProjectModel::projectChanged,
            this,
            &AnalysisScheduler::onProjectChanged);
    connect(projectModel,
            &ProjectModel::projectClosed,
            this,
            &AnalysisScheduler::onProjectClosed);
    connect(projectModel, &ProjectModel::workspaceDiscarded, this,
            [this](const QString& root) {
                if (symbolAnalyzer)
                    symbolAnalyzer->forgetWorkspace(root);
            });
    if (projectModel->isOpen())
        onProjectChanged(projectModel->snapshot());
}

SemanticSnapshotToken AnalysisScheduler::workspaceDesignSnapshot(const ProjectSnapshot& project) const
{
    return symbolAnalyzer ? symbolAnalyzer->workspaceDesignSnapshot(project) : SemanticSnapshotToken{};
}

std::shared_ptr<WorkspaceSignalTracePreview> AnalysisScheduler::workspaceTracePreview(const ProjectSnapshot& project) const
{
    return symbolAnalyzer ? symbolAnalyzer->workspaceTracePreview(project) : nullptr;
}

void AnalysisScheduler::setSymbolAnalyzer(SymbolAnalyzer* analyzer)
{
    if (shuttingDown)
        return;
    if (symbolAnalyzer == analyzer)
        return;

    if (symbolAnalyzer) disconnect(symbolAnalyzer, nullptr, this, nullptr);
    standaloneAnalysisRevisions.clear();
    symbolAnalyzer = analyzer;
    if (symbolAnalyzer) {
        connect(symbolAnalyzer, &SymbolAnalyzer::workspaceDesignChanged, this, &AnalysisScheduler::workspaceDesignChanged);
        connect(symbolAnalyzer, &SymbolAnalyzer::workspaceSignalTraceChanged, this, &AnalysisScheduler::workspaceSignalTraceChanged);
        connect(symbolAnalyzer, &SymbolAnalyzer::workspaceIndexFileProgress, this, &AnalysisScheduler::workspaceIndexFileProgress);
        connect(symbolAnalyzer, &SymbolAnalyzer::semanticInputWatchPathsChanged,
                this, &AnalysisScheduler::semanticInputWatchPathsChanged);
        connect(symbolAnalyzer, &SymbolAnalyzer::semanticInputsChecked, this,
                [this](const ProjectSnapshot& project, bool changed) {
            if (!changed || shuttingDown || !semanticRuntimePolicy.enabled
                || !projectModel || !projectModel->isOpen()
                || projectModel->snapshot().semanticIdentity() != project.semanticIdentity())
                return;
            requestSemanticAnalysis(SemanticAnalysisReason::ExternalFileChange,
                                    SemanticChangeImpact::FullFallback, {}, {}, project);
        });
        connect(symbolAnalyzer, &SymbolAnalyzer::semanticAnalysisCommitted, this,
                [this](const SemanticAnalysisRequest& request, const SemanticSnapshotToken&) {
            if (request.compatibilityRequest && request.project.isOpen())
                QTimer::singleShot(0, this, &AnalysisScheduler::refreshStandaloneDocuments);
        });
        symbolAnalyzer->setMaxPublishedDiagnostics(
            semanticRuntimePolicy.maxDiagnostics);
        connect(symbolAnalyzer, &SymbolAnalyzer::fileAnalysisRejected, this,
                [this](const QString& fileName, std::uint64_t revision, const QString& reason) {
            const QString key = normalizedFileName(fileName);
            if (!standaloneAnalysisRevisions.contains(key)
                || standaloneAnalysisRevisions.value(key) != revision)
                return;
            standaloneAnalysisRevisions.remove(key);
            setDocumentSemanticState(fileName, DocumentSemanticState::Failed, revision, 0, reason);
        });
        connect(symbolAnalyzer, &SymbolAnalyzer::analysisCompleted, this,
                [this](const QString& fileName, int) {
            const QString key = normalizedFileName(fileName);
            if (!standaloneAnalysisRevisions.contains(key) || !documentModel) return;
            const auto expectedRevision = standaloneAnalysisRevisions.take(key);
            const auto snapshot = documentModel->cachedDocumentForFile(fileName);
            const bool current = expectedRevision == static_cast<std::uint64_t>(snapshot.textVersion)
                && SemanticIndex::getInstance()->getCachedFileContent(fileName) == snapshot.text;
            setDocumentSemanticState(fileName, current ? DocumentSemanticState::Current : DocumentSemanticState::Dirty,
                                     snapshot.textVersion);
            emit documentRefreshRequested(fileName);
            emit diagnosticsRefreshRequested(fileName);
        });
    }
    if (workspaceSymbolAnalysis)
        workspaceSymbolAnalysis->setSymbolAnalyzer(analyzer);
    if (relationshipAnalysis) {
        relationshipAnalysis->setSymbolAnalyzer(analyzer);
        relationshipAnalysis->setRuntimePolicy(semanticRuntimePolicy);
    }
}

void AnalysisScheduler::setOpenFileContentProvider(std::function<QString(const QString&)> provider)
{
    openFileContentProvider = std::move(provider);
}

void AnalysisScheduler::setWorkspaceOpenProvider(std::function<bool()> provider)
{
    workspaceOpenProvider = std::move(provider);
}

void AnalysisScheduler::setWorkspaceSymbolCancelProvider(std::function<bool()> provider)
{
    if (workspaceSymbolAnalysis)
        workspaceSymbolAnalysis->setCancelProvider(std::move(provider));
}

void AnalysisScheduler::setCurrentFileProvider(std::function<QString()> provider)
{
    currentFileProvider = provider;
    if (workspaceSymbolAnalysis)
        workspaceSymbolAnalysis->setCurrentFileProvider(std::move(provider));
}

void AnalysisScheduler::setSemanticAnalysisRuntimePolicy(
    const SemanticAnalysisRuntimePolicy& policy)
{
    if (shuttingDown)
        return;
    const SemanticAnalysisRuntimePolicy normalized = policy.normalized();
    if (semanticRuntimePolicy == normalized)
        return;

    const bool disabling =
        semanticRuntimePolicy.enabled && !normalized.enabled;
    semanticRuntimePolicy = normalized;
    if (relationshipAnalysis)
        relationshipAnalysis->setRuntimePolicy(normalized);
    if (symbolAnalyzer) {
        symbolAnalyzer->setMaxPublishedDiagnostics(
            semanticRuntimePolicy.maxDiagnostics);
    }
    if (disabling) {
        for (const QString& fileName : editIdleTimers.keys())
            cancelEditIdleSemanticRefresh(fileName);
        for (QTimer* timer : std::as_const(externalFileTimers)) {
            if (timer)
                timer->stop();
        }
        cancelWorkspaceAnalysis();
        if (symbolAnalyzer)
            symbolAnalyzer->requestCancelAllAnalyses();
        stabilizeSemanticStatesWhenDisabled();
    }
    emit semanticAnalysisRuntimePolicyChanged(semanticRuntimePolicy);
}

SemanticAnalysisRuntimePolicy
AnalysisScheduler::semanticAnalysisRuntimePolicy() const
{
    return semanticRuntimePolicy;
}

void AnalysisScheduler::requestWorkspaceAnalysis(const ProjectSnapshot& project)
{
    requestSemanticAnalysis(SemanticAnalysisReason::ExplicitRequest,
                            SemanticChangeImpact::WorkspaceConfig,
                            QString(),
                            project.systemVerilogFiles,
                            project);
}

void AnalysisScheduler::requestDocumentSemanticRefresh(
    const QStringList& fileNames)
{
    if (shuttingDown || !documentModel || fileNames.isEmpty())
        return;

    QStringList changedFiles;
    QHash<QString, QString> sourceOverrides;
    QSet<QString> seen;
    for (const QString& fileName : fileNames) {
        const DocumentSnapshot snapshot =
            documentModel->cachedDocumentForFile(fileName);
        const QString key = normalizedFileName(snapshot.fileName);
        if (snapshot.fileName.isEmpty() || key.isEmpty()
            || seen.contains(key)) {
            continue;
        }
        seen.insert(key);
        if (!belongsToActiveWorkspace(snapshot.fileName)) {
            requestSemanticAnalysis(SemanticAnalysisReason::Refactor,
                                    SemanticChangeImpact::Unknown,
                                    snapshot.fileName, {snapshot.fileName});
            continue;
        }
        changedFiles.append(snapshot.fileName);
        sourceOverrides.insert(snapshot.fileName, snapshot.text);
    }
    if (changedFiles.isEmpty())
        return;

    ProjectSnapshot project = projectForAnalysis(changedFiles.first());
    for (const QString& fileName : std::as_const(changedFiles)) {
        if (!project.systemVerilogFiles.contains(fileName,
                                                 Qt::CaseInsensitive)) {
            project.systemVerilogFiles.append(fileName);
        }
        if (!project.allFiles.contains(fileName, Qt::CaseInsensitive))
            project.allFiles.append(fileName);
    }
    requestSemanticAnalysis(SemanticAnalysisReason::Refactor,
                            SemanticChangeImpact::Unknown,
                            changedFiles.first(),
                            changedFiles,
                            project,
                            sourceOverrides);
}

void AnalysisScheduler::cancelWorkspaceAnalysis()
{
    if (workspaceSymbolAnalysis)
        workspaceSymbolAnalysis->cancelWorkspaceAnalysis();
}

bool AnalysisScheduler::isSemanticAnalysisActive() const
{
    return workspaceSymbolAnalysis
        && workspaceSymbolAnalysis->isWorkspaceAnalysisActive();
}
