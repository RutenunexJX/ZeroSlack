#ifndef TABMANAGER_H
#define TABMANAGER_H

#include "zeroslackexport.h"

#include <QObject>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QTabWidget>
#include <functional>
#include <memory>
#include "crashrecoveryservice.h"
#include "documentmodel.h"
#include "externaldocumentsynccontroller.h"
#include "editorsplitcontroller.h"
#include "mycodeeditor.h"
#include "shareddocument.h"
#include "tabdocumentqueries.h"
#include "tabfileio.h"
#include "unsaveddocumentmanager.h"
#include "workspacesessionstateservice.h"
#include "workspacefileoperationservice.h"
#include "webdocumentpage.h"
#include "pdfdocumentpage.h"

enum class TabGroupingMode {
    None,
    Module,
    Workspace
};

QString tabGroupingModeStableId(TabGroupingMode mode);
TabGroupingMode tabGroupingModeFromStableId(const QString& stableId);

struct CrashRecoveryApplyResult :
    CrashRecoveryOperationResult {
    QString documentId;
    QString fileName;
    quint64 documentRevision = 0;
    bool openedView = false;
};

class DocumentRecoveryQueue;
class AssociatedBlockPage;
class EditorBlockContent;
class AssociatedBlockDragController;
class DocumentBlockModel;
struct EditorAssociatedBlock;

struct WorkspacePathMutation {
    struct WebDocument { QPointer<WebDocumentPage> page; QString path; quint64 revision = 0; std::shared_ptr<void> lock; QString target; };
    struct PdfDocument { QPointer<PdfDocumentPage> page; QString path; QString target; };
    struct Document {
        QPointer<SharedDocument> document;
        QString identity;
        std::uint64_t revision = 0;
        QList<QPointer<MyCodeEditor>> views;
        quint64 associationRevision = 0;
        QList<QPointer<AssociatedBlockPage>> blocks;
    };
    QPointer<QObject> owner;
    QList<Document> documents;
    QList<WebDocument> webDocuments;
    QList<PdfDocument> pdfDocuments;
};

class ZEROSLACK_API TabManager : public QObject
{
    Q_OBJECT

public:
    using RegisteredActionRequestHandler =
        std::function<bool(const QString&, QString*)>;

    // Recovery is event-driven: first dirty revision, then each fixed
    // revision cycle, plus explicit lifecycle checkpoints.
    static constexpr quint64 kCrashRecoveryRevisionInterval = 16;

    explicit TabManager(QTabWidget* tabWidget, QObject *parent = nullptr);
    ~TabManager();

