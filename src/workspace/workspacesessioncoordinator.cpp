#include "workspacesessioncoordinator.h"

#include "panellayoutcontroller.h"
#include "tabmanager.h"
#include "workspacemanager.h"

#include <QDir>
#include <QFileInfo>
#include <QTimer>
#include <QScopedValueRollback>

#include <utility>

namespace {
QString workspaceRootKey(const QString& path)
{
    if (path.isEmpty())
        return QString();
    QString normalized = QDir::cleanPath(
        QDir::fromNativeSeparators(
            QFileInfo(path).absoluteFilePath()));
#ifdef Q_OS_WIN
    normalized = normalized.toCaseFolded();
#endif
    return normalized;
}
}

WorkspaceSessionCoordinator::WorkspaceSessionCoordinator(
    WorkspaceManager* workspaceManager,
    TabManager* tabManager,
    PanelLayoutController* panelLayoutController,
    WorkspaceSessionUiBridge uiBridge,
    const QString& settingsFilePath,
    int saveDelayMs,
    QObject* parent)
    : QObject(parent)
    , workspaceManager(workspaceManager)
    , tabManager(tabManager)
    , panelLayoutController(panelLayoutController)
    , uiBridge(std::move(uiBridge))
    , stateService(settingsFilePath)
{
    saveTimer = new QTimer(this);
    saveTimer->setSingleShot(true);
    saveTimer->setInterval(qMax(1, saveDelayMs));
    qRegisterMetaType<WorkspaceSessionSaveStatus>();
    retryTimer = new QTimer(this);
    retryTimer->setSingleShot(true);
    retryTimer->setInterval(qMax(100, saveDelayMs));
    connect(retryTimer, &QTimer::timeout, this, &WorkspaceSessionCoordinator::retryPendingSaves);
    connect(saveTimer,
            &QTimer::timeout,
            this,
            &WorkspaceSessionCoordinator::flushScheduledSave,
            Qt::UniqueConnection);

    if (this->tabManager) {
        connect(this->tabManager,
                &TabManager::workspaceSessionStateChanged,
                this,
                &WorkspaceSessionCoordinator::scheduleSessionSave,
                Qt::UniqueConnection);
    }
    if (this->workspaceManager) {
        connect(this->workspaceManager,
                &WorkspaceManager::workspaceActivated,
                this,
                &WorkspaceSessionCoordinator::handleWorkspaceActivated,
                Qt::UniqueConnection);
        connect(this->workspaceManager,
                &WorkspaceManager::workspaceClosed,
                this,
                &WorkspaceSessionCoordinator::handleWorkspaceClosed,
                Qt::UniqueConnection);
    }
    if (this->panelLayoutController) {
        QPointer<WorkspaceSessionCoordinator> self(this);
        this->panelLayoutController->setStateChangedHandler(
            [self]() {
                if (self)
                    self->scheduleSessionSave();
            });
    }
}

WorkspaceSessionCoordinator::~WorkspaceSessionCoordinator()
{
    cancelScheduledSave();
    retryTimer->stop();
    if (panelLayoutController)
        panelLayoutController->setStateChangedHandler({});
}

void WorkspaceSessionCoordinator::setRestoreOnActivation(bool enabled)
{
    restoreOnActivation = enabled;
}

void WorkspaceSessionCoordinator::setRememberPanelState(bool enabled)
{
    rememberPanelState = enabled;
}

WorkspaceSessionState
WorkspaceSessionCoordinator::captureSessionState() const
{
    WorkspaceSessionState state;
    if (!workspaceManager || !workspaceManager->isWorkspaceOpen())
        return state;

    const QString workspaceRoot =
        workspaceManager->getWorkspacePath();
    state.workspaceRoot = workspaceRoot;
    if (tabManager) {
        state.tabs =
            tabManager->workspaceSessionTabs(workspaceRoot);
    }
    if (uiBridge.captureUiState) {
        state.ui =
            uiBridge.captureUiState(rememberPanelState, state.tabs);
    }
    if (tabManager) {
        state.ui.tabGroupingMode =
            tabGroupingModeStableId(
                tabManager->tabGroupingMode());
    }

    const QList<WorkspaceManager::WorkspaceEntry> entries =
        workspaceManager->workspaceEntries();
    const int activeIndex =
        workspaceManager->activeWorkspaceIndex();
    if (activeIndex >= 0 && activeIndex < entries.size()) {
        const WorkspaceManager::WorkspaceEntry& entry =
            entries.at(activeIndex);
        if (workspaceRootKey(entry.path)
            == workspaceRootKey(workspaceRoot)) {
            state.scannedFiles = entry.scannedFiles;
            state.scanComplete = entry.scanComplete;
        }
    }
    if (state.scannedFiles.isEmpty()) {
        state.scannedFiles =
            workspaceManager->projectSnapshot().allFiles;
    }
    return state;
}

