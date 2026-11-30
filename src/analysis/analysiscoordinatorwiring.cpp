#include "analysiscoordinator.h"

#include "activitylogservice.h"
#include "analysisprogresscoordinator.h"
#include "analysisscheduler.h"
#include "navigationmanager.h"
#include "workspacemanager.h"

#include <QFileInfo>

void AnalysisCoordinator::connectSchedulerSignals()
{
    if (!dependencies.hasScheduler())
        return;

    AnalysisScheduler* scheduler = dependencies.schedulerObject();
    connect(scheduler,
            &AnalysisScheduler::relationshipDataRefreshRequested,
            this, [this]() {
                dependencies.refreshRelationshipDataView();
            });
    connect(scheduler,
            &AnalysisScheduler::fileSymbolAnalysisStarted,
            this,
            [](const QString& fileName) {
                ActivityLogService::getInstance()->append(
                    QStringLiteral("Analyzer"),
                    ActivityLogLevel::Info,
                    QStringLiteral("File analysis started: %1")
                        .arg(QFileInfo(fileName).fileName()));
            });
    connect(scheduler,
            &AnalysisScheduler::fileSymbolAnalysisFinished,
            this, [this](const QString& fileName, int symbolCount) {
                ActivityLogService::getInstance()->append(
                    QStringLiteral("Analyzer"),
                    ActivityLogLevel::Info,
                    QStringLiteral("File analysis done: %1, %2 symbols")
                        .arg(QFileInfo(fileName).fileName())
                        .arg(symbolCount));
                dependencies.handleFileSymbolAnalysisFinished(fileName,
                                                              symbolCount);
                refreshActiveEditorForFile(fileName);
            });
    connect(scheduler,
            &AnalysisScheduler::workspaceSymbolAnalysisProgress,
            this,
            [this](const QString& fileName, int filesDone, int totalFiles) {
                dependencies.handleWorkspaceSymbolProgress(fileName,
                                                           filesDone,
                                                           totalFiles);
            });
    connect(scheduler,
            &AnalysisScheduler::workspaceSymbolAnalysisFinished,
            this,
            [this](const ProjectSnapshot&, int filesAnalyzed, int totalSymbols) {
                dependencies.handleWorkspaceSymbolAnalysisFinished(
                    filesAnalyzed,
                    totalSymbols);
                // New files and dependent types can arrive in a workspace
                // publication without a per-file completion signal.
                refreshActiveEditorForFile(QString());
            });
    connect(scheduler,
            &AnalysisScheduler::relationshipAnalysisFinished,
            this, [this](const SingleFileRelationshipAnalysisResult& result) {
                showRelationshipAnalysisCompleted(result.fileName,
                                                  result.relationships.size());
            });
    connect(scheduler,
            &AnalysisScheduler::documentRefreshRequested,
            this, &AnalysisCoordinator::refreshActiveEditorForFile);
    connect(scheduler,
            &AnalysisScheduler::diagnosticsRefreshRequested,
            this, [this](const QString& fileName) {
                if (problemsRefreshHandler)
                    problemsRefreshHandler(fileName);
            });
    connect(scheduler,
            &AnalysisScheduler::semanticAnalysisTelemetry,
            this,
            [this](const SemanticAnalysisTelemetry& telemetry) {
                dependencies.setSemanticAnalysisContext(telemetry);
                ActivityLogService::getInstance()->append(
                    QStringLiteral("Semantic analysis"),
                    ActivityLogLevel::Info,
                    QStringLiteral(
                        "stage=%1 reason=%2 impact=%3 files=%4 changedFiles=%5 "
                        "workerMs=%6 publicationMs=%7 uiRefreshMs=%8 slang=%9 %10")
                        .arg(semanticAnalysisStageName(telemetry.stage),
                             semanticAnalysisReasonName(telemetry.reason),
                             semanticChangeImpactName(telemetry.impact))
                        .arg(telemetry.files.size())
                        .arg(telemetry.changedFiles.join(','))
                        .arg(telemetry.workerMs)
                        .arg(telemetry.publicationMs)
                        .arg(telemetry.uiRefreshMs)
                        .arg(telemetry.slangInvoked
                                 ? QStringLiteral("yes")
                                 : QStringLiteral("no"))
                        .arg(telemetry.detail));
            });
    if (NavigationManager* navigation =
            dependencies.navigationManagerObject()) {
        navigation->setDesignPreviewProvider([source = QPointer<AnalysisScheduler>(scheduler)](const ProjectSnapshot& project) {
            return source ? source->workspaceDesignSnapshot(project) : SemanticSnapshotToken{};
        });
        connect(scheduler, &AnalysisScheduler::workspaceDesignChanged, navigation, [navigation] {
            navigation->refreshDesignHierarchy();
        });
        connect(navigation,
                &NavigationManager::navigationTelemetry,
                this,
                [](const SemanticAnalysisTelemetry& telemetry) {
                    ActivityLogService::getInstance()->append(
                        QStringLiteral("Semantic analysis"),
                        ActivityLogLevel::Info,
                        QStringLiteral(
                            "stage=navigation reason=%1 impact=%2 files=%3 "
                            "uiRefreshMs=%4 %5")
                            .arg(semanticAnalysisReasonName(telemetry.reason),
                                 semanticChangeImpactName(telemetry.impact))
                            .arg(telemetry.files.size())
                            .arg(telemetry.uiRefreshMs)
                            .arg(telemetry.detail));
                });
    }
}

void AnalysisCoordinator::connectProgressSignals()
{
    if (!dependencies.hasProgressCoordinator())
        return;

    dependencies.connectProgressToScheduler();
    AnalysisProgressCoordinator* progressCoordinator =
        dependencies.progressCoordinatorObject();
    connect(progressCoordinator,
            &AnalysisProgressCoordinator::statusMessageRequested,
            this,
            [this](const QString& message, int timeoutMs) {
                if (statusMessageHandler)
                    statusMessageHandler(message, timeoutMs);
            });
    connect(progressCoordinator,
            &AnalysisProgressCoordinator::relationshipAnalysisErrorReported,
            this,
            [this](const QString&, const QString& error) {
                showRelationshipAnalysisError(error);
            });
}

void AnalysisCoordinator::connectWorkspaceSignals()
{
    if (!dependencies.hasWorkspaceFileWatcher())
        return;

    if (auto* scheduler = dependencies.schedulerObject()) {
        connect(scheduler, &AnalysisScheduler::semanticInputWatchPathsChanged,
                dependencies.workspaceManagerObject(), &WorkspaceManager::applySemanticWatchPaths);
        connect(dependencies.workspaceManagerObject(), &WorkspaceManager::semanticInputsChanged,
                scheduler, &AnalysisScheduler::handleSemanticInputsChanged);
    }

    connect(dependencies.workspaceManagerObject(),
            &WorkspaceManager::fileChanged,
            this, [this](const QString& filePath) {
                dependencies.handleExternalFileChanged(filePath,
                                                       fileChangeDebounceMs);
            });
}

void AnalysisCoordinator::showRelationshipAnalysisCompleted(
    const QString& fileName,
    int relationshipsFound) const
{
    if (!statusMessageHandler)
        return;

    statusMessageHandler(
        QString("Smart analysis completed: %1 relationships in %2")
            .arg(relationshipsFound)
            .arg(QFileInfo(fileName).fileName()),
        2000);
}

void AnalysisCoordinator::showRelationshipAnalysisError(const QString& error) const
{
    if (statusMessageHandler)
        statusMessageHandler(QString("Analysis error: %1").arg(error), 3000);
}