    // Tab operations
    void createNewTab();
    WebDocumentPage* createWebDocument(WebDocumentPage::Kind kind, const QString& initialText = QString(), const QString& region = {});
    WebDocumentPage* createWebDocumentFile(WebDocumentPage::Kind kind, const QString& path = {}, const QString& region = {}, QString* error = nullptr);
    bool openFileInRegion(const QString& path, const QString& region);
    WebDocumentPage* currentWebDocument() const;
    QList<WebDocumentPage*> webDocuments() const;
    PdfDocumentPage* currentPdfDocument() const;
    QList<PdfDocumentPage*> pdfDocuments() const;
    bool hasCurrentDocument() const;
    bool openFileInTab(const QString& fileName);
    bool openSourceFileInTab(const QString& fileName, QString& error);
    bool addSemanticReference(const QVariantMap& source, const QString& uri, const QString& caption, QString* error);
    bool saveCurrentTab();
    bool saveAsCurrentTab();
    AssociatedBlockPage* currentAssociatedBlock() const;
    QList<AssociatedBlockPage*> associatedBlockPages() const;
    QList<AssociatedBlockPage*> associatedBlockPresentations() const;
    AssociatedBlockPage* createBlockPresentation(SharedDocument* document,const QString& id,QWidget* parent);
    EditorBlockContent* takeBlockContent(SharedDocument* document,const QString& id);
    bool blockDragInProgress() const;
    AssociatedBlockPage* openAssociatedBlock(SharedDocument* document, const QString& id,
        QTabWidget* group = nullptr, const QString& viewId = {});
    AssociatedBlockPage* detachAssociatedBlock(SharedDocument* document, const QString& id,
        QTabWidget* group = nullptr, std::function<bool(AssociatedBlockPage*)> place = {}, bool copy = false);
    bool saveSharedDocument(SharedDocument* document, bool forceSaveAs = false,
        const QString& explicitFileName = {}, WorkspaceFileSnapshot* savedGeneration = nullptr);
    void closeTab(int index);
    void setEditorTransitionGuard(std::function<bool(MyCodeEditor*)> guard);
    void enableSplitLayout(QWidget* host);
    bool splitCurrentView(EditorSplitDirection direction);
    bool moveCurrentViewToSplit(EditorSplitDirection direction);
    bool duplicateCurrentView();
    bool mergeCurrentSplit();
    void toggleCurrentSplitMaximized();
    void equalizeSplitSizes();
    int splitCount() const;
    EditorSplitController* editorSplitController() const;
    SharedDocument* sharedDocumentForEditor(
        MyCodeEditor* editor) const;
    MyCodeEditor* editorActionTarget(
        const QString& preferredViewId = QString()) const;
    bool saveEditorView(MyCodeEditor* editor,
                        bool forceSaveAs = false,
                        const QString& explicitFileName = QString());
    MyCodeEditor* createAuxiliaryView(
        const QString& documentId,
        const QString& fileName,
        QWidget* parent,
        const SharedDocumentViewState& state = {},
        const QByteArray* expectedSourceSha256 = nullptr);
    bool rebindAuxiliaryView(
        MyCodeEditor* editor,
        const QString& documentId,
        const QString& fileName,
        const SharedDocumentViewState& state = {},
        const QByteArray* expectedSourceSha256 = nullptr);
    bool closeAuxiliaryView(MyCodeEditor* editor);
    bool saveAuxiliaryView(MyCodeEditor* editor,
                           bool forceSaveAs = false);
    bool isAuxiliaryView(MyCodeEditor* editor) const;
    QList<MyCodeEditor*> auxiliaryViews() const;
    ExternalDocumentSyncController*
    externalDocumentSyncController() const;
    ExternalDocumentConflictReview externalConflictReview(
        const QString& fileName);
    ExternalDocumentConflictActionResult keepLocalExternalConflict(
        const ExternalDocumentConflictReview& review);
    ExternalDocumentConflictActionResult reloadExternalConflict(
        const ExternalDocumentConflictReview& review);
    bool saveExternalConflictLocalAs(
        const ExternalDocumentConflictReview& review,
        const QString& targetFileName = QString(),
        QString* failureReason = nullptr);

    bool closeOtherTabs();
    bool closeTabsToRight();
    bool closeAllTabs();
    bool reopenClosedTab();
    bool setTabLocked(MyCodeEditor* editor, bool locked);
    bool isTabLocked(MyCodeEditor* editor) const;
    void setTabGroupingMode(TabGroupingMode mode);
    TabGroupingMode tabGroupingMode() const;
    void setRegisteredTabActionRequestHandler(
        RegisteredActionRequestHandler handler);
    bool requestTabAction(
        const QString& actionId,
        QTabWidget* group,
        int index,
        QString* failureReason = nullptr);
    bool executeRegisteredTabAction(
        const QString& actionId,
        QString* failureReason = nullptr);

    // Tab queries
    MyCodeEditor* getCurrentEditor() const;
    MyCodeEditor* getEditorAt(int index) const;
    DocumentSnapshot getCurrentDocument() const;
    // Metadata-only: text is empty and no cached editor text is copied.
    DocumentSnapshot getCurrentDocumentMetadata() const;
    // Tool activation keeps the last document's insight context; edit commands
    // still use the focused page through editorActionTarget().
    MyCodeEditor* contextEditor() const;
    QWidget* contextPage() const;
    DocumentSnapshot contextDocumentMetadata() const;
    DocumentSnapshot getDocumentForEditor(MyCodeEditor* editor) const;
    bool activateOpenFile(const QString& fileName);
    QWidget* toolPage(const QString& stableId) const;
    QWidget* openToolPage(QWidget* page,
                          const QString& stableId,
                          const QString& title);
    bool activateToolPage(const QString& stableId);
    bool closeActiveToolPage(const QString& stableId);
    QString getPlainTextFromCurrentTab() const;
    QString getPlainTextFromOpenFile(const QString& fileName) const;
    QStringList getAllOpenFileNames() const;
    QStringList getOpenSystemVerilogFiles() const;
    int editorCount() const;
    QList<MyCodeEditor*> openEditors() const;
    DocumentModel* getDocumentModel() const;
    void refreshSemanticPresentations(
        const QString& changedFileName = QString());