bool WorkspaceSessionCoordinator::saveSession(bool showStatusMessage)
{
    return saveSessionResult(showStatusMessage).status == WorkspaceSessionSaveStatus::Saved;
}

WorkspaceSessionSaveOutcome WorkspaceSessionCoordinator::saveSessionResult(bool showStatusMessage)
{
    return saveCurrentSession(showStatusMessage, false);
}

WorkspaceSessionSaveOutcome WorkspaceSessionCoordinator::saveCurrentSession(
    bool showStatusMessage, bool rememberLiveUi)
{
    if (!workspaceManager || !workspaceManager->isWorkspaceOpen()) {
        if (showStatusMessage) {
            showStatus(
                QStringLiteral(
                    "Open a workspace before saving a session"),
                3000);
        }
        return publishSaveOutcome({WorkspaceSessionSaveStatus::Skipped, {},
            QStringLiteral("No workspace is open.")});
    }

    const QString workspaceRoot =
        workspaceManager->getWorkspacePath();
    if (workspaceRootKey(scheduledWorkspaceRoot)
        == workspaceRootKey(workspaceRoot)) {
        cancelScheduledSave();
    }

    const QString rootKey = workspaceRootKey(workspaceRoot);
    const bool suppressed = !showStatusMessage && cleanWorkspaceRoots.contains(rootKey);
    if (showStatusMessage)
        cleanWorkspaceRoots.remove(rootKey);

    if (!suppressed || (rememberLiveUi && uiBridge.captureUiState)) {
        const auto state = captureSessionState();
        if (rememberLiveUi && uiBridge.captureUiState)
            liveWorkspaceUi.insert(rootKey, state.ui);
        if (!suppressed)
            return persistSession(state, showStatusMessage);
    }
    return publishSaveOutcome({WorkspaceSessionSaveStatus::Skipped, workspaceRoot,
        QStringLiteral("Session was explicitly cleared; automatic save is suppressed.")});
}

WorkspaceSessionSaveOutcome WorkspaceSessionCoordinator::persistSession(
    const WorkspaceSessionState& state, bool showSuccess, int attempts, bool scheduleRetry)
{
    const QString key = workspaceRootKey(state.workspaceRoot);
    const auto result = stateService.save(state);
    QString message = result.message;
    if (result.saved) {
        pendingSaves.remove(key);
    } else if (result.retryable) {
        pendingSaves.insert(key, {state, attempts});
        message += attempts < 3 && scheduleRetry
            ? QStringLiteral(" The session is pending; it will be retried automatically.")
            : QStringLiteral(" The session is still pending. Save Session or the next state change can retry; source files are unaffected.");
        if (attempts < 3 && scheduleRetry) retryTimer->start();
    } else {
        // Keep a previously owned pending state, but never manufacture one
        // from a blocked read or keep automatically retrying a format error.
        if (auto pending = pendingSaves.find(key); pending != pendingSaves.end())
            pending->attempts = 3;
    }
    if (showSuccess || !result.saved || attempts > 1) {
        showStatus(
            result.saved
                ? QStringLiteral(
                      "Local workspace session saved to %1; "
                      ".zeroslack/project.json is unchanged")
                      .arg(QDir::toNativeSeparators(
                          result.storagePath))
                : message,
            result.saved ? 3000 : 5000);
    }
    return publishSaveOutcome({result.saved ? WorkspaceSessionSaveStatus::Saved : WorkspaceSessionSaveStatus::Failed,
        state.workspaceRoot, message});
}

WorkspaceSessionSaveOutcome WorkspaceSessionCoordinator::publishSaveOutcome(WorkspaceSessionSaveOutcome outcome)
{
    lastOutcome = outcome;
    emit sessionSaveOutcome(outcome.workspaceRoot, outcome.status, outcome.reason);
    if (outcome.status != WorkspaceSessionSaveStatus::Skipped)
        emit sessionSaveFinished(outcome.workspaceRoot, outcome.status == WorkspaceSessionSaveStatus::Saved);
    return outcome;
}

void WorkspaceSessionCoordinator::retryPendingSaves()
{
    const auto pending = pendingSaves;
    for (const auto& entry : pending)
        if (entry.attempts < 3)
            persistSession(entry.state, false, entry.attempts + 1);
}

void WorkspaceSessionCoordinator::flushPendingSaves()
{
    retryTimer->stop();
    const auto pending = pendingSaves;
    for (const auto& entry : pending)
        persistSession(entry.state, false, 3, false);
}

bool WorkspaceSessionCoordinator::restoreSession()
{
    if (restoringSession) return false;
    const QScopedValueRollback restoring(restoringSession, true);
    if (!workspaceManager || !workspaceManager->isWorkspaceOpen()) {
        showStatus(
            QStringLiteral(
                "Open a workspace before restoring a session"),
            3000);
        emit sessionRestoreFinished(QString(), false);
        return false;
    }

    cancelScheduledSave();
    const QString workspaceRoot =
        workspaceManager->getWorkspacePath();
    const QString rootKey = workspaceRootKey(workspaceRoot);
    if (cleanWorkspaceRoots.contains(rootKey)) {
        showStatus(
            QStringLiteral(
                "Workspace session ignored for this activation"),
            3000);
        emit sessionRestoreFinished(workspaceRoot, false);
        return false;
    }

    WorkspaceSessionRestoreResult result = stateService.load(workspaceRoot);
    if (result.status == WorkspaceSessionReadStatus::Invalid
        || result.status == WorkspaceSessionReadStatus::Unsupported) {
        showStatus(result.message, 5000);
        emit sessionRestoreFinished(workspaceRoot, false);
        return false;
    }
    const auto pending = pendingSaves.constFind(rootKey);
    const bool restoredPending = pending != pendingSaves.cend();
    if (restoredPending) {
        // A failed write is still this process's newest owned session. Both
        // activation and explicit Restore consume it; Reset clears it.
        result.loaded = true;
        result.state = pending->state;
    }
    bool importedLegacy = false;
    if (!result.loaded && result.status == WorkspaceSessionReadStatus::Missing
        && WorkspaceSessionStateService::legacySessionFileExists(
            workspaceRoot)) {
        const WorkspaceLegacyImportResult legacy =
            stateService.loadLegacy(workspaceRoot);
        if (legacy.loaded) {
            const auto migrated = stateService.save(legacy.state);
            if (!migrated.saved) {
                showStatus(migrated.message + QStringLiteral(" Legacy import was not applied."), 5000);
                emit sessionRestoreFinished(workspaceRoot, false);
                return false;
            }
            result.loaded = true;
            result.state = legacy.state;
            result.skippedTabs = legacy.skippedTabs;
            result.skippedScannedFiles =
                legacy.skippedScannedFiles;
            result.message = legacy.message;
            importedLegacy = true;
        } else {
            result.message = legacy.message;
        }
    }
    if (!result.loaded) {
        showStatus(result.message, 5000);
        emit sessionRestoreFinished(workspaceRoot, false);
        return false;
    }

    const bool scanRestored =
        workspaceManager->restoreSessionScanState(
            result.state.scannedFiles,
            result.state.scanComplete);

    QStringList skippedTabs = result.skippedTabs;
    QStringList tabRestoreSkips;
    const QStringList restoredTabs =
        tabManager
        ? tabManager->restoreWorkspaceSessionTabs(
              workspaceRoot,
              result.state.tabs,
              &tabRestoreSkips)
        : QStringList();
    if (tabManager) {
        tabManager->setTabGroupingMode(
            tabGroupingModeFromStableId(
                result.state.ui.tabGroupingMode));
    }
    skippedTabs.append(tabRestoreSkips);
    skippedTabs.removeDuplicates();

    WorkspaceSessionUiRestoreResult uiResult;
    if (uiBridge.restoreUiState) {
        uiResult = uiBridge.restoreUiState(
            result.state.ui,
            rememberPanelState);
    }

    QStringList notes = uiResult.warnings;
    for (const auto& tab : result.state.tabs) {
        if (tab.kind == QStringLiteral("blocks") || QFileInfo(tab.filePath).suffix().compare(QStringLiteral("zblock"), Qt::CaseInsensitive) == 0) {
            notes.append(QStringLiteral("unsupported .zblock tabs skipped; original files and recovery data preserved"));
            break;
        }
    }
    if (restoredPending) notes.append(QStringLiteral("latest pending session; not yet persisted"));
    if (!scanRestored)
        notes.append(QStringLiteral("scan list skipped"));
    if (!uiResult.geometryRestored
        || !uiResult.dockStateRestored) {
        notes.append(QStringLiteral("layout fallback used"));
    }
    if (!skippedTabs.isEmpty()) {
        notes.append(
            QStringLiteral("%1 tab(s) skipped")
                .arg(skippedTabs.size()));
    }
    if (!result.skippedScannedFiles.isEmpty()) {
        notes.append(
            QStringLiteral("%1 scanned file(s) skipped")
                .arg(result.skippedScannedFiles.size()));
    }
    if (importedLegacy) {
        notes.append(
            QStringLiteral("legacy .zs imported read-only"));
    }

    QString message =
        QStringLiteral(
            "Local workspace session restored: "
            "%1 tab(s), %2 scanned file(s); "
            "portable project configuration unchanged")
            .arg(restoredTabs.size())
            .arg(result.state.scannedFiles.size());
    if (!notes.isEmpty()) {
        message += QStringLiteral(" (%1)")
                       .arg(notes.join(QStringLiteral("; ")));
    }
    showStatus(message, notes.isEmpty() ? 4000 : 7000);
    QTimer::singleShot(0, this, &WorkspaceSessionCoordinator::scheduleSessionSave);

    const bool restored =
        scanRestored && uiResult.dockStateRestored;
    emit sessionRestoreFinished(workspaceRoot, restored);
    return restored;
}