    // Tab state management
    void updateTabTitle(MyCodeEditor* editor);
    void setWorkspaceScope(const QStringList& workspaceRoots,
                           const QString& activeWorkspaceRoot);
    QString workspaceForFile(const QString& fileName) const;
    bool isTemporaryEditor(MyCodeEditor* editor) const;
    bool workspaceHasUnsavedChanges(const QString& workspaceRoot) const;
    QSet<QString> workspacesWithUnsavedChanges(const QStringList& workspaceRoots) const;
    QString temporaryRecoveryWorkspace() const;
    bool closeTabsInWorkspace(const QString& workspaceRoot);
    bool hasUnsavedChanges() const;
    bool resolvePendingDocuments(
        QWidget* dialogParent = nullptr);
    bool prepareWorkspacePathMutation(
        const QString& sourcePath,
        bool recursive,
        WorkspacePathMutation* prepared,
        QWidget* dialogParent = nullptr,
        QString* failureReason = nullptr,
        const WorkspacePathMutationGuard& guard = {},
        const QString& renameTarget = {});
    bool validateWorkspacePathMutation(const WorkspacePathMutation& prepared,
                                       QString* failureReason = nullptr) const;
    bool finalizeWorkspacePathMutation(
        const WorkspacePathMutation& prepared,
        QString* failureReason = nullptr);
    UnsavedDocumentManager*
    unsavedDocumentManagerForTesting() const;
    void setCrashRecoveryService(
        std::unique_ptr<CrashRecoveryService> service);
    CrashRecoveryService*
    crashRecoveryServiceForTesting() const;
    CrashRecoveryListResult listCrashRecoveryCandidates(
        const QString& workspaceRoot = QString()) const;
    CrashRecoveryReadResult compareCrashRecoveryCandidate(
        const QString& recoveryId,
        const QString& workspaceRoot = QString()) const;
    CrashRecoveryRecoverResult recoverCrashRecoveryText(
        const QString& recoveryId,
        const QString& workspaceRoot = QString()) const;
    CrashRecoveryApplyResult applyCrashRecoveryCandidate(
        const CrashRecoveryCandidate& reviewedCandidate);
    CrashRecoveryOperationResult discardCrashRecoveryCandidate(
        const QString& recoveryId,
        const QString& workspaceRoot = QString());
    void checkpointCrashRecovery();
    // Explicit persistence boundary for shutdown and callers that need the
    // latest queued snapshot on disk. Ordinary edits/checkpoints do not wait.
    void flushCrashRecovery();
    QVariantMap crashRecoveryMetricsForTesting() const;
    void clearCrashRecoveryAfterNormalClose();
    QList<WorkspaceSessionTabState> workspaceSessionTabs(
        const QString& workspaceRoot) const;
    QJsonObject workspaceSessionPageLayout(const QString& workspaceRoot) const;
    QJsonObject workspaceSessionPageLayout(const QList<WorkspaceSessionTabState>& tabs) const;
    QStringList restoreWorkspaceSessionTabs(
        const QString& workspaceRoot,
        const QList<WorkspaceSessionTabState>& tabs,
        QStringList* skippedFiles = nullptr);

signals:
    void webDocumentOpened(WebDocumentPage* page);
    void tabCreated(MyCodeEditor* editor);
    void auxiliaryViewCreated(MyCodeEditor* editor);
    void auxiliaryViewAboutToClose(MyCodeEditor* editor);
    void documentIdentityChanged(
        const QString& previousDocumentId,
        const QString& previousFileName,
        const QString& documentId,
        const QString& fileName);
    void tabClosed(const QString& fileName);
    void fileSaved(const QString& fileName);
    void fileSaveFailed(const QString& fileName,
                        const QString& failureReason);
    void externalFileReloaded(const QString& fileName);
    void externalFileConflict(const QString& fileName);
    void externalFileUnavailable(
        const QString& fileName,
        const QString& failureReason);
    void crashRecoveryCandidatesAvailable(
        const QString& workspaceRoot,
        int candidateCount,
        int isolatedRecordCount);
    void crashRecoveryOperationFailed(
        const QString& documentId,
        const QString& failureReason);
    void activeTabChanged(MyCodeEditor* editor);
    void activeDocumentChanged(const DocumentSnapshot& snapshot);
    void contextDocumentChanged(const DocumentSnapshot& metadata);
    void tabGroupCreated(QTabWidget* group);
    void splitLayoutChanged();
    void workspaceSessionStateChanged();
    void workspaceUnsavedChangesChanged();
    void workspaceActivationRequested(const QString& workspaceRoot);
    void toolPageClosed(const QString& stableId);

private slots:
    void onTabCloseRequested(int index);
    void onCurrentTabChanged(int index);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    friend class WorkspaceEditDocumentManager;
    struct ClosedTabState {
        QString ownerDocumentId, associatedBlockId;
        QRect floatingGeometry;
        QString fileName;
        QString text;
        QJsonObject associations;
        SharedDocumentViewState viewState;
        int groupIndex = 0;
        QString regionId;
        QString groupId;
        Qt::Orientation splitOrientation = Qt::Horizontal;
        bool locked = false;
        bool webDocument = false;
        bool pdfDocument = false;
        QJsonObject pdfState;
        WebDocumentPage::Kind webKind = WebDocumentPage::Kind::Markdown;
    };

    struct RecoveryDocumentState {
        CrashRecoveryDocumentKey key;
        QList<CrashRecoveryDocumentKey> obsoleteKeys;
        QList<CrashRecoveryCandidate> claimedRecords;
        QByteArray baseline;
        quint64 snapshotRevision = 0;
        quint64 snapshotAssociationRevision = 0;
        bool hasSnapshot = false;
        bool retryNeeded = false;
        bool discarded = false;
    };

    QTabWidget* tabWidget;
    std::unique_ptr<DocumentModel> documentModel;
    std::unique_ptr<SharedDocumentRegistry> sharedDocuments;
    std::unique_ptr<ExternalDocumentSyncController>
        externalDocumentSync;
    std::unique_ptr<UnsavedDocumentManager>
        unsavedDocumentManager;
    std::unique_ptr<CrashRecoveryService>
        crashRecoveryService;
    std::unique_ptr<DocumentRecoveryQueue> recoveryQueue;
    bool recoveryClosing = false;
    quint64 recoveryCaptures = 0;
    qint64 recoveryCaptureNs = 0;
    quint64 recoveryCaptureCharacters = 0;
    std::unique_ptr<EditorSplitController> splitController;
    std::unique_ptr<AssociatedBlockDragController> blockDragController;
    QList<QPointer<AssociatedBlockPage>> blockPresentations;
    QHash<SharedDocument*, QSet<QString>> previousDetachedBlocks;
    QHash<SharedDocument*, QHash<QString, ClosedTabState>> blockPageLocations;
    QList<WorkspaceSessionTabState> pendingAssociatedTabs;
    TabFileIo fileIo;
    TabDocumentQueries documentQueries;
    // Kept lexical for UI/session propagation; membership and equality use
    // EditorFileIdentity in tabmanager.cpp.
    QStringList scopedWorkspaceRoots;
    QString activeWorkspaceRoot;
    QPointer<MyCodeEditor> previousActiveEditor;
    QPointer<MyCodeEditor> lastActionEditor;
    QPointer<QWidget> contextDocumentPage;
    QPointer<WebDocumentPage> previousActiveWebDocument;
    QHash<WebDocumentSession*, QList<CrashRecoveryDocumentKey>> webRecoveryKeys;
    QSet<WebDocumentSession*> observedWebDocuments;
    QHash<QString, QPointer<MyCodeEditor>> lastWorkspaceEditors;
    bool changingWorkspaceScope = false;
    bool groupingTabs = false;
    QSet<SharedDocument*> observedDocuments;
    QSet<SharedDocument*>
        explicitExternalReloadDocuments;
    QHash<SharedDocument*, RecoveryDocumentState>
        recoveryDocumentStates;
    QSet<QString> recoveryScannedWorkspaceKeys;
    QSet<QString> lockedViewIds;
    QSet<MyCodeEditor*> auxiliaryEditors;
    QList<ClosedTabState> recentlyClosedTabs;
    TabGroupingMode groupingMode = TabGroupingMode::None;
    bool closingBatch = false;
    RegisteredActionRequestHandler
        registeredTabActionRequestHandler;