void WorkspaceSessionCoordinator::clearSession()
{
    if (!workspaceManager || !workspaceManager->isWorkspaceOpen()) {
        showStatus(
            QStringLiteral(
                "Open a workspace before ignoring a session"),
            3000);
        emit sessionClearFinished(QString(), false);
        return;
    }

    const QString workspaceRoot =
        workspaceManager->getWorkspacePath();
    cancelScheduledSave();
    pendingSaves.remove(workspaceRootKey(workspaceRoot));
    const bool cleared = stateService.clear(workspaceRoot);
    cleanWorkspaceRoots.insert(workspaceRootKey(workspaceRoot));
    showStatus(
        cleared
            ? QStringLiteral(
                  "Local workspace session cleared; "
                  "portable project configuration and "
                  "legacy .zs are unchanged")
            : QStringLiteral(
                  "Failed to clear local workspace session; "
                  "portable project configuration is unchanged"),
        cleared ? 4000 : 5000);
    emit sessionClearFinished(workspaceRoot, cleared);
}

void WorkspaceSessionCoordinator::scheduleSessionSave()
{
    if (restoringSession) return;
    if (!workspaceManager || !workspaceManager->isWorkspaceOpen())
        return;
    const QString workspaceRoot =
        workspaceManager->getWorkspacePath();
    if (workspaceRootKey(activationGuardWorkspaceRoot)
        == workspaceRootKey(workspaceRoot)) {
        return;
    }
    if (cleanWorkspaceRoots.contains(
            workspaceRootKey(workspaceRoot))) {
        return;
    }

    scheduledWorkspaceRoot = workspaceRoot;
    saveTimer->start();
}

void WorkspaceSessionCoordinator::noteSessionAvailability()
{
    if (!workspaceManager || !workspaceManager->isWorkspaceOpen())
        return;

    const QString workspaceRoot =
        workspaceManager->getWorkspacePath();
    if (cleanWorkspaceRoots.contains(
            workspaceRootKey(workspaceRoot))) {
        return;
    }
    const auto local = stateService.load(workspaceRoot);
    if (local.status != WorkspaceSessionReadStatus::Missing && !local.loaded) {
        showStatus(local.message, 5000);
    } else if (local.loaded) {
        showStatus(
            QStringLiteral(
                "Local workspace session available: "
                "use ow s restore; project configuration "
                "loads separately"),
            5000);
    } else if (WorkspaceSessionStateService::legacySessionFileExists(
                   workspaceRoot)) {
        showStatus(
            QStringLiteral(
                "Legacy .zs detected: ow s restore imports "
                "local state read-only; project settings "
                "load separately"),
            6000);
    }
}

bool WorkspaceSessionCoordinator::saveBeforeWorkspaceTransition()
{
    cancelScheduledSave();
    return saveCurrentSession(false, true).status != WorkspaceSessionSaveStatus::Failed;
}

bool WorkspaceSessionCoordinator::openWorkspace(
    const QString& folderPath, bool restoreSavedSession)
{
    if (!workspaceManager || folderPath.isEmpty())
        return false;
    if (workspaceManager->isWorkspaceOpen())
        saveBeforeWorkspaceTransition();
    QScopedValueRollback<bool> skipRestore(skipSavedSession, !restoreSavedSession);
    return workspaceManager->openWorkspace(folderPath);
}

bool WorkspaceSessionCoordinator::openWorkspaceFromUserSelection(
    const QString& folderPath)
{
    if (!workspaceManager || folderPath.isEmpty())
        return false;
    if (workspaceManager->isWorkspaceOpen())
        saveBeforeWorkspaceTransition();
    return workspaceManager->openWorkspaceFromUserSelection(folderPath);
}

bool WorkspaceSessionCoordinator::switchWorkspace(int index)
{
    if (!workspaceManager
        || index < 0
        || index >= workspaceManager->workspaceEntries().size()) {
        return false;
    }
    if (index == workspaceManager->activeWorkspaceIndex())
        return true;
    saveBeforeWorkspaceTransition();
    return workspaceManager->switchWorkspace(index);
}

bool WorkspaceSessionCoordinator::closeWorkspace(int index)
{
    if (!workspaceManager || !tabManager)
        return false;
    const QList<WorkspaceManager::WorkspaceEntry> entries =
        workspaceManager->workspaceEntries();
    if (index < 0 || index >= entries.size())
        return false;

    if (index == workspaceManager->activeWorkspaceIndex()
        && !workspaceManager->canChangeActiveWorkspace())
        return false;
    if (index == workspaceManager->activeWorkspaceIndex())
        saveBeforeWorkspaceTransition();
    if (!tabManager->closeTabsInWorkspace(entries.at(index).path))
        return false;
    const QString key = workspaceRootKey(entries.at(index).path);
    liveWorkspaceUi.remove(key);
    activatedWorkspaceRoots.remove(key);
    return workspaceManager->closeWorkspace(index);
}

void WorkspaceSessionCoordinator::handleWorkspaceActivated(
    int,
    const QString&,
    const QString& path)
{
    cancelScheduledSave();
    activationGuardWorkspaceRoot = path;
    const std::uint64_t guardGeneration =
        ++activationGuardGeneration;
    QTimer::singleShot(
        0,
        this,
        [this, guardGeneration]() {
            if (activationGuardGeneration
                == guardGeneration) {
                activationGuardWorkspaceRoot.clear();
            }
        });
    const QString key = workspaceRootKey(path);
    const bool alreadyOpen = activatedWorkspaceRoots.contains(key);
    activatedWorkspaceRoots.insert(key);
    if (alreadyOpen) {
        if (liveWorkspaceUi.contains(key) && uiBridge.restoreUiState)
            uiBridge.restoreUiState(liveWorkspaceUi.value(key), false);
        return;
    }
    if (restoreOnActivation && !skipSavedSession)
        restoreSession();
    else
        noteSessionAvailability();
}

void WorkspaceSessionCoordinator::handleWorkspaceClosed()
{
    cancelScheduledSave();
    ++activationGuardGeneration;
    activationGuardWorkspaceRoot.clear();
}

void WorkspaceSessionCoordinator::flushScheduledSave()
{
    const QString scheduledRoot = scheduledWorkspaceRoot;
    scheduledWorkspaceRoot.clear();
    if (!workspaceManager || !workspaceManager->isWorkspaceOpen())
        return;
    if (workspaceRootKey(workspaceManager->getWorkspacePath())
        != workspaceRootKey(scheduledRoot)) {
        return;
    }
    saveSession(false);
}

void WorkspaceSessionCoordinator::cancelScheduledSave()
{
    if (saveTimer)
        saveTimer->stop();
    scheduledWorkspaceRoot.clear();
}

void WorkspaceSessionCoordinator::showStatus(
    const QString& message,
    int timeoutMs) const
{
    if (uiBridge.showStatus && !message.isEmpty())
        uiBridge.showStatus(message, timeoutMs);
}