    QString recoveryWorkspaceForDocument(
        const SharedDocument* document) const;
    QString recoveryWorkspacePath(
        const QString& requestedWorkspace) const;
    CrashRecoveryDocumentKey recoveryKeyForDocument(
        const SharedDocument* document) const;
    bool writeRecoverySnapshot(
        SharedDocument* document,
        bool force);
    void completeRecoverySnapshot(QObject* document, const CrashRecoverySnapshotRequest& request,
                                  const CrashRecoveryWriteResult& result);
    void clearRecoverySnapshot(
        SharedDocument* document,
        bool normalSave,
        bool includeUntrackedCurrent = true);
    void scanCrashRecoveryCandidates(
        const QString& workspaceRoot);
    void applyWorkspaceScope();
    bool editorVisibleInWorkspaceScope(MyCodeEditor* editor) const;
    bool validContextPage(QWidget* page) const;
    void setContextPage(QWidget* page);
    void repairContextPage();
    QList<MyCodeEditor*> allEditors() const;
    QTabWidget* activeTabWidget() const;
    void registerTabGroup(QTabWidget* group);
    MyCodeEditor* createView(
        SharedDocument* document,
        QTabWidget* group,
        const SharedDocumentViewState& state = {});
    MyCodeEditor* createBoundView(
        SharedDocument* document,
        QWidget* parentWidget,
        const SharedDocumentViewState& state,
        bool auxiliary);
    SharedDocument* auxiliaryDocument(
        const QString& documentId,
        const QString& fileName,
        const QByteArray* expectedSourceSha256);
    bool closeAuxiliaryViewInternal(
        MyCodeEditor* editor,
        bool releaseUnusedDocument);
    bool bindEditorToDocument(
        MyCodeEditor* editor,
        SharedDocument* document,
        const SharedDocumentViewState& state);
    bool openFileInTabImpl(const QString& fileName, QString* sourceError);
    SharedDocument* acquireFileDocument(
        const QString& fileName,
        bool* loaded = nullptr, QString* error = nullptr);
    bool saveEditor(
        MyCodeEditor* editor,
        bool forceSaveAs,
        const QString& explicitFileName = QString(),
        WorkspaceFileSnapshot* savedGeneration = nullptr);
    bool confirmCloseDocument(SharedDocument* document,
                              QString* savedFileName = nullptr);
    bool resolvePendingDocuments(
        const QList<SharedDocument*>& documents,
        QWidget* dialogParent,
        const WorkspacePathMutationGuard& guard = {},
        QString* failureReason = nullptr);
    bool closeEditor(MyCodeEditor* editor,
                     bool confirmUnsaved = true,
                     bool remember = true);
    bool closePage(QTabWidget* group, int index);
    void observeDocument(SharedDocument* document, const DocumentFileReadResult* initialFile = nullptr);
    void updateTitlesForDocument(SharedDocument* document);
    void updateAllTabTitles();
    void updateTabTitleForWorkspace(MyCodeEditor* editor, SharedDocument* document, const QString& workspace);
    QString shortestDistinctTitle(
        const QString& fileName) const;
    QString tabTitleForEditor(MyCodeEditor* editor, const QString& workspace, QString& baseTitle) const;
    QString groupingKeyForEditor(MyCodeEditor* editor, const QString& workspace) const;
    void applyTabGrouping();
    void handleCurrentTabChanged(QTabWidget* group, int index);
    void handleTabAction(const QString& actionId,
                         QTabWidget* group,
                         int index);
    bool closeEditorsAtomically(
        const QList<MyCodeEditor*>& editors);
    std::function<bool(MyCodeEditor*)> editorTransitionGuard;
    void rememberClosedGroup(ClosedTabState& state, QTabWidget* group) const;
    QTabWidget* closedTabGroup(const ClosedTabState& state);
    WebDocumentPage* openWebDocument(const QString& fileName, QTabWidget* group = nullptr, const QString& viewId = {}, const QString& documentId = {}, QString* error = nullptr);
    void registerWebDocument(WebDocumentPage* page, QTabWidget* group);
    bool closeWebDocument(WebDocumentPage* page, bool confirm = true, bool remember = true);
    PdfDocumentPage* openPdfDocument(const QString& fileName, QTabWidget* group = nullptr, const QString& viewId = {}, QString* error = nullptr);
    bool closePdfDocument(PdfDocumentPage* page, bool remember = true);
    bool closeAssociatedBlock(AssociatedBlockPage* page, bool confirm = true, bool remember = true);
    void reconcileAssociatedBlocks(SharedDocument* document);
    void transferAssociatedBlockContent(SharedDocument* source,DocumentBlockModel* target,const QString& id);
    void updateAssociatedBlockTitle(AssociatedBlockPage* page);
    void connectBlockPresentation(AssociatedBlockPage* page);
    AssociatedBlockPage* createAssociatedBlockPage(SharedDocument* document, const QString& id,
        QTabWidget* group, const QString& viewId = {}, const EditorAssociatedBlock* prepared = nullptr);
    bool confirmWebDocuments(const QList<WebDocumentPage*>& pages);
    void checkpointWebRecovery(WebDocumentPage* page);
    void clearWebRecovery(WebDocumentPage* page);
};

#endif // TABMANAGER_H
